#include "ERAimTrackingLab.h"
#include "ERBotController.h"
#include "ERCharacter.h"
#include "ERMatch.h"
#include "ERMovement.h"
#include "ERPlayerController.h"
#include "ERWeapon.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

AERAimTrackingLab::AERAimTrackingLab()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PostUpdateWork;
    Fixture = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("TrackingArena"));
    RootComponent = Fixture;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    Fixture->SetStaticMesh(Cube.Object);
    Fixture->SetCollisionProfileName(TEXT("BlockAll"));
}

bool AERAimTrackingLab::Requested(const UWorld* World)
{
#if !UE_BUILD_SHIPPING
    return World && World->GetNetMode() == NM_Standalone &&
        UGameplayStatics::GetCurrentLevelName(World) == TEXT("L_Depot") &&
        (World->URL.HasOption(TEXT("ERAimTrackingLab")) || FParse::Param(FCommandLine::Get(), TEXT("ERAimTrackingLab")));
#else
    return false;
#endif
}

void AERAimTrackingLab::BeginPlay()
{
    Super::BeginPlay();
    if (!Requested(GetWorld())) { Destroy(); return; }
    // The command-line value is metres; the default is ten metres too.
    if (!FParse::Value(FCommandLine::Get(), TEXT("ERAimTrackingRadius="), Radius)) Radius = 10;
    Radius = FMath::IsFinite(Radius) ? FMath::Clamp(Radius, 5.f, 20.f) * 100.f : 1000.f;
    const float Extent = Radius + 600;
    const auto Box = [&](const FVector& Position, const FVector& Size, float Yaw = 0.f)
    { Fixture->AddInstance(FTransform(FRotator(0, Yaw, 0), Centre + Position, Size / 100)); };
    Box(FVector(0,0,-25), FVector(Extent*2,Extent*2,50));
    for (int32 Side = 0; Side < 4; ++Side)
    {
        const FRotator Rotation(0, Side*90.f, 0);
        Box(Rotation.RotateVector(FVector(Extent,0,200)), FVector(40,Extent*2,400), Side*90.f);
    }
    // Shallow painted-looking markers sit outside the actual running line.
    for (int32 Segment = 0; Segment < 64; ++Segment)
    {
        const float Angle = Segment * 2.f * PI / 64.f;
        Box(FVector(FMath::Cos(Angle),FMath::Sin(Angle),0)*(Radius+100)+FVector(0,0,1), FVector(8,45,2), FMath::RadiansToDegrees(Angle));
    }
    Box(FVector(0,0,1), FVector(120,8,2));
    Box(FVector(0,0,1), FVector(8,120,2));
    CentreStart = GetWorld()->SpawnActor<AERTeamPlayerStart>(Centre + FVector(0,0,96), FRotator::ZeroRotator);
    OrbitStart = GetWorld()->SpawnActor<AERTeamPlayerStart>(Centre + FVector(Radius,0,96), FRotator(0,90,0));
    bProbe = FParse::Param(FCommandLine::Get(), TEXT("ERAimTrackingProbe"));
    bLinearMouseProbe = bProbe && FParse::Param(FCommandLine::Get(), TEXT("ERLinearMouseProbe"));
    UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_LAB_READY radius_m=%.1f"), Radius/100);
}

AActor* AERAimTrackingLab::ChooseStart(AController* Player) const
{
    return Cast<AERBotController>(Player) ? OrbitStart.Get() : CentreStart.Get();
}

void AERAimTrackingLab::Check(bool Passed, const TCHAR* Label)
{
    bFailed |= !Passed;
    UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_%s %s"), Passed ? TEXT("PASS") : TEXT("FAIL"), Label);
}

void AERAimTrackingLab::ProbeLinearMouse(AERPlayerController* PC, float DeltaSeconds)
{
#if !UE_BUILD_SHIPPING
    // TG_PostUpdateWork: each input below is consumed on the next player tick.
    // Send one fast diagonal, reverse it over 16 frames, then check for drift.
    const auto Send = [&](FKey Key, float Counts)
    {
        FInputKeyEventArgs Args;
        Args.Key = Key;
        Args.Event = IE_Axis;
        Args.AmountDepressed = Counts;
        Args.DeltaTime = DeltaSeconds;
        Args.NumSamples = 1;
        Args.EventTimestamp = FPlatformTime::Cycles64();
        PC->InputKey(Args);
    };
    if (MouseStep == 0)
    {
        const auto* GI = GetGameInstance<UERGameInstance>();
        Check(GI && GI->GetMouseSensitivity() == .5f, TEXT("linear_mouse_profile"));
        PC->SetControlRotation(FRotator::ZeroRotator);
        Send(EKeys::MouseX, 32);
        Send(EKeys::MouseY, 16);
    }
    else
    {
        const FRotator Actual = PC->GetControlRotation().GetNormalized();
        if (MouseStep == 1)
        {
            MouseTurn = Actual;
            // Mouse axis scale, midpoint sensitivity and legacy controller scale.
            constexpr double DegreesPerCount = .07 * .16 * 2.5;
            Check(FMath::Abs(Actual.Yaw - 32 * DegreesPerCount) < .001 &&
                FMath::Abs(Actual.Pitch - 16 * DegreesPerCount) < .001, TEXT("linear_mouse_distance"));
        }
        const double Remaining = FMath::Max(0., (17. - MouseStep) / 16.);
        const FRotator Difference = (Actual - MouseTurn * Remaining).GetNormalized();
        const double Error = FMath::Max(FMath::Abs(Difference.Pitch), FMath::Abs(Difference.Yaw));
        if (Error > .001) Check(false, TEXT("linear_mouse_increment"));
        if (MouseStep <= 16)
        {
            Send(EKeys::MouseX, -2);
            Send(EKeys::MouseY, -1);
        }
        if (MouseStep == 18)
        {
            Check(Actual.IsNearlyZero(.001), TEXT("linear_mouse_returns_to_origin"));
            UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_LINEAR yaw=%.5f pitch=%.5f residual=%.6f"), MouseTurn.Yaw, MouseTurn.Pitch, Error);
        }
    }
    ++MouseStep;
#endif
}

