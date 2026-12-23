#include "ERAimTrackingLab.h"
#include "Engine/StaticMesh.h"
#if PLATFORM_MAC
#include "Mac/ERLabPresentation.h"
#endif
#include "ERBotController.h"
#include "ERCharacter.h"
#include "ERMatch.h"
#include "ERMovement.h"
#include "ERPlayerController.h"
#include "ERWeapon.h"
#include "ERWeaponBallistics.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/BodySetup.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Camera/PlayerCameraManager.h"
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
    return World && World->GetNetMode() == NM_Standalone &&
        UGameplayStatics::GetCurrentLevelName(World) == TEXT("L_Depot") &&
        (World->URL.HasOption(TEXT("ERAimTrackingLab")) || FParse::Param(FCommandLine::Get(), TEXT("ERAimTrackingLab")));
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
#if !UE_BUILD_SHIPPING
    bProbe = FParse::Param(FCommandLine::Get(), TEXT("ERAimTrackingProbe"));
    bClickProbe = bProbe && FParse::Param(FCommandLine::Get(), TEXT("ERTrackingClicks"));
    bLinearMouseProbe = bProbe && FParse::Param(FCommandLine::Get(), TEXT("ERLinearMouseProbe"));
#endif
    bool Observe = false;
#if !UE_BUILD_SHIPPING
    Observe = bClickProbe;
#endif
#if PLATFORM_MAC
    Observe = Observe || !bProbe;
#if !UE_BUILD_SHIPPING
    if (FParse::Param(FCommandLine::Get(), TEXT("ERLabTiming")))
        FWorldDelegates::OnWorldPreActorTick.AddWeakLambda(this, [this](UWorld* World, ELevelTick, float)
        {
            if (World==GetWorld()) ERLabPresentation::BeginTick();
        });
#endif
#endif
    // Wait for all actors to finish updating the pose used by the viewport.
    if (Observe) FWorldDelegates::OnWorldPostActorTick.AddWeakLambda(this, [this](UWorld* World, ELevelTick, float)
    {
        if (World != GetWorld() || !PlayerLife.IsValid() || !BotLife.IsValid() || !IsActorTickEnabled()) return;
        auto* PC = Cast<AERPlayerController>(World->GetFirstPlayerController());
        if (!PC) return;
#if PLATFORM_MAC
        ERLabPresentation::Record(PC, PlayerLife.Get(), BotLife.Get());
        auto* Movement = CastChecked<UERMovement>(PlayerLife->GetCharacterMovement());
        if (Movement->FireInput.Held) Movement->FireView = Movement->VisibleView(false);
#endif
#if !UE_BUILD_SHIPPING
        if (bClickProbe) ProbeClicks(PC, PlayerLife.Get(), BotLife.Get());
#endif
    });
    UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_LAB_READY radius_m=%.1f"), Radius/100);
}

void AERAimTrackingLab::EndPlay(const EEndPlayReason::Type Reason)
{
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(this);
    FWorldDelegates::OnWorldPreActorTick.RemoveAll(this);
#if PLATFORM_MAC
    ERLabPresentation::Stop(GetWorld());
#endif
    Super::EndPlay(Reason);
}

AActor* AERAimTrackingLab::ChooseStart(AController* Player) const
{
    return Cast<AERBotController>(Player) ? OrbitStart.Get() : CentreStart.Get();
}

#if !UE_BUILD_SHIPPING
void AERAimTrackingLab::Check(bool Passed, const TCHAR* Label)
{
    bFailed |= !Passed;
    UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_%s %s"), Passed ? TEXT("PASS") : TEXT("FAIL"), Label);
}

