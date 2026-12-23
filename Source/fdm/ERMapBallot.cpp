#include "ERMapBallot.h"
#include "Engine/World.h"
#include "ERLobbyRules.h"
#include "ERMapCatalog.h"
#include "ERMatch.h"
#include "ERPlayerController.h"
#include "Algo/RandomShuffle.h"
#include "Algo/Count.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"

TArray<const AERPlayerState*> AERGameState::TeamStandings(EERTeam Team) const
{
    TArray<const AERPlayerState*> Players;
    for (const APlayerState* Item : PlayerArray)
        if (const auto* PS = Cast<AERPlayerState>(Item); PS && PS->Team == Team && !PS->IsInactive()) Players.Add(PS);
    Players.Sort([this](const AERPlayerState& A, const AERPlayerState& B)
    {
        if (MatchMode == EERMatchMode::SkullHunt && A.Skulls != B.Skulls) return A.Skulls > B.Skulls;
        if (A.Kills != B.Kills) return A.Kills > B.Kills;
        if (A.Deaths != B.Deaths) return A.Deaths < B.Deaths;
        return A.GetPlayerName() < B.GetPlayerName();
    });
    return Players;
}

TArray<int32> AERGameState::MapVotes() const
{
    TArray<int32> Votes;
    for (const APlayerState* Item : PlayerArray)
        if (const auto* PS = Cast<AERPlayerState>(Item); PS && PS->CanVoteInLobby() && MapOptions.IsValidIndex(PS->MapVote))
            Votes.Add(PS->MapVote);
    return Votes;
}

void AERPlayerController::ServerMapVote_Implementation(uint32 BallotId, int32 Slot)
{
    const auto* State = GetWorld()->GetGameState<AERGameState>();
    auto* PS = GetPlayerState<AERPlayerState>();
    if (!State || !State->IsVoting() || State->BallotId != BallotId || !State->MapOptions.IsValidIndex(Slot) ||
        !PS || !PS->CanVoteInLobby() || PS->MapVote == Slot) return;
    PS->MapVote = Slot;
    PS->ForceNetUpdate();
}

void AERGameMode::ClearBallot()
{
    auto* State = GetGameState<AERGameState>();
    State->MapOptions.Reset();
    State->FinalStandings.Reset();
    State->BallotId = 0;
    State->RestartServerTime = 0;
    for (APlayerState* Item : State->PlayerArray)
        if (auto* PS = Cast<AERPlayerState>(Item); PS && PS->MapVote != INDEX_NONE)
        {
            PS->MapVote = INDEX_NONE;
            PS->ForceNetUpdate();
        }
    State->ForceNetUpdate();
}

