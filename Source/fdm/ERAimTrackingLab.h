#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "ERAimTrackingLab.generated.h"

// Standalone practice arena above Depot. Automated probes are development-only.
UCLASS()
class AERAimTrackingLab : public AActor
{
    GENERATED_BODY()
public:
    AERAimTrackingLab();
    static bool Requested(const UWorld* World);
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void Tick(float DeltaSeconds) override;
    AActor* ChooseStart(AController* Player) const;
private:
    UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> Fixture;
    UPROPERTY() TObjectPtr<class AERTeamPlayerStart> CentreStart;
    UPROPERTY() TObjectPtr<class AERTeamPlayerStart> OrbitStart;
    TWeakObjectPtr<class AERCharacter> PlayerLife, BotLife;
    FVector Centre = FVector(0, 0, 5000);
    float Radius = 1000;
    double StartedAt = -1, NextStatusAt = 0, LifeStartedAt = 0;
    int32 Lives = 0, InitialBotAmmo = 0;
    bool bProbe = false, bKilled = false, bFailed = false;
#if !UE_BUILD_SHIPPING
    bool bClickProbe = false, bClickPending = false;
    int32 Clicks = 0;
    uint32 ShotsBeforeClick = 0;
    double LastClick = -10, HoldUntil = 0;
    FVector ClickEye, ClickDirection, ClickHead;
    void ProbeClicks(class AERPlayerController* PC, class AERCharacter* Player, class AERCharacter* Target);
#endif
    bool bLinearMouseProbe = false;
    int32 MouseStep = 0;
    FRotator MouseTurn = FRotator::ZeroRotator;
    void ProbeLinearMouse(class AERPlayerController* PC, float DeltaSeconds);
    bool bBotFired = false;
    bool bExercisedLimits = false;
    bool bSawRun = false, bSawSprint = false, bSawJump = false, bSawRestart = false;
    double MaxRadiusError = 0, TravelAngle = 0, LastAngle = 0;
    TArray<float> FrameTimes;
    void Check(bool Passed, const TCHAR* Label);
};