void AERAimTrackingLab::ProbeClicks(AERPlayerController* PC, AERCharacter* Player, AERCharacter* Target)
{
    const double Now = GetWorld()->GetTimeSeconds();
    auto* Rifle = Player->Weapon.Get();
    const auto Click = [PC](EInputEvent Event)
    {
        FInputKeyEventArgs Args;
        Args.Key = PC->ControlKey(EKeys::LeftMouseButton);
        Args.Event = Event;
        Args.AmountDepressed = Event == IE_Pressed ? 1.f : 0.f;
        Args.EventTimestamp = FPlatformTime::Cycles64();
        PC->InputKey(Args);
    };
    if (bClickPending && Rifle)
    {
        Click(IE_Released);
        bClickPending = false;
        const auto* Hit = Rifle->LastShotPelletHits.IsEmpty() ? nullptr : &Rifle->LastShotPelletHits[0];
        const bool Fired = Rifle->AuthorizedShotCount == ShotsBeforeClick + 1;
        const bool HeadHit = Fired && Hit && Hit->GetActor() == Target &&
            ERWeaponBallistics::ZoneForBone(Hit->BoneName) == ERWeaponBallistics::EHitZone::Head;
        const double Range = FVector::Distance(ClickHead, ClickEye);
        const double AimError = (Rifle->LastShotAimDirection - ClickDirection).Size() * Range;
        const double Spread = (Rifle->LastShotDirection - Rifle->LastShotAimDirection).Size() * Range;
        ++Clicks;
        UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_RESULT shot=%d dt_ms=%.2f aim_cm=%.3f spread_cm=%.3f fired=%d bone=%s head=%d"),
            Clicks, (Now-LastClick)*1000, AimError, Spread, Fired, Hit ? *Hit->BoneName.ToString() : TEXT("none"), HeadHit);
        Check(HeadHit && AimError < .5 && Rifle->LastShotTraceStart.Equals(ClickEye, .5), TEXT("scoped_click_matches_view"));
    }
    if (Clicks == 4 || Now - StartedAt > 40)
    {
        Check(Clicks == 4, TEXT("four_scoped_clicks"));
        UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_COMPLETE %s"), bFailed ? TEXT("FAIL") : TEXT("PASS"));
        FPlatformMisc::RequestExitWithStatus(false, bFailed ? 1 : 0);
        SetActorTickEnabled(false);
        return;
    }
    if (!Rifle || Target->Health->bDead || Now - LastClick < 1.6 || Now-StartedAt < 4.0) return;
    auto* Bot = CastChecked<AERBotController>(Target->GetController());
    Bot->TrackingMode = Clicks % 2 == 0 ? 1 : 2;
    const int32 Zoom = Clicks < 2 ? 1 : 2;
    if (Rifle->ScopeLevel != Zoom) { Rifle->ServerCycleScope(); return; }
    const auto* Body = Target->GetMesh()->GetBodyInstance(TEXT("head"));
    if (!Body || !Body->GetBodySetup()) return;
    // Use the animated bone and fixed local geometry, never live physics as the aim reference.
    const FVector Local = Body->GetBodySetup()->AggGeom.CalcAABB(FTransform::Identity).GetCenter();
    const FVector Head = Target->GetMesh()->GetSocketTransform(TEXT("head")).TransformPosition(Local);
    const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
    const FVector Axis = PC->PlayerCameraManager->GetCameraRotation().Vector();
    FVector SeenHead = Head, SeenEye = Eye, SeenAxis = Axis;
    double Speed = Target->GetVelocity().Size2D();
    // Keep tracking while pressing. Queue mouse counts for the next input tick
    // without changing the camera frame on which we decide to click.
    const float Dt = GetWorld()->GetDeltaSeconds();
    const FRotator Desired = (Head + Target->GetVelocity()*Dt - Eye).Rotation();
    const FRotator Delta = (Desired - PC->PlayerCameraManager->GetCameraRotation()).GetNormalized();
    const auto Move = [&](FKey Key, double Degrees)
    {
        FInputKeyEventArgs Args;
        Args.Key = Key;
        Args.Event = IE_Axis;
        // The isolated test profile starts at 50% sensitivity.
        Args.AmountDepressed = float(FMath::RoundToInt32(Degrees / (.028 * Rifle->GetScopeFOV() / 90.)));
        Args.DeltaTime = Dt;
        Args.NumSamples = 1;
        Args.EventTimestamp = FPlatformTime::Cycles64();
        PC->InputKey(Args);
    };
#if PLATFORM_MAC
    const bool Presented = FParse::Param(FCommandLine::Get(), TEXT("ERLabTiming"));
    if (Presented)
    {
        // Stop the pan once a centred frame enters the queue. The target
        // keeps moving while we wait for that frame to reach the display.
        if (Now >= HoldUntil)
        {
            if (Now-LifeStartedAt > 1 && Rifle->GetScopeSettle()==0 &&
                FVector::CrossProduct(Head-Eye, Axis).Size() < 3 && FVector::DotProduct(Head-Eye, Axis)>0 &&
                Speed > (Bot->TrackingMode==1 ? 300 : 600))
                HoldUntil = Now + .22;
            else PC->SetControlRotation(Desired - Player->GetRecoilRotation());
        }
        const auto* View = ERLabPresentation::ProbeView();
        if (!View || View->Target.Get()!=Target || View->Zoom!=Zoom) return;
        SeenHead = View->Head;
        SeenEye = View->Eye;
        SeenAxis = View->Rotation.Vector();
        Speed = View->Speed;
        if (Now >= HoldUntil || View->Time < HoldUntil-.221) return;
    }
    else
