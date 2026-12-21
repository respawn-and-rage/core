#pragma once
#include "CoreMinimal.h"
#include "ERServerSettings.h"
#include "ERLoadout.h"
#include "EROutdoorBackdrop.h"
#include "ERMatchStats.h"
#include "ERMapBallot.h"
#include "GameFramework/GameMode.h"
#include "GameFramework/GameState.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/PlayerStart.h"
#include "ERMatch.generated.h"

UENUM(BlueprintType)
enum class EERTeam : uint8 { None, Alpha, Omega };

UENUM(BlueprintType)
enum class EERMatchMode : uint8 { TeamDeathmatch, SkullHunt };

namespace ERMatchModes
{
    const TCHAR* Label(EERMatchMode Mode);
}

UCLASS()
class FDM_API AERPlayerState : public APlayerState
{
    GENERATED_BODY()
public:
    UPROPERTY(Replicated, BlueprintReadOnly) EERTeam Team = EERTeam::None;
    UPROPERTY(Replicated, BlueprintReadOnly) EERTeam PendingTeam = EERTeam::None;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 Kills = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 Deaths = 0;
    // Owner-only streak in kill order: 1 for a headshot, 0 for a regular kill.
    UPROPERTY(Replicated) TArray<uint8> KillStreak;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 TeamKills = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 Skulls = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 ActiveClaymores = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) FName LoadoutPreset = "rifleman";
    UPROPERTY(Replicated, BlueprintReadOnly) FName LoadoutVariant = "offense";
    UPROPERTY(Replicated, BlueprintReadOnly) int32 PrimaryWeapon = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 AlphaSkin = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 OmegaSkin = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 ActiveSkin = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) bool bLobbyReady = false;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 MapVote = -1;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 MatchModeVote = -1;
    bool CanVoteInLobby() const { return !IsABot() && !IsInactive() && !IsOnlyASpectator(); }
    UPROPERTY(Replicated, BlueprintReadOnly) int32 SpareMagazines = -1;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 HECount = -1;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 SmokeCount = -1;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 StunCount = -1;
    virtual void CopyProperties(APlayerState* Target) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};

USTRUCT()
struct FERKillFeedEntry
{
    GENERATED_BODY()
    UPROPERTY() FString Killer;
    UPROPERTY() FString Victim;
    UPROPERTY() EERTeam KillerTeam = EERTeam::None;
    UPROPERTY() EERTeam VictimTeam = EERTeam::None;
    // ERLoadouts::WeaponAssetName index, or -1 when the death has no weapon (fall, world).
    UPROPERTY() int8 WeaponKey = -1;
    UPROPERTY() bool bHeadshot = false;
    UPROPERTY() bool bFall = false;
    // Local receipt time; never replicated.
    double ReceivedAt = 0;
};

USTRUCT()
struct FERFinalStanding
{
    GENERATED_BODY()

    UPROPERTY() FString PlayerName;
    UPROPERTY() int32 PlayerId = INDEX_NONE;
    UPROPERTY() EERTeam Team = EERTeam::None;
    UPROPERTY() int32 Kills = 0;
    UPROPERTY() int32 Deaths = 0;
    UPROPERTY() int32 TeamKills = 0;
    UPROPERTY() int32 Skulls = 0;
    UPROPERTY() bool bBot = false;
};

