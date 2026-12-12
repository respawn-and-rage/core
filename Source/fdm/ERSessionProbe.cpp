#include "ERSessionProbe.h"
#include "ERMatch.h"
#include "ERCharacter.h"
#include "ERWeapon.h"
#include "ERBotController.h"
#include "ERPlayerController.h"
#include "ERMapCatalog.h"
#include "Kismet/GameplayStatics.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

AERSessionProbe::AERSessionProbe() { PrimaryActorTick.bCanEverTick=true; }
void AERSessionProbe::Check(bool Value,const TCHAR* Label)
{
    Failed |= !Value;
    UE_LOG(LogTemp,Display,TEXT("ER_SESSION_%s %s"),Value ? TEXT("PASS") : TEXT("FAIL"),Label);
}
void AERSessionProbe::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    const double Now=GetWorld()->GetTimeSeconds();
    auto* Mode=GetWorld()->GetAuthGameMode<AERGameMode>();
    if (!Mode) return;
    AERCharacter* Human=nullptr;
    for (FConstPlayerControllerIterator It=GetWorld()->GetPlayerControllerIterator();It;++It)
        if (It->Get()->IsLocalController()) Human=Cast<AERCharacter>(It->Get()->GetPawn());
    if (!Human || !Human->Weapon) return;
    if (FParse::Param(FCommandLine::Get(), TEXT("ERRoundRotationProbe")))
    {
        static FString PreviousLevel;
        static int32 Rounds = 0;
        static TSet<FString> Cycle;
        if (Phase == 1)
        {
            auto* Scores = GetWorld()->GetGameState<AERGameState>();
            if (!Scores->IsVoting()) return;
            Check(Scores->MapOptions.Num() == 3 && Scores->FinalStandings.Num() == 2, TEXT("rotation_ballot_and_standings"));
            Check(Scores->RestartServerTime - Scores->GetServerWorldTimeSeconds() > 29, TEXT("rotation_full_ballot_window"));
            // Fast-forward only this two-cycle probe, after verifying the real deadline.
            Scores->RestartServerTime = Scores->GetServerWorldTimeSeconds() + 1;
            Phase = 2;
            return;
        }
        if (Phase || Now < 3 || Mode->GetNumPlayers() != 2) return;
        for(FConstPlayerControllerIterator It=GetWorld()->GetPlayerControllerIterator();It;++It)
        {
            const auto* Pawn = Cast<AERCharacter>(It->Get()->GetPawn());
            if (!Pawn || !Pawn->bNetworkReady || CastChecked<AERPlayerController>(It->Get())->IsBlockMapLoading()) return;
        }
        Phase = 1;
        const FString Level = UGameplayStatics::GetCurrentLevelName(this, true);
        const int32 Count=ERMaps::Rotation().Num();
        if(Rounds%Count==0)Cycle.Reset();
        Check(!Cycle.Contains(Level),TEXT("rotation_exhausts_all_templates"));Cycle.Add(Level);
        auto* GI=GetGameInstance<UERGameInstance>();
        Check(GI && GI->RoundMapHistory.Num()==Rounds%Count+1,TEXT("rotation_history_survives_travel"));
        Check(Level != PreviousLevel, TEXT("rotation_excludes_previous"));
        Check(Level != TEXT("L_Depot"), TEXT("rotation_excludes_depot"));
        Check(Human->GetPlayerState<AERPlayerState>()->Team == EERTeam::Omega, TEXT("rotation_preserves_host_team"));
        for (FConstPlayerControllerIterator It=GetWorld()->GetPlayerControllerIterator();It;++It)
            if (!It->Get()->IsLocalController())
            {
                Check(It->Get()->GetPawn() != nullptr, TEXT("rotation_remote_spawned"));
                Check(It->Get()->GetPlayerState<AERPlayerState>()->Team == EERTeam::Alpha, TEXT("rotation_preserves_remote_team"));
            }
        Check(Mode->GetMaxPlayers() == 7, TEXT("rotation_preserves_capacity"));
        UE_LOG(LogTemp, Display, TEXT("ER_ROTATION_ROUND index=%d map=%s humans=%d"), Rounds, *Level, Mode->GetNumPlayers());
        if (Failed || ++Rounds == Count*2)
        {
            UE_LOG(LogTemp, Display, TEXT("ER_ROTATION_COMPLETE result=%s"), Failed ? TEXT("FAIL") : TEXT("PASS"));
            FPlatformMisc::RequestExitWithStatus(false, Failed ? 1 : 0);
            return;
        }
        PreviousLevel = Level;
        GetWorld()->GetGameState<AERGameState>()->AlphaScore = Mode->ScoreLimit;
        return;
    }
    const bool Lab=GetWorld()->GetMapName().Contains(TEXT("Lab"));
    if (Phase==0 && Now>2)
    {
        Check(Mode->IsMatchInProgress() && Mode->GetNumPlayers()==1,TEXT("solo_match_started"));
        Check(Human->GetPlayerState<AERPlayerState>()->Team==EERTeam::Omega,TEXT("selected_team_omega"));
        int32 Alpha=0,Omega=0;
        for (TActorIterator<AERBotController> It(GetWorld());It;++It)
        {
            const auto* PS=It->GetPlayerState<AERPlayerState>();
            Alpha+=PS->Team==EERTeam::Alpha; Omega+=PS->Team==EERTeam::Omega;
            Check(It->GetPawn()!=nullptr,TEXT("bot_has_clear_spawn"));
            if (It->GetPawn()) Positions.Add(*It,It->GetPawn()->GetActorLocation());
        }
        Check(Alpha==2 && Omega==1,TEXT("per_team_bot_counts"));
        Phase=1; Deadline=Now+4;
        return;
    }
    if (Phase==1 && Now>=Deadline)
    {
        for (const auto& Pair:Positions) if (Pair.Key.IsValid() && Pair.Key->GetPawn())
        {
            const float Distance=FVector::Dist2D(Pair.Value,Pair.Key->GetPawn()->GetActorLocation());
            UE_LOG(LogTemp,Display,TEXT("ER_SESSION_BOT displacement=%.1f"),Distance);
            if (Pair.Key->bTrainingTarget) Check(Distance<5,TEXT("stationary_bot"));
            if (Pair.Key->bMovementOnly)
            {
                Check(Distance>20,TEXT("movement_bot_moves"));
                const auto* C=Cast<AERCharacter>(Pair.Key->GetPawn());
                Check(C && C->Weapon->AuthorizedShotCount==0,TEXT("movement_bot_never_fires"));
            }
        }
        if (!Lab) { Phase=3; Deadline=Now+(GetNetMode()==NM_ListenServer ? 60 : 1); return; }
        Phase=2;
    }
    if (Phase==2)
    {
        auto* W=Human->Weapon.Get();
        if (W->bReloading) return;
        if (Reloads>0) Check(W->MagazineAmmo==W->Data->MagazineSize,TEXT("lab_reload_from_empty_reserve"));
        if (Reloads==3) { Phase=3; Deadline=Now+(GetNetMode()==NM_ListenServer ? 60 : 1); return; }
        W->MagazineAmmo=0; W->ReserveAmmo=0; W->Reload();
        Check(W->bReloading,TEXT("lab_reload_started"));
        ++Reloads;
        return;
    }
    if (Phase==3 && (Now>=Deadline || (GetNetMode()==NM_ListenServer && Mode->GetNumPlayers()==2)))
    {
        if (GetNetMode()==NM_ListenServer)
        {
            Check(Mode->GetNumPlayers()==2,TEXT("remote_joined"));
            bool ClientTeam=false;
            for (FConstPlayerControllerIterator It=GetWorld()->GetPlayerControllerIterator();It;++It)
                if (!It->Get()->IsLocalController()) ClientTeam=It->Get()->GetPlayerState<AERPlayerState>()->Team==EERTeam::Alpha;
            Check(ClientTeam,TEXT("remote_selected_team_alpha"));
        }
        UE_LOG(LogTemp,Display,TEXT("ER_SESSION_COMPLETE result=%s"),Failed ? TEXT("FAIL") : TEXT("PASS"));
        Phase=4; FPlatformMisc::RequestExitWithStatus(false,Failed ? 1 : 0);
    }
}