void AERAimTrackingLab::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
#if !UE_BUILD_SHIPPING
    auto* Mode = GetWorld()->GetAuthGameMode<AERGameMode>();
    auto* PC = Cast<AERPlayerController>(GetWorld()->GetFirstPlayerController());
    auto* PlayerCharacter = PC ? Cast<AERCharacter>(PC->GetPawn()) : nullptr;
    TActorIterator<AERBotController> BotIterator(GetWorld());
    AERBotController* Bot = BotIterator ? *BotIterator : nullptr;
    auto* BotCharacter = Bot ? Cast<AERCharacter>(Bot->GetPawn()) : nullptr;
    if (!Mode || !Mode->IsMatchInProgress() || !PlayerCharacter || !BotCharacter || !BotCharacter->Weapon) return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (StartedAt < 0) StartedAt = Now;
    if (PlayerLife.Get() != PlayerCharacter || PC->WasInputKeyJustPressed(EKeys::F5))
    {
        PlayerLife = PlayerCharacter;
        PlayerCharacter->TeleportTo(CentreStart->GetActorLocation(), FRotator::ZeroRotator);
        PC->SetControlRotation(FRotator::ZeroRotator);
        PlayerCharacter->GetCharacterMovement()->StopMovementImmediately();
    }
    // Start in the middle; movement remains available to compare the player's
    // own running/aiming. Respawning returns to the centre through ChooseStart.
    if (PlayerCharacter->Health->bDead && Now >= PC->RespawnAllowedAt) { Mode->RequestRespawn(PC); return; }
    if (BotLife.Get() != BotCharacter)
    {
        BotLife = BotCharacter; ++Lives; LifeStartedAt = Now;
        Bot->bTrackingOrbit = true; Bot->bTrainingTarget = false;
        Bot->TrackingCentre = Centre; Bot->TrackingRadius = Radius;
        FString MotionMode;
        FParse::Value(FCommandLine::Get(), TEXT("ERAimTrackingMode="), MotionMode);
        Bot->TrackingMode = MotionMode == TEXT("run") ? 1 : MotionMode == TEXT("sprint") ? 2 : 0;
        Bot->bTrackingJumps = !FParse::Param(FCommandLine::Get(), TEXT("ERAimTrackingNoJump"));
        if (const auto* PlayerState = PC->GetPlayerState<AERPlayerState>())
            Bot->GetPlayerState<AERPlayerState>()->Team = PlayerState->Team == EERTeam::Alpha ? EERTeam::Omega : EERTeam::Alpha;
        BotCharacter->TeleportTo(OrbitStart->GetActorLocation(), OrbitStart->GetActorRotation());
        BotCharacter->GetCharacterMovement()->StopMovementImmediately();
        Bot->SetControlRotation(OrbitStart->GetActorRotation());
        Bot->ResetLife();
        // A tracking target is immediately hittable on each life.
        BotCharacter->Health->ProtectionEndServerTime = 0;
        InitialBotAmmo = BotCharacter->Weapon->MagazineAmmo;
        LastAngle = 0;
        UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_LIFE number=%d"), Lives);
    }
    // Refill reserves, retaining normal magazine capacity and reload timing.
    for (const auto& Item : PlayerCharacter->Inventory)
        if (Item && Item->Data && Item->Data->Payload == EERPayload::Bullet) Item->ReserveAmmo = FMath::Max(Item->ReserveAmmo, 300);
    const auto* Movement = CastChecked<UERMovement>(BotCharacter->GetCharacterMovement());
    const double Speed = BotCharacter->GetVelocity().Size2D();
    const FVector Offset = BotCharacter->GetActorLocation() - Centre;
    const double Age = Now - StartedAt;
    if (!BotCharacter->Health->bDead && Now - LifeStartedAt > 2)
    {
        MaxRadiusError = FMath::Max(MaxRadiusError, FMath::Abs(Offset.Size2D() - Radius));
        bSawRun |= !Movement->IsSprinting() && Speed > 300;
        bSawSprint |= Movement->IsSprinting() && Speed > 550;
        bSawJump |= Movement->IsFalling() && BotCharacter->GetVelocity().Z > 100;
        bSawRestart |= Lives >= 2 && Speed > 300;
        const double Angle = FMath::Atan2(Offset.Y, Offset.X);
        TravelAngle += FMath::Abs(FMath::FindDeltaAngleRadians(LastAngle, Angle));
        LastAngle = Angle;
    }
    FrameTimes.Add(float(FApp::GetDeltaTime() * 1000));
    if (Now >= NextStatusAt)
    {
        NextStatusAt = Now + .5;
        if (bProbe) UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_SAMPLE age=%.1f speed=%.1f sprint=%d intent=%d falling=%d vz=%.1f radius=%.1f"),
            Age, Speed, Movement->IsSprinting(), Movement->bSprintHeld, Movement->IsFalling(), BotCharacter->GetVelocity().Z, Offset.Size2D());
        FrameTimes.Sort();
        const float Median = FrameTimes[FrameTimes.Num()/2];
        const float P95 = FrameTimes[FMath::Min(FrameTimes.Num()-1, FMath::FloorToInt32(FrameTimes.Num()*.95))];
        if (GEngine)
        {
            GEngine->AddOnScreenDebugMessage(91201, .6f, FColor::Cyan,
                FString::Printf(TEXT("AIM TRACKING LAB | %.0fm | %s | %.1f km/h | life %d"), Radius/100,
                    BotCharacter->Health->bDead ? TEXT("RESPAWNING") : Movement->IsSprinting() ? TEXT("SPRINT") : TEXT("RUN"), Speed*.036, Lives));
            GEngine->AddOnScreenDebugMessage(91202, .6f, FColor::White,
                FString::Printf(TEXT("Frame median / p95: %.1f / %.1f ms | F5: back to centre | Esc: setup / exit"), Median, P95));
            if (const auto* GI = GetGameInstance<UERGameInstance>())
                GEngine->AddOnScreenDebugMessage(91203, .6f, FColor::White,
                    FString::Printf(TEXT("Mouse sensitivity %.0f%% | reserve ammo refills"), GI->GetMouseSensitivity()*100));
        }
        FrameTimes.Reset();
    }
    if (!bProbe) return;
    if (bLinearMouseProbe && Age >= 1 && MouseStep <= 18)
    {
        ProbeLinearMouse(PC, DeltaSeconds);
        return;
    }
    // The automated fixture alone follows the target for render captures.
    PC->SetControlRotation((BotCharacter->GetPawnViewLocation()-PlayerCharacter->GetPawnViewLocation()).Rotation());
    bBotFired |= BotCharacter->Weapon->MagazineAmmo != InitialBotAmmo;
    if (!bKilled && Age >= 22)
    {
        Check(bSawRun, TEXT("real_run"));
        Check(bSawSprint, TEXT("real_sprint"));
        Check(bSawJump, TEXT("real_jump"));
        Check(TravelAngle > 2*PI && MaxRadiusError < 150, TEXT("full_circle_bounded_radius"));
        Check(FVector::Dist2D(PlayerCharacter->GetActorLocation(), Centre) < 1, TEXT("player_at_centre"));
        UGameplayStatics::ApplyDamage(BotCharacter, 10000, PC, PlayerCharacter, nullptr);
        Check(BotCharacter->Health->bDead && Bot->bAwaitingRespawn, TEXT("death_enters_shared_respawn"));
        bKilled = true;
    }
    if (Age >= 32)
    {
        Check(bSawRestart && Lives == 2, TEXT("respawn_resumes_orbit"));
        Check(!bBotFired, TEXT("bot_never_fires"));
        Check(Mode->IsMatchInProgress(), TEXT("lab_keeps_running"));
        UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_COMPLETE %s max_radius_error_cm=%.1f angle=%.1f"), bFailed ? TEXT("FAIL") : TEXT("PASS"), MaxRadiusError, TravelAngle);
        FPlatformMisc::RequestExitWithStatus(false, bFailed ? 1 : 0);
        SetActorTickEnabled(false);
    }
    else if (Age >= 30 && !bExercisedLimits)
    {
        // Verify that crossing the ordinary score/time limits cannot interrupt practice.
        auto* State = GetWorld()->GetGameState<AERGameState>();
        State->AlphaScore = Mode->ScoreLimit;
        State->MatchEndServerTime = Now - 1;
        bExercisedLimits = true;
    }
    if (FParse::Param(FCommandLine::Get(), TEXT("ERAimTrackingCapture")) && Age >= 6 && Age-DeltaSeconds < 6)
        FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/TEXT("Testing/AimTrackingLab.png"), true, false);
#endif
}
