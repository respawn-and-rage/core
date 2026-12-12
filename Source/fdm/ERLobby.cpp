#include "ERClaymore.h"
#include "ERMatch.h"
#include "ERPlayerController.h"
#include "ERLobbyRules.h"
#include "Kismet/GameplayStatics.h"

const TCHAR* ERMatchModes::Label(EERMatchMode Mode)
{
    return Mode == EERMatchMode::SkullHunt ? TEXT("Skull Hunt") : TEXT("Team Deathmatch");
}

void AERPlayerState::CopyProperties(APlayerState* Target)
{
    Super::CopyProperties(Target);
    if (auto* PS = Cast<AERPlayerState>(Target))
    {
        PS->LoadoutPreset=LoadoutPreset; PS->LoadoutVariant=LoadoutVariant;
        PS->Team = Team; PS->PendingTeam = PendingTeam; PS->PrimaryWeapon = PrimaryWeapon;
        PS->AlphaSkin = AlphaSkin; PS->OmegaSkin = OmegaSkin;
        PS->SpareMagazines = SpareMagazines; PS->HECount = HECount;
        PS->SmokeCount = SmokeCount; PS->StunCount = StunCount;
    }
}
bool AERGameState::CanReadyInLobby() const
{
    return bLobby && !bLobbyStarting && LobbyReadyServerTime > 0 &&
        GetServerWorldTimeSeconds() >= LobbyReadyServerTime;
}

void AERGameMode::CheckLobby(const APlayerState* LeavingPlayer)
{
    if (!bLobby) return;
    auto* State = GetGameState<AERGameState>();
    if (!State) return;
    int32 Humans = 0, Ready = 0;
    int32 DeathmatchVotes = 0, SkullHuntVotes = 0;
    for (auto Item : State->PlayerArray)
    {
        auto* PS = Cast<AERPlayerState>(Item);
        if (!PS || PS == LeavingPlayer || !PS->CanVoteInLobby()) continue;
        ++Humans; Ready += PS->bLobbyReady;
        DeathmatchVotes += PS->MatchModeVote == int32(EERMatchMode::TeamDeathmatch);
        SkullHuntVotes += PS->MatchModeVote == int32(EERMatchMode::SkullHunt);
    }
    if (bRoundTravelPending) return;
    if (Humans < 2)
    {
        State->LobbyReadyServerTime = 0;
        State->LobbyMapTeamSize = 1;
        if (State->bLobbyStarting || Ready > 0) ResetLobby();
        return;
    }
    if (State->bLobbyStarting)
    {
        if (!LeavingPlayer && State->GetServerWorldTimeSeconds() >= State->RestartServerTime && !TravelToWinner())
            ResetLobby();
        return;
    }
    State->LobbyMapTeamSize = FMath::Clamp(Humans / 2 + Humans % 2, 1, 16);
    if (State->LobbyReadyServerTime <= 0)
        State->LobbyReadyServerTime = State->GetServerWorldTimeSeconds() + 30.0;
    if (!State->CanReadyInLobby() || !ERLobby::HasQuorum(Humans, Ready, ERServer::Get(GetWorld(),"Match.ReadyPercent"))) return;
    State->MatchMode = SkullHuntVotes > DeathmatchVotes ? EERMatchMode::SkullHunt : EERMatchMode::TeamDeathmatch;
    State->bLobbyStarting = true;
    UE_LOG(LogTemp, Display, TEXT("ER_LOBBY_START humans=%d ready=%d mode=%s"), Humans, Ready, ERMatchModes::Label(State->MatchMode));
    if (!BeginMapBallot()) ResetLobby();
}

void AERGameMode::ResetLobby()
{
    auto* State = GetGameState<AERGameState>();
    State->bLobbyStarting = false;
    State->MatchMode = EERMatchMode::TeamDeathmatch;
    for (APlayerState* Item : State->PlayerArray)
        if (auto* PS = Cast<AERPlayerState>(Item)) PS->bLobbyReady = false;
    ClearBallot();
}

bool AERPlayerController::IsInLobby() const
{
    const auto* State = GetWorld()->GetGameState<AERGameState>();
    return IsMenuLevel() && State && State->bLobby;
}
void AERPlayerController::ServerLobbyTeam_Implementation(int32 Team)
{
    const auto* Mode = GetWorld()->GetAuthGameMode<AERGameMode>();
    const auto* State = GetWorld()->GetGameState<AERGameState>();
    if (!Mode || !Mode->IsLobby() || !State || State->bLobbyStarting || Team < 0 || Team > 1) return;
    if (auto* PS = GetPlayerState<AERPlayerState>())
    { AERClaymore::RemoveFor(GetWorld(),PS); PS->Team = Team == 0 ? EERTeam::Alpha : EERTeam::Omega; PS->bLobbyReady = false; PS->ForceNetUpdate(); }
}
void AERPlayerController::ServerLobbyMatchModeVote_Implementation(int32 Mode)
{
    const auto* State = GetWorld()->GetGameState<AERGameState>();
    auto* PS = GetPlayerState<AERPlayerState>();
    if (!State || !State->bLobby || State->bLobbyStarting || !PS || !PS->CanVoteInLobby()) return;
    if (Mode != int32(EERMatchMode::TeamDeathmatch) && Mode != int32(EERMatchMode::SkullHunt)) return;
    PS->MatchModeVote = Mode;
    PS->ForceNetUpdate();
}

void AERPlayerController::ServerLobbyReady_Implementation(bool Ready)
{
    auto* Mode = GetWorld()->GetAuthGameMode<AERGameMode>();
    const auto* State = GetWorld()->GetGameState<AERGameState>();
    if (!Mode || !Mode->IsLobby() || !State || State->bLobbyStarting) return;
    auto* PS = GetPlayerState<AERPlayerState>();
    if (!PS || !PS->CanVoteInLobby() || (Ready && !State->CanReadyInLobby())) return;
    PS->bLobbyReady = Ready;
    PS->ForceNetUpdate();
    Mode->CheckLobby();
}
void AERPlayerController::ServerSetSupplies_Implementation(int32 Magazines, int32 HE, int32 Smoke, int32 Stun)
{
    if(!GetWorld()->URL.HasOption(TEXT("ERLegacyArsenal")))return;
    const auto* State = GetWorld()->GetGameState<AERGameState>();
    if (State && State->bLobbyStarting) return;
    if (Magazines < 0 || Magazines > 20 || HE < 0 || HE > 20 || Smoke < 0 || Smoke > 20 || Stun < 0 || Stun > 20) return;
    if (auto* PS = GetPlayerState<AERPlayerState>())
    {
        PS->SpareMagazines = Magazines; PS->HECount = HE; PS->SmokeCount = Smoke; PS->StunCount = Stun;
        PS->bLobbyReady = false; PS->ForceNetUpdate();
    }
}
void AERPlayerController::PostSeamlessTravel()
{
    Super::PostSeamlessTravel();
    MenuPage = 0;
    if (IsLocalController()) ShowMenu(IsMenuLevel());
}