UCLASS()
class FDM_API AERGameState : public AGameState
{
    GENERATED_BODY()
public:
    // Aim punch needs the newest clock sample after loading hitches; keep the
    // engine's averaged clock unchanged for all existing gameplay systems.
    double GetAimPunchServerTimeSeconds() const;
    virtual void BeginPlay() override;
protected:
    virtual void OnRep_ReplicatedWorldTimeSecondsDouble() override;
private:
    double AimClockReceiptTime = -1;
    UPROPERTY(ReplicatedUsing=OnRep_DepotLighting) FEROutdoorLighting DepotLighting;
    UFUNCTION() void OnRep_DepotLighting();
public:
    UPROPERTY(ReplicatedUsing=OnRep_ServerRules) FERServerRules ServerRules;
    UFUNCTION() void OnRep_ServerRules();
    UPROPERTY(ReplicatedUsing=OnRep_LoadoutCatalog) TArray<FERResolvedLoadout> LoadoutCatalog;
    UFUNCTION() void OnRep_LoadoutCatalog();
    UPROPERTY(Replicated, BlueprintReadOnly) int32 ServerMaxPlayers = ERServer::DefaultMaxPlayers;
    UPROPERTY(Replicated, BlueprintReadOnly) bool bOnline = false;
    UPROPERTY(Replicated, BlueprintReadOnly) bool bLobby = false;
    UPROPERTY(Replicated, BlueprintReadOnly) bool bLobbyStarting = false;
    UPROPERTY(Replicated) double LobbyReadyServerTime = 0;
    UPROPERTY(Replicated) int32 LobbyMapTeamSize = 1;
    bool CanReadyInLobby() const;
    UPROPERTY(Replicated) TArray<FERMapOption> MapOptions;
    UPROPERTY(Replicated) TArray<FERFinalStanding> FinalStandings;
    UPROPERTY(Replicated) uint32 BallotId = 0;
    bool IsVoting() const { return BallotId != 0 && !MapOptions.IsEmpty() && GetServerWorldTimeSeconds() < RestartServerTime; }
    TArray<int32> MapVotes() const;
    TArray<const AERPlayerState*> TeamStandings(EERTeam Team) const;

    UPROPERTY(Replicated, BlueprintReadOnly) int32 LobbyAlphaBots = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 LobbyOmegaBots = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) EERMatchMode MatchMode = EERMatchMode::TeamDeathmatch;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 AlphaScore = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) int32 OmegaScore = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) double MatchEndServerTime = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) double RestartServerTime = 0;
    UPROPERTY(Replicated, BlueprintReadOnly) EERTeam Winner = EERTeam::None;
    // Server time when the frozen pre-match countdown ends; 0 while it has not started.
    UPROPERTY(Replicated, BlueprintReadOnly) double CountdownEndServerTime = 0;
    // True while players are spawned but frozen before the match clock starts.
    bool IsPreMatchCountdown() const;
    // Every machine keeps the last kills it received for the HUD feed.
    TArray<FERKillFeedEntry> KillFeed;
    UFUNCTION(NetMulticast, Reliable) void MulticastClaymoreDetonation(FVector_NetQuantize Position, TSubclassOf<class AERGrenadeExplosion> Effect);
    UFUNCTION(NetMulticast, Reliable) void MulticastKillFeed(const FERKillFeedEntry& Entry);
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};

UCLASS()
class FDM_API AERTeamPlayerStart : public APlayerStart
{
    GENERATED_BODY()
public:
    UPROPERTY(EditAnywhere, BlueprintReadWrite) EERTeam Team = EERTeam::Alpha;
};