#endif
    {
        Move(EKeys::MouseX, Delta.Yaw);
        Move(EKeys::MouseY, Delta.Pitch);
    }
    const double Error = FVector::CrossProduct(SeenHead - SeenEye, SeenAxis).Size();
    if (Now - LifeStartedAt > 1 && Rifle->GetScopeSettle() == 0 && Error < 3 &&
        FVector::DotProduct(SeenHead - SeenEye, SeenAxis) > 0 && Speed > (Bot->TrackingMode == 1 ? 300 : 600))
    {
        ClickEye = SeenEye; ClickDirection = SeenAxis; ClickHead = SeenHead;
        LastClick = Now; ShotsBeforeClick = Rifle->AuthorizedShotCount;
        UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_CLICK shot=%d zoom=%d speed=%.1f centre_cm=%.3f fps=%.1f"),
            Clicks+1, Zoom, Speed, Error, 1.f/FMath::Max(Dt, .00001f));
        if (FParse::Param(FCommandLine::Get(), TEXT("ERAimTrackingCapture")))
            FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Testing/TrackingClick%d.png"), Clicks+1), true, false);
        Click(IE_Pressed);
        bClickPending = true;
    }
}

void AERAimTrackingLab::ProbeLinearMouse(AERPlayerController* PC, float DeltaSeconds)
{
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
    if (MouseStep >= 18)
    {
        // Isolated counts on each axis, a pause and reversals. The final pass
        // scales the injected delta like a 10-degree FOV at minimum sensitivity.
        static constexpr int32 Steps[] = {1, 1, 0, -1, -1, 0};
        constexpr int32 Length = UE_ARRAY_COUNT(Steps);
        const int32 Index = MouseStep - 18;
        const int32 Pass = Index / Length;
        const int32 Frame = Index % Length;
        auto* GI = GetGameInstance<UERGameInstance>();
        if (Index > 0)
        {
            const int32 Previous = (Index - 1) / Length;
            const int32 Sample = (Index - 1) % Length;
            int32 Sum = 0;
            for (int32 I = 0; I <= Sample; ++I) Sum += Steps[I];
            const double Angle = Sum * (Previous == 2 ? .007 / 9. : .028);
            const FRotator Expected(Previous == 1 ? Angle : 0., Previous == 1 ? 0. : Angle, 0.);
            const FRotator Actual = PC->GetControlRotation().GetNormalized();
            const FRotator Camera = PC->PlayerCameraManager->GetCameraRotation().GetNormalized();
            UE_LOG(LogTemp, Display, TEXT("ER_TRACKING_FINE pass=%d frame=%d expected=%.7f control=%.7f,%.7f camera=%.7f,%.7f"),
                Previous, Sample, Angle, Actual.Yaw, Actual.Pitch, Camera.Yaw, Camera.Pitch);
            if (!Actual.Equals(Expected, .00005)) Check(false, TEXT("fine_mouse_control"));
            if (!Camera.Equals(Expected, .00005)) Check(false, TEXT("fine_mouse_camera"));
        }
        if (Pass == 3)
        {
            GI->SetMouseSensitivity(.5f);
            bLinearMouseProbe = false;
            Check(!bFailed, TEXT("fine_mouse_response"));
            return;
        }
        if (Pass == 2 && Frame == 0) GI->SetMouseSensitivity(0.f);
        if (Steps[Frame] != 0)
            Send(Pass == 1 ? EKeys::MouseY : EKeys::MouseX, Steps[Frame] / (Pass == 2 ? 9.f : 1.f));
    }
    if (MouseStep == 0)
    {
        const auto* GI = GetGameInstance<UERGameInstance>();
        Check(GI && GI->GetMouseSensitivity() == .5f, TEXT("linear_mouse_profile"));
        PC->SetControlRotation(FRotator::ZeroRotator);
        Send(EKeys::MouseX, 32);
        Send(EKeys::MouseY, 16);
    }
    else if (MouseStep <= 18)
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
}
#endif

void AERAimTrackingLab::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    auto* Mode = GetWorld()->GetAuthGameMode<AERGameMode>();
    auto* PC = Cast<AERPlayerController>(GetWorld()->GetFirstPlayerController());
    auto* PlayerCharacter = PC ? Cast<AERCharacter>(PC->GetPawn()) : nullptr;
    TActorIterator<AERBotController> BotIterator(GetWorld());
    AERBotController* Bot = BotIterator ? *BotIterator : nullptr;
    auto* BotCharacter = Bot ? Cast<AERCharacter>(Bot->GetPawn()) : nullptr;
    if (!Mode || !Mode->IsMatchInProgress() || !PlayerCharacter || !BotCharacter || !BotCharacter->Weapon) return;
    const double Now = GetWorld()->GetTimeSeconds();
    if (StartedAt < 0)
    {
        StartedAt = Now;
#if PLATFORM_MAC
        if (!bProbe || FParse::Param(FCommandLine::Get(), TEXT("ERLabTiming")))
        {
            const bool Started = ERLabPresentation::Start(GetWorld());
            if (!Started) UE_LOG(LogTemp, Display, TEXT("ER_LAB_PRESENTATION unavailable"));
        }
#endif
    }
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
#if !UE_BUILD_SHIPPING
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
    if (bClickProbe) return;
    if (bLinearMouseProbe && Age >= 1)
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