bool AERGameMode::BeginMapBallot()
{
    auto* GI = GetGameInstance<UERGameInstance>();
    if (!GI || (GetNetMode() != NM_ListenServer && GetNetMode() != NM_DedicatedServer)) return false;
    auto* State = GetGameState<AERGameState>();
    const auto& Rules = ERServer::Rules(GetWorld());
    FName Current;
    const FString Level = UGameplayStatics::GetCurrentLevelName(this, true);
    for (const auto& Entry : ERMaps::All())
        if (FPackageName::GetShortName(Entry.Package) == Level) Current = FName(Entry.Package);
    auto Pool = ERMaps::BallotPool(Current, GI->RoundMapHistory, &Rules);
    if (Pool.IsEmpty()) return false;
    Algo::RandomShuffle(Pool);
#if !UE_BUILD_SHIPPING
    // A LAN probe exercises a specified template through the same vote and travel path.
    int32 Requested = INDEX_NONE;
    FString RequestedId;
    FParse::Value(FCommandLine::Get(), TEXT("ERLobbyProbeMap="), Requested);
    if (FParse::Value(FCommandLine::Get(), TEXT("ERCapacityMap="), RequestedId))
        for (int32 I : Pool) if (RequestedId == ERMaps::At(I).Id) Requested = I;
    if (bLobby && Pool.Contains(Requested)) Pool.Swap(0, Pool.IndexOfByKey(Requested));
#endif
    const int32 TeamSize = bLobby ? State->LobbyMapTeamSize : FMath::RoundToInt32(Rules.Get("Map.ExpectedTeamSize"));
    int32 Seed = int32(Rules.Get("Map.Seed"));
    const bool Fixed = FParse::Value(FCommandLine::Get(), TEXT("ERMapSeed="), Seed) || Rules.Get("Map.FixedSeed") > 0;
    const double Started = FPlatformTime::Seconds();
    ClearBallot();
    // Try distinct templates first. Near the end of a cycle fill free slots with
    // alternate seeds of the remaining templates, never duplicate a fixed layout.
    for (int32 Pass = 0; Pass < (Fixed ? 1 : ERMapBallot::Slots + 1); ++Pass)
    {
        for (int32 MapIndex : Pool)
        {
            FERMapOption Option;
            Option.MapIndex = MapIndex;
            Option.Seed = Fixed ? Seed : FMath::Rand();
            if (State->MapOptions.ContainsByPredicate([&](const FERMapOption& Other)
                { return Other.MapIndex == MapIndex && Other.Seed == Option.Seed; })) continue;
            if (!ERMapBallot::BuildPreview(Option, TeamSize, bLobby ? FString() : OptionsString))
            {
                UE_LOG(LogTemp, Warning, TEXT("ER_BALLOT_REJECT map=%d seed=%d"), MapIndex, Option.Seed);
                continue;
            }
            UE_LOG(LogTemp, Display, TEXT("ER_BALLOT_OPTION slot=%d map=%d seed=%d team=%d preview=%d"),
                State->MapOptions.Num(), MapIndex, Option.Seed, TeamSize, Option.Preview.Len());
            State->MapOptions.Add(MoveTemp(Option));
            if (State->MapOptions.Num() == ERMapBallot::Slots) break;
        }
        if (State->MapOptions.Num() == ERMapBallot::Slots) break;
    }
    if (State->MapOptions.IsEmpty()) return false;
    // Freeze the final table even if players leave or join during voting.
    if (!bLobby)
        for (EERTeam Team : {EERTeam::Alpha, EERTeam::Omega})
            for (const auto* PS : State->TeamStandings(Team))
                State->FinalStandings.Add({PS->GetPlayerName(), PS->GetPlayerId(), Team, PS->Kills,
                    PS->Deaths, PS->TeamKills, PS->Skulls, PS->IsABot()});
    State->BallotId = FMath::Max(1u, FGuid::NewGuid().A);
    State->RestartServerTime = State->GetServerWorldTimeSeconds() + ERMapBallot::Seconds;
    State->ForceNetUpdate();
    UE_LOG(LogTemp, Display, TEXT("ER_BALLOT_OPEN lobby=%d options=%d duration=%d generation_ms=%.1f"),
        bLobby, State->MapOptions.Num(), ERMapBallot::Seconds, (FPlatformTime::Seconds() - Started) * 1000);
    return true;
}

bool AERGameMode::TravelToWinner()
{
    const auto* State = GetGameState<AERGameState>();
    if (State->MapOptions.IsEmpty() || State->IsVoting()) return false;
    const auto Votes = State->MapVotes();
    const auto Leaders = ERLobby::LeadingMaps(Votes, State->MapOptions.Num());
    if (Leaders.IsEmpty()) return false;
    const int32 Slot = Leaders[FMath::RandHelper(Leaders.Num())];
    const auto& Choice = State->MapOptions[Slot];
    const auto& Entry = ERMaps::At(Choice.MapIndex);
    UE_LOG(LogTemp, Display, TEXT("ER_BALLOT_WINNER slot=%d map=%d seed=%d votes=%d total=%d"),
        Slot, Choice.MapIndex, Choice.Seed, int32(Algo::Count(Votes, Slot)), Votes.Num());

    FString URL;
    if (bLobby)
    {
        URL = FString(Entry.Package) + FString::Printf(TEXT("?listen?ERAlphaBots=%d?EROmegaBots=%d?ERBotMode=Patrol?ERMaxPlayers=%d?MaxPlayers=%d"),
            AlphaBotCount, OmegaBotCount, MaxHumanPlayers, MaxHumanPlayers);
        URL += FString::Printf(TEXT("?ERMatchMode=%d?ERLobbyTeamSize=%d"), int32(State->MatchMode), State->LobbyMapTeamSize);
        if (GetNetMode() == NM_ListenServer && State->bOnline) URL += TEXT("?EROnline=1");
    }
    else
    {
        FURL NextURL = GetWorld()->URL;
        NextURL.Map = Entry.Package;
        NextURL.RemoveOption(TEXT("MapSeed="));
        NextURL.RemoveOption(TEXT("ERMapVoted"));
        URL = NextURL.ToString();
        UE_LOG(LogTemp, Display, TEXT("ER_ROUND_TRAVEL from=%s to=%s"), *UGameplayStatics::GetCurrentLevelName(this, true), Entry.Package);
    }
    URL += FString::Printf(TEXT("?MapSeed=%d?ERMapVoted"), Choice.Seed);
    bUseSeamlessTravel = true;
    bRoundTravelPending = GetWorld()->ServerTravel(URL, true);
    if (!bRoundTravelPending) UE_LOG(LogTemp, Error, TEXT("ER_BALLOT_TRAVEL_FAILED"));
    return bRoundTravelPending;
}