UCLASS()
class FDM_API AERGameMode : public AGameMode
{
    GENERATED_BODY()
public:
    AERGameMode();
    const FEROutdoorLighting& GetOutdoorLighting() const { return OutdoorLighting; }
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Recon") TSubclassOf<class AERReconDirector> ReconClass;
    UPROPERTY(EditDefaultsOnly, Category="Skull Hunt") TSubclassOf<class AERSkull> SkullClass;
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) int32 ScoreLimit = 50;
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite) float MatchDuration = 600;
    UPROPERTY(EditDefaultsOnly, BlueprintReadWrite, Category="Training") TSubclassOf<class AERCharacter> TrainingTargetPawnClass;
    virtual UClass* GetDefaultPawnClassForController_Implementation(AController* InController) override;
    virtual void PostLogin(APlayerController* Player) override;
    virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
    virtual void BeginPlay() override;
    virtual void PreLogin(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, FString& ErrorMessage) override;
    virtual void Logout(AController* Player) override;
    virtual FString InitNewPlayer(APlayerController* Player, const FUniqueNetIdRepl& Id, const FString& Options, const FString& Portal) override;
    virtual void HandleStartingNewPlayer_Implementation(APlayerController* Player) override;
    virtual bool ReadyToStartMatch_Implementation() override;
    virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;
    virtual void RestartPlayer(AController* Player) override;
    virtual void HandleMatchHasStarted() override;
    int32 RememberMatchAttacker(const AERPlayerState* State) { return MatchStats.RememberParticipant(State); }
    void RecordMatchDamage(const AERCharacter& Victim, const AController* Attacker,
        const FERMessageDamage& Facts, const FHitResult* Hit, float HealthLost, float ArmorLost)
    {
        MatchStats.Record(Victim, Attacker, Facts, Hit, HealthLost, ArmorLost);
    }
    void RecordDeath(class AERCharacter* Victim, AController* Killer, const struct FERMessageDamage* Facts = nullptr);
    float PreMatchCountdownSeconds() const;
    void RequestRespawn(AController* Player);
    int32 GetNumTestBots() const { return TestBots.Num(); }
    int32 GetMaxPlayers() const { return MaxHumanPlayers; }
    bool HasOpenPlayerSlot();
    bool IsLobby() const { return bLobby; }
    bool IsSpawningPresetPawn() const { return bSpawningPresetPawn; }
    void CheckLobby(const APlayerState* LeavingPlayer = nullptr);
    static FString SanitizeName(const FString& Name);
private:
    FERMatchStats MatchStats;
    bool bAimTrackingLab = false;
    UPROPERTY() TObjectPtr<class AERAimTrackingLab> AimTrackingLab;
    FEROutdoorLighting OutdoorLighting;
    friend class AERSkull;
    void DropSkull(const AERCharacter& Victim, EERTeam Team);
    void CollectSkull(AERPlayerState& Collector, int32 DroppedBy);
    EERMatchMode MatchMode = EERMatchMode::TeamDeathmatch;
    friend class AERIndustrialMapProbe;
    friend class AERCapacityProbe;
    int32 LobbyMatchTeamSize = 0;
    int32 MaxHumanPlayers = ERServer::DefaultMaxPlayers;
    TWeakObjectPtr<class AERProceduralMap> PreparedSpawnMap;
    uint32 PreparedLayoutRevision = MAX_uint32;
    int32 PreparedSpawnSeed = 0;
    void PrepareTeamStarts();
    AERTeamPlayerStart* ChooseScoredStart(EERTeam Team,const TArray<AERTeamPlayerStart*>& Clear);
    TSharedPtr<struct FERSpawnMemory> SpawnMemory;
    class AERTeamPlayerStart* FindAdditionalStart(AController* Player, TConstArrayView<AERTeamPlayerStart*> Anchors);
    bool bSpawningPresetPawn = false;
    bool bLobby = false;
    bool BeginMapBallot();
    bool TravelToWinner();
    void ClearBallot();
    void ResetLobby();
    bool bRoundTravelPending = false;
    EERTeam NextTieTeam = EERTeam::Alpha;
    int32 DesiredBots = 0;
    bool bStationaryBots = false;
    bool bMovementBots = false;
    bool bConfiguredBots = false;
    int32 AlphaBotCount = 0;
    int32 OmegaBotCount = 0;
    TArray<double> PendingHumanSlots;
    UPROPERTY() TArray<TObjectPtr<class AERBotController>> TestBots;
    FTimerHandle MatchTimer;
    TArray<int32> BotWeaponBag;
    FRandomStream BotWeaponRandom;
    void SelectBotSpawnWeapon(class AERBotController* Bot, class AERCharacter* Character);
    void FillBots();
    void RemoveBot();
    void PrunePendingSlots();
    void CheckMatch();
    void FinishRound();
    void ResetRound(bool AllowMapTravel=true);
    void AssignTeam(AERPlayerState* Player);
};
