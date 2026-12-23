#include "ERMovement.h"
#include "ERServerSettings.h"
#include "ERShotHistory.h"
#if PLATFORM_MAC
#include "Mac/ERLabPresentation.h"
#endif
#include "ERCharacter.h"
#include "ERWeapon.h"
#include "ERLadder.h"
#include "ERProceduralMap.h"
#include "ERMatch.h"
#include "EngineUtils.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/GameStateBase.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/Character.h"
#include "Components/CapsuleComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/ConfigCacheIni.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
class FERSavedMove : public FSavedMove_Character
{
public:
    using Super = FSavedMove_Character;
    bool Walk = false, Climb = false, High = false, Sprint = false, Prone = false;
    FVector Start, End, RockInward=FVector::ZeroVector;
    float Elapsed = 0, Duration = 0;
    double Retry = 0;
    FERLocomotionState Posture;
    FERStaminaState InitialStamina;
    uint8 SprintSequence=0;
    bool PreviousSprint = false, LadderNeedsRelease = false;
    float ViewStamp=0, SceneTime=0;
    uint16 FireSequence=0;
    bool FireHeld=false;
    FERFireWeaponBinding FireWeapon;
    double SprintRequest = 0;
    virtual void Clear() override { Super::Clear(); Walk = Climb = High = Sprint = Prone = false; Elapsed = Duration = 0; Retry = 0; Start = End = RockInward = FVector::ZeroVector; Posture = FERLocomotionState(); InitialStamina = {}; SprintSequence = 0; PreviousSprint = LadderNeedsRelease = false; SprintRequest = 0; ViewStamp=SceneTime=0;FireSequence=0;FireHeld=false;FireWeapon=FERFireWeaponBinding(); }
    virtual uint8 GetCompressedFlags() const override
    {
        return Super::GetCompressedFlags() | (Walk ? FLAG_Custom_0 : 0) | (Climb ? FLAG_Custom_1 : 0) | (Sprint ? FLAG_Custom_2 : 0) | (Prone ? FLAG_Custom_3 : 0);
    }
    virtual bool CanCombineWith(const FSavedMovePtr& Other, ACharacter* Character, float MaxDelta) const override
    {
        const auto* Move = static_cast<const FERSavedMove*>(Other.Get());
        return FireSequence==Move->FireSequence && FireHeld==Move->FireHeld && FireWeapon==Move->FireWeapon && Duration == 0 && Move->Duration == 0 && Walk == Move->Walk && Climb == Move->Climb && Sprint == Move->Sprint && Prone == Move->Prone && Super::CanCombineWith(Other, Character, MaxDelta);
    }
    virtual bool IsImportantMove(const FSavedMovePtr& LastAcked) const override
    {
        const auto* Previous=static_cast<const FERSavedMove*>(LastAcked.Get());
        return !Previous || FireSequence!=Previous->FireSequence || FireHeld!=Previous->FireHeld || FireWeapon!=Previous->FireWeapon || Super::IsImportantMove(LastAcked);
    }
    virtual void SetMoveFor(ACharacter* Character, float Delta, FVector const& Accel, FNetworkPredictionData_Client_Character& Data) override
    {
        Super::SetMoveFor(Character, Delta, Accel, Data);
        const auto* Move = Cast<UERMovement>(Character->GetCharacterMovement());
        FireSequence=Move->FireInput.Sequence;FireHeld=Move->FireInput.Held;FireWeapon=Move->FireWeapon;
        ViewStamp=Move->FireView.Stamp;
        SceneTime=Move->FireView.SceneTime;
        if (ViewStamp>0 && (TimeStamp<ViewStamp || TimeStamp-ViewStamp>FERShotHistory::MaxRewind)) ViewStamp=0;
        LadderNeedsRelease=Move->bLadderNeedsRelease;
        InitialStamina = Move->Stamina;
        Posture = Move->Locomotion; PreviousSprint = Move->bPreviousSprintHeld; SprintRequest = Move->SprintRequestUntil;
        Walk = Move->bWalkHeld; Climb = Move->bClimbHeld; Sprint = Move->bSprintHeld; Prone = Move->bProneWanted;
        bForceNoCombine |= Move->IsTraversing() || Move->IsChangingPosture() || Sprint || Move->GetRecoveryRemaining() > 0;
        RockInward=Move->RockClimbInward;
        Start=Move->TraversalStart; End=Move->TraversalEnd; Elapsed=Move->TraversalElapsed; Duration=Move->TraversalDuration; Retry=Move->RetryAfter; High=Move->bHighClimb;
    }
    virtual void PostUpdate(ACharacter* Character, EPostUpdateMode Mode) override
    {
        Super::PostUpdate(Character, Mode);
        if (Mode != PostUpdate_Record) return;
        auto& Stamina = CastChecked<UERMovement>(Character->GetCharacterMovement())->Stamina;
        // Repeat the sequence on subsequent moves so a lost edge still gets reconciled.
        if (InitialStamina.SprintUntil != Stamina.SprintUntil || InitialStamina.RecoverUntil != Stamina.RecoverUntil)
            ++Stamina.Sequence;
        SprintSequence = Stamina.Sequence;
    }
    virtual void PrepMoveFor(ACharacter* Character) override
    {
        Super::PrepMoveFor(Character);
        auto* Move = Cast<UERMovement>(Character->GetCharacterMovement());
        Move->bLadderNeedsRelease=LadderNeedsRelease;
        Move->Stamina = InitialStamina;
        Move->Locomotion = Posture; Move->bPreviousSprintHeld = PreviousSprint; Move->SprintRequestUntil = SprintRequest;
        if(Character->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight()!=Posture.HalfHeight)
            Character->GetCapsuleComponent()->SetCapsuleHalfHeight(Posture.HalfHeight, true);
        Move->ApplyPosturePresentation();
        Move->bWalkHeld = Walk; Move->bClimbHeld = Climb; Move->bSprintHeld = Sprint; Move->bProneWanted = Prone;
        Move->RockClimbInward=RockInward;
        Move->TraversalStart=Start; Move->TraversalEnd=End; Move->TraversalElapsed=Elapsed; Move->TraversalDuration=Duration; Move->RetryAfter=Retry; Move->bHighClimb=High;
    }
};
class FERPredictionData : public FNetworkPredictionData_Client_Character
{
public:
    using Super = FNetworkPredictionData_Client_Character;
    FERPredictionData(const UCharacterMovementComponent& Movement) : Super(Movement) {}
    virtual FSavedMovePtr AllocateNewMove() override { return FSavedMovePtr(new FERSavedMove()); }
};
}
void FERNetworkMoveData::ClientFillNetworkMoveData(const FSavedMove_Character& Move,ENetworkMoveType Type)
{
    FCharacterNetworkMoveData::ClientFillNetworkMoveData(Move,Type);
    const auto& Saved=static_cast<const FERSavedMove&>(Move);
    SprintSequence=Saved.SprintSequence;
    ViewStamp=Saved.ViewStamp;
    SceneTime=Saved.SceneTime;
    FireSequence=Saved.FireSequence;FireHeld=Saved.FireHeld;FireWeapon=Saved.FireWeapon;
}
bool FERNetworkMoveData::Serialize(UCharacterMovementComponent& Movement,FArchive& Ar,UPackageMap* Map,ENetworkMoveType Type)
{
    const bool Result=FCharacterNetworkMoveData::Serialize(Movement,Ar,Map,Type);
    uint8 HasView=ViewStamp>0 ? 1:0;
    Ar.SerializeBits(&HasView,1);
    if(HasView) Ar<<ViewStamp<<SceneTime;
    else ViewStamp=SceneTime=0;
    Ar<<SprintSequence<<FireSequence;
    uint8 Held=FireHeld?1:0;Ar.SerializeBits(&Held,1);FireHeld=Held!=0;
    Ar<<FireWeapon.Slot;Ar<<FireWeapon.Revision;
    return Result && !Ar.IsError();
}
UERMovement::UERMovement()
{
    SetNetworkMoveDataContainer(NetworkMoveStorage);
    SetIsReplicatedByDefault(true);
    SetCrouchedHalfHeight(62.5f);
    MaxWalkSpeed = 1500.f / 3.6f; MaxWalkSpeedCrouched = 150.f;
    MaxAcceleration = 1000; GroundFriction = 3;
    bUseSeparateBrakingFriction = true; BrakingFriction = 0;
    BrakingDecelerationWalking = 850;
    MaxStepHeight = 30; JumpZVelocity = 460; GravityScale = 1.8f; AirControl = .2f;
}
double UERMovement::MotionOffset(double Along,double SampleSpeed,double SampleAcceleration,double PoseDelta)
{
    // A turn has almost no speed at its apex. Never divide by that speed.
    // Use the nearer solution of s = vt + at²/2, stopping at the apex if
    // the simulated mesh has overshot the reachable distance.
    const double V=FMath::Max(SampleSpeed,50.);
    const double A=FMath::Clamp(SampleAcceleration,-3500.,3500.);
    double Shift=Along/V;
    if(FMath::Abs(A)>100.)
    {
        const double D=V*V+2.*A*Along;
        Shift=D>0 ? 2.*Along/(V+FMath::Sqrt(D)) : -V/A;
    }
    // A presentation timing cue, never a change to the pose or hit volumes.
    if(SampleSpeed>=200. && FMath::Abs(A)<500.)
        Shift+=FMath::Clamp(.6*PoseDelta/SampleSpeed,-.015,.015);
    return FMath::Clamp(Shift,-.10,.16);
}

void UERMovement::SimulatedTick(float DeltaSeconds)
{
    // During SimulateMovement Unreal temporarily holds the mesh in world space.
    // Leave relative posture transforms to OnRep_Locomotion and character tick.
    Super::SimulatedTick(DeltaSeconds);
    LimitBrakingTravel();
}

void UERMovement::LimitBrakingTravel()
{
#if !UE_BUILD_SHIPPING
    VisualBrakeY=0;
#endif
    if(!CharacterOwner || CharacterOwner->GetLocalRole()!=ROLE_SimulatedProxy ||
        GetNetMode()!=NM_Client || !IsMovingOnGround())return;
    const auto* Player=CastChecked<AERCharacter>(CharacterOwner);
    const auto& Snapshot=Player->GetReplicatedMovement();
    const FVector SampleVelocity=Snapshot.LinearVelocity;
    const FVector Direction=SampleVelocity.GetSafeNormal2D();
    const double SampleSpeed=SampleVelocity.Size2D();
    const float Stamp=Player->MotionSampleTime;
    if(Stamp!=ProxyStamp)
    {
        const double Dt=Stamp-ProxyStamp;
        ProxyAcceleration=ProxyStamp>0 && Dt>.001 && Dt<=.2 ?
            FVector::DotProduct(SampleVelocity-ProxyVelocity,Direction)/Dt : 0.;
        ProxyStamp=Stamp;
        ProxyVelocity=SampleVelocity;
    }
    // Network smoothing can keep extrapolating at the last speed through
    // an entire packet gap. Limit only visual travel along a braking run.
    if(Stamp<=0 || SampleSpeed<=1. || ProxyAcceleration>=-800. || !Player->GetMesh() ||
        Player->GetMesh()->IsSimulatingPhysics() || Player->Health->bDead || IsOnLadder())return;
    const FVector Delta=Player->GetVisualCenter()-FRepMovement::RebaseOntoLocalOrigin(Snapshot.Location,Player);
    const double Along=FVector::DotProduct(Delta,Direction);
    const double Stop=SampleSpeed*SampleSpeed/(2.*FMath::Min(3500.,-ProxyAcceleration));
    if(Along<=Stop || Along>100. || (Delta-Direction*Along).SizeSquared2D()>400.)return;
    const FVector Correction=Direction*(Stop-Along);
    Player->GetMesh()->AddWorldOffset(Correction,false,nullptr,ETeleportType::TeleportPhysics);
#if !UE_BUILD_SHIPPING
    VisualBrakeY=Correction.Y;
#endif
}

float UERMovement::ProxySceneTime() const
{
    const auto* Player=CastChecked<AERCharacter>(CharacterOwner);
    const auto& Snapshot=Player->GetReplicatedMovement();
    const FVector SampleVelocity=Snapshot.LinearVelocity;
    const FVector Direction=SampleVelocity.GetSafeNormal2D();
    const double SampleSpeed=SampleVelocity.Size2D();
    const float Stamp=Player->MotionSampleTime;
    if(Stamp<=0 || SampleSpeed<=1.)return 0;
    const FVector Delta=Player->GetVisualCenter()-FRepMovement::RebaseOntoLocalOrigin(Snapshot.Location,Player);
    const double Along=FVector::DotProduct(Delta,Direction);
    if((Delta-Direction*Along).SizeSquared2D()>400. || FMath::Abs(Along)>SampleSpeed*.2+20.)return 0;
    double PoseDelta=0;
    if(Player->MotionLean && SampleSpeed>=200. && Player->GetMesh()->WasRecentlyRendered(.15f))
        PoseDelta=Player->UpperBodyTravel(Direction)-(int32(Player->MotionLean)-128)*.5;
    return Stamp+float(MotionOffset(Along,SampleSpeed,ProxyAcceleration,PoseDelta));
}

// One common clock across moving proxies. Neither the reticle nor the
// identity of an individual target participates in the choice.
static float DisplayedSceneTime(UWorld* World)
{
    TArray<float,TInlineAllocator<24>> Samples;
    for(TActorIterator<AERCharacter> It(World); It; ++It)
    {
        if(It->GetLocalRole()!=ROLE_SimulatedProxy || It->Health->bDead)continue;
        const float Time=CastChecked<UERMovement>(It->GetCharacterMovement())->ProxySceneTime();
        if(Time>0)Samples.Add(Time);
    }
    if(Samples.IsEmpty())return 0;
    Samples.Sort();
    return Samples[Samples.Num()/2];
}

FERFireView UERMovement::CaptureView() const
{
    FERFireView View;
    const auto* Player=Cast<AERCharacter>(CharacterOwner);
    if(!Player || !Player->Weapon || !Player->GetController())return View;
    View.Time=GetWorld()->GetTimeSeconds();
    View.Control=Player->GetControlRotation();
    View.Eye=Player->GetPawnViewLocation();
    View.Rotation=Player->GetEffectiveAimRotation();
    View.Revision=Player->WeaponSelectionRevision;
    View.Zoom=Player->Weapon->ScopeLevel;
    if(Player->HasAuthority()) View.Stamp=LastAcceptedMoveTimeStamp;
    else if(Player->GetLocalRole()==ROLE_AutonomousProxy)
    {
        View.Stamp=GetPredictionData_Client_Character()->CurrentTimeStamp;
        View.SceneTime=DisplayedSceneTime(GetWorld());
    }
    return View;
}

FERFireView UERMovement::VisibleView(bool Press) const
{
#if PLATFORM_MAC
    if(const auto* View=ERLabPresentation::Visible(Cast<AERCharacter>(CharacterOwner),Press))
        return *View;
#endif
    return LastFrame;
}

const FERFireView* UERMovement::ShotView() const
{
    const auto* Player=Cast<AERCharacter>(CharacterOwner);
    if(!Player || !Player->Weapon || !Player->Weapon->Data || FireView.Time<0 ||
        FireView.Revision!=Player->WeaponSelectionRevision || FireView.Zoom!=Player->Weapon->ScopeLevel)return nullptr;
    const double Age=GetWorld()->GetTimeSeconds()-FireView.Time;
    return Age>=0 && Age<=FERShotHistory::MaxRewind ? &FireView : nullptr;
}

void UERMovement::SetFireInput(bool Held,const FERFireWeaponBinding& SelectedWeapon)
{
    if(FireInput.Held==Held)return;
    FireInput.Held=Held;
    if(Held)
    {
        FireView=VisibleView(true);
        ++FireInput.Sequence;
        FireWeapon=SelectedWeapon;
    }
    SendMoveThisFrame();
}
void UERMovement::CallServerMovePacked(const FSavedMove_Character* NewMove,const FSavedMove_Character* PendingMove,
    const FSavedMove_Character* OldMove)
{
    // Unreal's normal redundancy search excludes the immediately preceding
    // move. At low fps that is often the frame on screen when the press lands.
    // Reuse only a vacant slot and only an actual, still unacknowledged move.
    FSavedMovePtr Referenced;
    if(NewMove)
    {
        const auto* Saved=static_cast<const FERSavedMove*>(NewMove);
        const bool Trigger=Saved->FireHeld || Saved->FireSequence!=PackedFireSequence;
        PackedFireSequence=Saved->FireSequence;
        if(Trigger && !OldMove && Saved->ViewStamp>0 && Saved->ViewStamp<NewMove->TimeStamp &&
            (!PendingMove || Saved->ViewStamp<PendingMove->TimeStamp))
        {
            for(const auto& Past : GetPredictionData_Client_Character()->SavedMoves)
                if(Past.IsValid() && Past->TimeStamp==Saved->ViewStamp && !Past->bOldTimeStampBeforeReset)
                {
                    Referenced=Past;
                    break;
                }
        }
    }
    Super::CallServerMovePacked(NewMove,PendingMove,OldMove ? OldMove : Referenced.Get());
}
void UERMovement::MoveAutonomous(float ClientTimeStamp,float DeltaTime,uint8 Flags,const FVector& NewAccel)
{
    Super::MoveAutonomous(ClientTimeStamp,DeltaTime,Flags,NewAccel);
    if(CharacterOwner && CharacterOwner->HasAuthority() && GetCurrentNetworkMoveData() && HasValidData())
    {
        bAcceptedNetworkMove=true;
        if(ClientTimeStamp<LastAcceptedMoveTimeStamp)
        {
            AcceptedViews.Reset();
            NextView=0;
        }
        LastAcceptedMoveServerTime=GetWorld()->GetTimeSeconds();
        LastAcceptedMoveTimeStamp=ClientTimeStamp;
    }
}
void UERMovement::ServerMove_PerformMovement(const FCharacterNetworkMoveData& MoveData)
{
    bAcceptedNetworkMove=false;
    Super::ServerMove_PerformMovement(MoveData);
    // The base has checked timestamps/readiness, applied view and movement, and
    // flushed its scoped transforms. Replays on the client never fire weapons.
    if(bAcceptedNetworkMove)
        if(auto* Character=Cast<AERCharacter>(CharacterOwner))
        {
            const auto& Intent=static_cast<const FERNetworkMoveData&>(MoveData);
            // Echo only an ordering token. The server computes both deadlines itself.
            Stamina.Sequence=Intent.SprintSequence;
            // Use this pawn's accepted history only. Both clocks must fit
            // the same bounded window.
            const FERFireView Current=CaptureView();
            FireView={};
            const bool NewPress=FERFireInputState::Newer(Intent.FireSequence,AcceptedFireInput.Sequence);
            const bool Continuing=Intent.FireSequence==AcceptedFireInput.Sequence && Intent.FireHeld && AcceptedFireInput.Held;
            if((NewPress || Continuing) && Intent.ViewStamp>0 && Intent.ViewStamp<LastAcceptedMoveTimeStamp &&
                LastAcceptedMoveTimeStamp-Intent.ViewStamp<=FERShotHistory::MaxRewind)
            {
                const FERFireView* Earlier=nullptr;
                const FERFireView* Later=&Current;
                for(const auto& Past : AcceptedViews)
                {
                    if(LastAcceptedMoveServerTime-Past.Time>FERShotHistory::MaxRewind)continue;
                    if(Past.Stamp==Intent.ViewStamp) {FireView=Past;break;}
                    if(Past.Stamp<Intent.ViewStamp && (!Earlier || Past.Stamp>Earlier->Stamp)) Earlier=&Past;
                    if(Past.Stamp>Intent.ViewStamp && Past.Stamp<Later->Stamp) Later=&Past;
                }
                if(FireView.Time<0 && Earlier)
                {
                    FireView=FERFireView::Between(*Earlier,*Later,Intent.ViewStamp);
#if !UE_BUILD_SHIPPING
                    if(FireView.Time>=0 && NewPress && FParse::Param(FCommandLine::Get(),TEXT("ERHitLagProbe")))
                        UE_LOG(LogTemp,Display,TEXT("ER_FRAME_BRACKET shot=%u"),uint32(Intent.FireSequence-1));
#endif
                }
                if(FireView.Time>=0)FireView.SceneTime=Intent.SceneTime;
            }
            if(AcceptedViews.Num()<64) AcceptedViews.Add(Current);
            else {AcceptedViews[NextView]=Current;NextView=(NextView+1)%64;}
            Character->ApplyFireMove(Intent.FireSequence,Intent.FireHeld,Intent.FireWeapon);
            bool Pressed=false;AcceptedFireInput.Receive(Intent.FireSequence,Intent.FireHeld,Pressed);
        }
}
void UERMovement::ServerMove_HandleMoveData(const FCharacterNetworkMoveDataContainer& MoveData)
{
    auto ChangesFire=[this](const FCharacterNetworkMoveData* Data)
    {
        const auto* Intent=static_cast<const FERNetworkMoveData*>(Data);
        return Intent && (Intent->FireSequence!=AcceptedFireInput.Sequence || Intent->FireHeld!=AcceptedFireInput.Held);
    };
    // An outer dual-move scope would defer the camera attachment until after
    // a trigger in its pending move. Enforce the flush server-side on edges.
    const bool Combined=bEnableServerDualMoveScopedMovementUpdates;
    if(ChangesFire(MoveData.GetNewMoveData()) || (MoveData.bHasPendingMove && ChangesFire(MoveData.GetPendingMoveData())) ||
        (MoveData.bHasOldMove && ChangesFire(MoveData.GetOldMoveData())))bEnableServerDualMoveScopedMovementUpdates=false;
    Super::ServerMove_HandleMoveData(MoveData);
    bEnableServerDualMoveScopedMovementUpdates=Combined;
}
void UERMovement::ApplyServerSettings()
{
    MaxWalkSpeed=ERServer::Get(GetWorld(),"Move.Run")/ .036f;
    MaxWalkSpeedCrouched=ERServer::Get(GetWorld(),"Move.Crouch")/.036f;
    MaxAcceleration=ERServer::Get(GetWorld(),"Move.Acceleration");
    BrakingDecelerationWalking=ERServer::Get(GetWorld(),"Move.Braking");
    GroundFriction=ERServer::Get(GetWorld(),"Move.Friction");
    MaxStepHeight=ERServer::Get(GetWorld(),"Move.Step")*100;
    JumpZVelocity=ERServer::Get(GetWorld(),"Move.Jump")*100;
    GravityScale=ERServer::Get(GetWorld(),"Move.Gravity");AirControl=ERServer::Get(GetWorld(),"Move.AirControl");
}
double UERMovement::SprintDuration() const { return ERServer::Get(GetWorld(),"Move.SprintDuration"); }
double UERMovement::RecoveryDuration() const { return ERServer::Get(GetWorld(),"Move.Recovery"); }
bool UERMovement::IsPreMatchFrozen() const
{
    const UWorld* World=GetWorld();
    const auto* State=World?World->GetGameState<AERGameState>():nullptr;
    return State && State->IsPreMatchCountdown();
}
float UERMovement::GetMaxSpeed() const
{
    const auto* C=Cast<AERCharacter>(CharacterOwner);
    if(C && C->Weapon && C->Weapon->bPlacingClaymore)return 0;
    if(IsPreMatchFrozen())return 0;
    if(IsRockClimbing())
    {
        const float Light=ERServer::Get(GetWorld(),"Move.LadderLight");
        const float Heavy=ERServer::Get(GetWorld(),"Move.LadderHeavy");
        return FMath::Min(Light,Heavy)*(2.f/3.f)/.036f;
    }
    if (IsOnLadder()) return LadderSpeed();
    if (IsMantling()) return 0;
    if (IsChangingPosture()) return ERServer::Get(GetWorld(),"Move.Posture")/.036f;
    float Speed=0;
    if (IsProne()) Speed=ERServer::Get(GetWorld(),"Move.Prone")/.036f;
    else if (Locomotion.HalfHeight < 92.f) Speed=ERServer::Get(GetWorld(),"Move.Crouch")/.036f;
    else if (IsSprinting()) Speed=ERServer::Get(GetWorld(),"Move.Sprint")/.036f;
    else Speed=(bWalkHeld ? ERServer::Get(GetWorld(),"Move.Walk") : ERServer::Get(GetWorld(),"Move.Run"))/.036f;
    if(CharacterOwner && GetWorld())
    {
        const FVector Feet=CharacterOwner->GetActorLocation()-FVector(0,0,CharacterOwner->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
        for(TActorIterator<AERProceduralMap> It(GetWorld());It;++It)
        {
            const float Depth=It->WaterDepthAt(Feet);
            if(Depth>0) return Speed*FMath::Lerp(.9f,.5f,FMath::Clamp(Depth/100.f,0.f,1.f));
        }
    }
    return Speed;
}
void UERMovement::UpdateFromCompressedFlags(uint8 Flags)
{
    Super::UpdateFromCompressedFlags(Flags);
    bWalkHeld = (Flags & FSavedMove_Character::FLAG_Custom_0) != 0;
    bClimbHeld = (Flags & FSavedMove_Character::FLAG_Custom_1) != 0;
    bSprintHeld = (Flags & FSavedMove_Character::FLAG_Custom_2) != 0;
    bProneWanted = (Flags & FSavedMove_Character::FLAG_Custom_3) != 0;
}
FNetworkPredictionData_Client* UERMovement::GetPredictionData_Client() const
{
    if (!ClientPredictionData) const_cast<UERMovement*>(this)->ClientPredictionData = new FERPredictionData(*this);
    return ClientPredictionData;
}
bool UERMovement::FindLedge(FVector& Destination, float& Height, double ApproachReach) const
{
    if (!CharacterOwner || !UpdatedComponent || Locomotion.HalfHeight < 92.f || bProneWanted || IsChangingPosture()) return false;
    const auto* Capsule = CharacterOwner->GetCapsuleComponent();
    const float Half = Capsule->GetScaledCapsuleHalfHeight(), Radius = Capsule->GetScaledCapsuleRadius();
    const FVector Position = UpdatedComponent->GetComponentLocation();
    const FVector Feet = Position - FVector(0,0,Half);
    const float Step=ERServer::Get(GetWorld(),"Move.Step")*100,Vault=ERServer::Get(GetWorld(),"Move.Vault")*100,Climb=ERServer::Get(GetWorld(),"Move.Climb")*100;
    const FVector Forward = CharacterOwner->GetActorForwardVector().GetSafeNormal2D();
    FCollisionQueryParams Params(SCENE_QUERY_STAT(ERLedge), false, CharacterOwner);
    FHitResult Wall, Top;
    // A short wall feeler prevents mounting distant blocks or ordinary stairs.
    if (!GetWorld()->LineTraceSingleByChannel(Wall, Feet + FVector(0,0,35), Feet + FVector(0,0,35) + Forward*FMath::Max(Radius+25.0,ApproachReach), ECC_Visibility, Params)) return false;
    if (Cast<APawn>(Wall.GetActor()) || FMath::Abs(Wall.ImpactNormal.Z) > .2f) return false;
    auto SampleTop = [&](float Along,FHitResult& Hit)
    {
        const FVector P=Feet+Forward*Along;
        return GetWorld()->LineTraceSingleByChannel(Hit,P+FVector(0,0,Climb),P+FVector(0,0,Step+.1f),ECC_Visibility,Params) && IsWalkable(Hit);
    };
    // Start just inside the face. A fixed probe55cm beyond it skips thin
    // parapets completely, even when they have a valid walkable top.
    const float Near=FVector::DotProduct(Wall.ImpactPoint-Feet,Forward)+2;
    const float Preferred=ApproachReach > 0.0 ? FMath::Max(Radius+55,Near+30) : Radius+55;
    if(!SampleTop(Near,Top))return false;
    Height = Top.ImpactPoint.Z - Feet.Z;
    if (Height <= Step || Height > Climb || (Height > Vault && !bClimbHeld) || (IsFalling() && !bClimbHeld)) return false;
    // Keep the old landing distance on broad obstacles. On a narrow top,
    // stop at its first edge and land inside the supported strip. Sampling
    // the interval also prevents choosing a different platform across a gap.
    float Landing=Near,Last=Near;
    const int32 Samples=FMath::Clamp(FMath::CeilToInt((Preferred-Near)/8),1,16);
    for(int32 I=1;I<=Samples;++I)
    {
        const float Along=FMath::Lerp(Near,Preferred,float(I)/Samples);FHitResult Candidate;
        if(SampleTop(Along,Candidate) && FMath::Abs(Candidate.ImpactPoint.Z-Top.ImpactPoint.Z)<2.5f){Last=Landing=Along;continue;}
        float Edge=Along;
        for(int32 Refine=0;Refine<3;++Refine)
        {
            const float Mid=(Last+Edge)*.5f;
            if(SampleTop(Mid,Candidate) && FMath::Abs(Candidate.ImpactPoint.Z-Top.ImpactPoint.Z)<2.5f)Last=Mid;else Edge=Mid;
        }
        Landing=(Near+Last)*.5f;break;
    }
    const FVector Ahead=Feet+Forward*Landing;
    Destination = FVector(Ahead.X, Ahead.Y, Top.ImpactPoint.Z + Half + 2.4f);
    // Test the full standing body, including ceiling clearance, before moving.
    return !GetWorld()->OverlapBlockingTestByChannel(Destination, FQuat::Identity, UpdatedComponent->GetCollisionObjectType(), FCollisionShape::MakeCapsule(Radius,Half), Params);
}
void UERMovement::UpdateCharacterStateBeforeMovement(float DeltaSeconds)
{
    const auto* Placer=Cast<AERCharacter>(CharacterOwner);
    if(Placer && Placer->Weapon && Placer->Weapon->bPlacingClaymore)
    {
        bProneWanted=false;bWantsToCrouch=Placer->Weapon->IsClaymorePlacementLow();
        bSprintHeld=false;Velocity=FVector::ZeroVector;Acceleration=FVector::ZeroVector;
        UpdateSprint();
        UpdatePosture(DeltaSeconds);return;
    }
    if(IsPreMatchFrozen())
    {
        // Pre-match countdown: posture may change in place, but no travel,
        // sprint, ladder entry or mantle starts until the match begins.
        Velocity.X=Velocity.Y=0;Acceleration=FVector::ZeroVector;
        UpdateSprint(true);
        UpdatePosture(DeltaSeconds);return;
    }
    if(Acceleration.IsNearlyZero())bLadderNeedsRelease=false;
    UpdatePosture(DeltaSeconds);
    UpdateSprint();
    if(!IsTraversing() && (IsMovingOnGround() || IsFalling()) && GetWorld()->GetTimeSeconds()>=RetryAfter && CanClimbLadder())
        if(FindLadder(true))
        {
            Velocity=FVector::ZeroVector;
            SetMovementMode(MOVE_Custom,2);
        }
    if (IsTraversing() || (!IsMovingOnGround() && !IsFalling()) || Acceleration.IsNearlyZero() || GetWorld()->GetTimeSeconds() < RetryAfter) return;
    if (FVector::DotProduct(Acceleration.GetSafeNormal2D(), CharacterOwner->GetActorForwardVector()) < .5f) return;
    if(bClimbHeld && CanClimbLadder() && !(Placer && Placer->Weapon && Placer->Weapon->bCookingGrenade))
    {
        FHitResult Rock;
        if(FindRockClimbFace(Acceleration.GetSafeNormal2D(),90.,Rock) && !IsWalkable(Rock))
        {
            RockClimbInward=-Rock.ImpactNormal.GetSafeNormal2D();
            Velocity=FVector::ZeroVector;
            SetMovementMode(MOVE_Custom,RockClimbMode);
            UpdateSprint();
            return;
        }
    }
    FVector Destination; float Height;
    if (!FindLedge(Destination, Height)) return;
    TraversalStart = UpdatedComponent->GetComponentLocation(); TraversalEnd = Destination;
    TraversalElapsed = 0; bHighClimb = Height > ERServer::Get(GetWorld(),"Move.Vault")*100;
    TraversalDuration = (bHighClimb ? .75f + Height*.002f : .30f + Height*.003f)*ERServer::Get(GetWorld(),"Move.TraversalTime");
    Velocity = FVector::ZeroVector;
    SetMovementMode(MOVE_Custom, 1);
}
void UERMovement::PhysCustom(float DeltaTime, int32 Iterations)
{
    if(IsOnLadder()){PhysLadder(DeltaTime,Iterations);return;}
    if(IsRockClimbing()){PhysRockClimb(DeltaTime,Iterations);return;}
    if (!IsMantling()) { Super::PhysCustom(DeltaTime, Iterations); return; }
    // Simulated proxies use the server's replicated position and smoothing.
    if (CharacterOwner->GetLocalRole() == ROLE_SimulatedProxy) return;
    if (TraversalDuration <= SMALL_NUMBER)
    {
        // A correction can deliver a custom mode before a local trajectory exists.
        // Never sweep to an uninitialized target; let the server correct position.
        bHighClimb = false; SetMovementMode(MOVE_Falling); return;
    }
    TraversalElapsed += DeltaTime;
    const float Alpha = FMath::Clamp(TraversalElapsed / TraversalDuration, 0.f, 1.f);
    FVector Next = TraversalStart;
    Next.Z = FMath::Lerp(TraversalStart.Z, TraversalEnd.Z, FMath::SmoothStep(0.f,.65f,Alpha));
    const float Across = FMath::SmoothStep(.65f,1.f,Alpha);
    Next.X = FMath::Lerp(TraversalStart.X, TraversalEnd.X, Across);
    Next.Y = FMath::Lerp(TraversalStart.Y, TraversalEnd.Y, Across);
    FHitResult Hit;
    SafeMoveUpdatedComponent(Next - UpdatedComponent->GetComponentLocation(), UpdatedComponent->GetComponentQuat(), true, Hit);
    Velocity = FVector::ZeroVector;
    if (Hit.IsValidBlockingHit() || Alpha >= 1)
    {
        RetryAfter = GetWorld()->GetTimeSeconds() + .25;
        bHighClimb = false; TraversalDuration = 0;
        SetMovementMode(MOVE_Falling);
    }
}

double UERMovement::ServerTime() const
{
    const auto* State = GetWorld()->GetGameState();
    return State ? State->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
}
// A replicated stop can be slightly ahead of the smoothed client clock. Treating
// it as a live sprint would spend the remaining stamina a second time on release.
bool UERMovement::IsSprinting() const { return !Stamina.bInterrupted && Stamina.SprintUntil > ServerTime(); }
float UERMovement::GetSprintRemaining() const
{
    return Stamina.bInterrupted ? 0.f : FMath::Max(0.f, float(Stamina.SprintUntil - ServerTime()));
}
float UERMovement::GetRecoveryRemaining() const
{
    if (IsSprinting()) return 0.f;
    const double Now = FMath::Max(ServerTime(), Stamina.SprintUntil);
    return FMath::Max(0.f, float(Stamina.RecoverUntil - Now));
}
float UERMovement::GetStaminaFraction() const
{
    if (IsSprinting()) return FMath::Clamp(GetSprintRemaining() / float(SprintDuration()), 0.f, 1.f);
    return FMath::Clamp(1.f - GetRecoveryRemaining() / float(RecoveryDuration()), 0.f, 1.f);
}
bool UERMovement::IsChangingPosture() const
{
    const float Target = bProneWanted ? 34.f : (bWantsToCrouch ? 62.5f : 92.5f);
    return !FMath::IsNearlyEqual(Locomotion.HalfHeight, Target, .1f) ||
        !FMath::IsNearlyEqual(Locomotion.ProneBlend, bProneWanted ? 1.f : 0.f, .01f);
}
void UERMovement::UpdateSprint(bool bMovementLocked)
{
    const double Now = ServerTime();
    // Ignore the held input while locked so it can start a fresh sprint at unlock.
    const bool bSprintRequested = bSprintHeld && !bMovementLocked;
    const auto* C = Cast<AERCharacter>(CharacterOwner);
    const bool bOnGround = IsMovingOnGround();
    // A jump keeps the current sprint and its stamina deadline; only ground movement can start one.
    const bool Allowed = C && !C->Health->bDead && (bOnGround || IsFalling()) && !IsTraversing() &&
        !bWalkHeld && !bWantsToCrouch && !bProneWanted && Locomotion.HalfHeight >= 92.f &&
        FVector::DotProduct(Acceleration.GetSafeNormal2D(), C->GetActorForwardVector()) > .5f;
#if !UE_BUILD_SHIPPING
    if (C && bSprintRequested && !bPreviousSprintHeld && FParse::Param(FCommandLine::Get(), TEXT("ERMovementProbe")))
        UE_LOG(LogTemp,Display,TEXT("ER_SPRINT_REQUEST role=%d allowed=%d ground=%d walk=%d crouch=%d prone=%d half=%.1f acceleration=%s forward=%s recovery=%.1f"),
            int32(C->GetLocalRole()), Allowed, IsMovingOnGround(), bWalkHeld, bWantsToCrouch, bProneWanted, Locomotion.HalfHeight,
            *Acceleration.ToString(), *C->GetActorForwardVector().ToString(), GetRecoveryRemaining());
#endif
    // Only a fresh gesture can start a sprint, including with partially restored stamina.
    if (bSprintRequested && !bPreviousSprintHeld && GetStaminaFraction() > .001f) SprintRequestUntil = Now + .25;
    if (!bSprintRequested) SprintRequestUntil = 0;
    // The gesture can arrive one saved move before its forward acceleration.
    if (bSprintRequested && SprintRequestUntil > Now && bOnGround && Allowed && GetStaminaFraction() > .001f)
    {
        Stamina.SprintUntil = Now + SprintDuration() * GetStaminaFraction();
        Stamina.RecoverUntil = Stamina.SprintUntil + RecoveryDuration();
        Stamina.bInterrupted = false;
        SprintRequestUntil = 0;
    }
    if (IsSprinting() && (!bSprintRequested || !Allowed))
    {
        // Include stamina already spent before this gesture; interruptions never refill it.
        const double Spent = SprintDuration() - GetSprintRemaining();
        Stamina.bInterrupted = true;
        Stamina.SprintUntil = Now;
        Stamina.RecoverUntil = Now + RecoveryDuration() / SprintDuration() * Spent;
    }
    bPreviousSprintHeld = bSprintRequested;
}
void UERMovement::UpdatePosture(float DeltaSeconds)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ERMovementPosture);
    if (!CharacterOwner || !UpdatedComponent || CharacterOwner->GetLocalRole() == ROLE_SimulatedProxy) return;
    const auto* C = Cast<AERCharacter>(CharacterOwner);
    if ((C && C->Health->bDead) || IsTraversing()) return;
    // Enter low postures only on the floor; keep an existing posture when walking off an edge.
    if (!IsMovingOnGround() && Locomotion.HalfHeight >= 92.f) return;
    auto* Capsule = CharacterOwner->GetCapsuleComponent();
    const float Old = Capsule->GetUnscaledCapsuleHalfHeight();
    const bool EnterCrouchFirst = bProneWanted && Locomotion.ProneBlend <= 0.f && Old > 62.5f;
    const bool LowerToProne = bProneWanted && !EnterCrouchFirst;
    const float Target = LowerToProne ? 34.f : ((EnterCrouchFirst || bWantsToCrouch) ? 62.5f : 92.5f);
    const bool ProneTransition = LowerToProne || Locomotion.ProneBlend > 0;
    const float Rate = ProneTransition ? 58.5f / ERServer::Get(GetWorld(),"Move.ProneTime") : 30.f / ERServer::Get(GetWorld(),"Move.CrouchTime");
    const float Next = FMath::FInterpConstantTo(Old, Target, DeltaSeconds, Rate);
    const float Scale = Capsule->GetShapeScale();
    const FVector Shift(0, 0, (Next - Old) * Scale);
    // Reserve the complete lying footprint before lowering the body. The upright
    // capsule alone cannot detect a wall alongside the future head or feet.
    if (LowerToProne && Locomotion.ProneBlend < 1.f &&
        !HasProneClearance(UpdatedComponent->GetComponentLocation(), UpdatedComponent->GetComponentQuat(), 1.f)) return;
    if (Next > Old)
    {
        FCollisionQueryParams Params(SCENE_QUERY_STAT(ERPosture), false, CharacterOwner);
        // Check the eventual posture too: do not half-stand into an obstructing ceiling.
        if (GetWorld()->OverlapBlockingTestByChannel(UpdatedComponent->GetComponentLocation() + FVector(0,0,(Target-Old)*Scale),
            FQuat::Identity, UpdatedComponent->GetCollisionObjectType(),
            FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), Target*Scale), Params)) return;
    }
    // SetCapsuleHalfHeight rebuilds collision/overlaps even when its value is
    // unchanged. ProneBlend can still advance after reaching the target height.
    if(Next!=Old)
    {
        Capsule->SetCapsuleHalfHeight(Next, true);
        UpdatedComponent->MoveComponent(Shift, UpdatedComponent->GetComponentQuat(), false);
        bForceNextFloorCheck = true;
    }
    Locomotion.HalfHeight = Next;
    Locomotion.ProneBlend = FMath::FInterpConstantTo(Locomotion.ProneBlend, LowerToProne ? 1.f : 0.f, DeltaSeconds, 1.f / ERServer::Get(GetWorld(),"Move.ProneTime"));
    CharacterOwner->bIsCrouched = !LowerToProne && Next < 92.f;
    ApplyPosturePresentation();
}
void UERMovement::FindFloor(const FVector& CapsuleLocation,FFindFloorResult& OutFloorResult,bool bCanUseCachedLocation,const FHitResult* DownwardSweepResult) const
{
    Super::FindFloor(CapsuleLocation,OutFloorResult,bCanUseCachedLocation,DownwardSweepResult);
    if(!IsProne() || !OutFloorResult.IsWalkableFloor() || !CharacterOwner) return;
    const auto* Capsule=CharacterOwner->GetCapsuleComponent();
    // The rim of the upright capsule can perch beyond a windowsill after the
    // torso has crossed it. Confirm support under the torso in that case.
    const float Radius=Capsule->GetScaledCapsuleRadius()*.4f;
    if(FVector::DistSquared2D(CapsuleLocation,OutFloorResult.HitResult.ImpactPoint)<=Radius*Radius) return;
    FHitResult Support;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ERProneFloor),false,CharacterOwner);
    const float Depth=Capsule->GetScaledCapsuleHalfHeight()+FMath::Max(OutFloorResult.GetDistanceToFloor(),0.f)+MAX_FLOOR_DIST;
    if(!GetWorld()->SweepSingleByChannel(Support,CapsuleLocation,CapsuleLocation-FVector::UpVector*(Depth-Radius),
        FQuat::Identity,Capsule->GetCollisionObjectType(),FCollisionShape::MakeSphere(Radius),Query) || !IsWalkable(Support))
        OutFloorResult.Clear();
}
bool UERMovement::HasProneClearance(const FVector& Position, const FQuat& Rotation, float Blend) const
{
    if (!CharacterOwner || Blend <= 0.f) return true;
    const auto* Capsule = CharacterOwner->GetCapsuleComponent();
    const float Scale = Capsule->GetShapeScale();
    const FVector Centre = Position + Rotation.RotateVector(FVector(ProneBodyCentreX * Blend, 0, 35.f - Capsule->GetUnscaledCapsuleHalfHeight()) * Scale);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ERProneClearance), false, CharacterOwner);
    for(float Side : {-5.f,0.f,5.f})
        if(GetWorld()->OverlapBlockingTestByChannel(Centre+Rotation.RotateVector(FVector(0,Side*Blend*Scale,0)),
            Rotation * FRotator(90,0,0).Quaternion(), Capsule->GetCollisionObjectType(),
            FCollisionShape::MakeCapsule(32.f * Scale, (32.f + 83.f * Blend) * Scale), Query))return false;
    return true;
}
FRotator UERMovement::ConstrainProneRotation(const FRotator& Rotation) const
{
    if (!UpdatedComponent || Locomotion.ProneBlend <= 0.f) return Rotation;
    const FQuat Start = UpdatedComponent->GetComponentQuat(), End = Rotation.Quaternion();
    const int32 Steps = FMath::Max(1, FMath::CeilToInt32(FMath::RadiansToDegrees(Start.AngularDistance(End)) / 2.0));
    FQuat Accepted = Start;
    for (int32 I = 1; I <= Steps; ++I)
    {
        const FQuat Candidate = FQuat::Slerp(Start, End, double(I) / Steps);
        if (!HasProneClearance(UpdatedComponent->GetComponentLocation(), Candidate, Locomotion.ProneBlend)) break;
        Accepted = Candidate;
    }
    return Accepted.Rotator();
}
static FCollisionShape ReadyWeaponBox(const UERWeaponData* Data,const UCapsuleComponent* Capsule,
    const FVector& Position,const FQuat& Rotation,float Blend,FVector& WeaponCentre)
{
    const float Scale=Capsule->GetShapeScale();
    const FVector Forward = Rotation.GetForwardVector();
    const auto Bounds = Data->Mesh->GetBounds();
    const double MuzzleReach = FMath::Max(0.0, Bounds.Origin.X + Bounds.BoxExtent.X - Data->WorldStockContact.X) * Data->WorldWeaponScale;
    // Reserve the horizontal space occupied by the ready weapon. The box
    // begins in front of the torso and stays above the floor during sweeps.
    const double Start = 20.0 * Scale;
    const double End = FMath::Max(Start+8.0, FMath::Lerp(52.0,UERMovement::ProneBodyCentreX+85.0,double(Blend))*Scale + MuzzleReach);
    WeaponCentre = Position + Forward*((Start+End)*.5)
        + FVector::UpVector*(FMath::Lerp(39.5,25.0-Capsule->GetUnscaledCapsuleHalfHeight(),double(Blend)))*Scale;
    return FCollisionShape::MakeBox(FVector((End-Start)*.5,18*Scale,9*Scale));
}

bool UERMovement::IsWeaponAtCover() const
{
    const auto* Player=Cast<AERCharacter>(CharacterOwner);
    const auto* Data=Player && Player->Weapon ? Player->Weapon->Data.Get() : nullptr;
    if(!Data || !Data->Mesh || !UpdatedComponent || IsOnLadder() || (IsMantling() && CustomMovementMode==3))return false;
    const auto* Capsule=Player->GetCapsuleComponent();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ERWeaponCover),false,Player);
    FCollisionResponseParams Fixed;
    Fixed.CollisionResponse.SetAllChannels(ECR_Ignore);
    Fixed.CollisionResponse.SetResponse(ECC_WorldStatic,ECR_Block);
    // Test the drawn pose even when hidden, so stowing cannot clear its own obstruction.
    if(Data->bWorldReferencePose)
    {
        FVector Centre;
        const FQuat Rotation=UpdatedComponent->GetComponentQuat();
        const auto Shape=ReadyWeaponBox(Data,Capsule,UpdatedComponent->GetComponentLocation(),Rotation,Locomotion.ProneBlend,Centre);
        return GetWorld()->OverlapBlockingTestByChannel(Centre,Rotation,Capsule->GetCollisionObjectType(),Shape,Query,Fixed);
    }
    const auto* Box=Player->HeldWeaponClearance.Get();
    return Player->WorldRifle->GetSkeletalMeshAsset()==Data->Mesh &&
        GetWorld()->OverlapBlockingTestByChannel(Box->GetComponentLocation(),Box->GetComponentQuat(),
            Capsule->GetCollisionObjectType(),FCollisionShape::MakeBox(Box->GetScaledBoxExtent()),Query,Fixed);
}

bool UERMovement::MoveUpdatedComponentImpl(const FVector& Delta, const FQuat& NewRotation, bool bSweep, FHitResult* OutHit, ETeleportType Teleport)
{
    if (!bSweep || !CharacterOwner || Teleport != ETeleportType::None)
        return Super::MoveUpdatedComponentImpl(Delta, NewRotation, bSweep, OutHit, Teleport);
    const FQuat Rotation = ConstrainProneRotation(NewRotation.Rotator()).Quaternion();
    const auto* Capsule = CharacterOwner->GetCapsuleComponent();
    const float Scale = Capsule->GetShapeScale(), Blend = Locomotion.ProneBlend;
    const FVector Centre = UpdatedComponent->GetComponentLocation() + Rotation.RotateVector(FVector(ProneBodyCentreX * Blend,0,35.f-Capsule->GetUnscaledCapsuleHalfHeight()) * Scale);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ERProneMove), false, CharacterOwner);
    FHitResult BodyHit;
    bool Blocked=false;
    const auto* Player = Cast<AERCharacter>(CharacterOwner);
    const auto* Data = Player && Player->Weapon ? Player->Weapon->Data.Get() : nullptr;
    const bool HoldingWeapon=Data && Data->Mesh && !Player->Health->bDead && !Player->IsWeaponStowed();
    // During ladder traversal the capsule sweeps the rung path. A carried sidearm
    // can overlap a rung while the pawn aligns to the ladder or crosses the top.
    const bool OnLadderPath=IsOnLadder() || (IsMantling() && CustomMovementMode==3);
    // Fixed cover stows the item. Only the body sweeps stop the pawn there.
    FCollisionResponseParams WeaponResponse;
    WeaponResponse.CollisionResponse.SetResponse(ECC_WorldStatic,ECR_Ignore);
    if (HoldingWeapon && !OnLadderPath && Data->bWorldReferencePose)
    {
        FVector WeaponCentre;
        const auto Shape=ReadyWeaponBox(Data,Capsule,UpdatedComponent->GetComponentLocation(),Rotation,Blend,WeaponCentre);
        FHitResult Cover;
        if (GetWorld()->SweepSingleByChannel(Cover, WeaponCentre, WeaponCentre+Delta, Rotation,
            Capsule->GetCollisionObjectType(), Shape, Query, WeaponResponse)
            && FMath::Abs(Cover.ImpactNormal.Z)<.5 && FVector::DotProduct(Delta,Cover.ImpactNormal)<0)
        {
            BodyHit=Cover;
            BodyHit.Location-=WeaponCentre-UpdatedComponent->GetComponentLocation();
            Blocked=true;
        }
    }
    // Only held weapons answer this channel. Movement toward a stationary
    // player's gun must stop even when the approaching pawn has empty hands.
    auto SweepClearance=[&](const FVector& Start,const FQuat& Orientation,const FCollisionShape& Shape,ECollisionChannel Channel)
    {
        FHitResult Hit;
        const bool Contact=Channel==ECC_GameTraceChannel2
            ? GetWorld()->SweepSingleByObjectType(Hit,Start,Start+Delta,Orientation,FCollisionObjectQueryParams(Channel),Shape,Query)
            : GetWorld()->SweepSingleByChannel(Hit,Start,Start+Delta,Orientation,Channel,Shape,Query,WeaponResponse);
        const bool TrailingFloor = Blend > .5f && IsFalling() && Delta.Z < 0 && IsWalkable(Hit) &&
            !IsWithinEdgeTolerance(UpdatedComponent->GetComponentLocation(),Hit.ImpactPoint,Capsule->GetScaledCapsuleRadius());
        if(Contact && !TrailingFloor &&
            FVector::DotProduct(Delta,Hit.ImpactNormal)<-UE_KINDA_SMALL_NUMBER && (!Blocked || Hit.Time<BodyHit.Time))
        {
            BodyHit=Hit;
            BodyHit.Location-=Start-UpdatedComponent->GetComponentLocation();
            Blocked=true;
        }
    };
    if(!Delta.IsNearlyZero())
    {
        SweepClearance(UpdatedComponent->GetComponentLocation(),Rotation,Capsule->GetCollisionShape(),ECC_GameTraceChannel2);
        if(HoldingWeapon && Player->HeldWeaponClearance->IsQueryCollisionEnabled())
        {
            const auto* Box=Player->HeldWeaponClearance.Get();
            const auto Shape=FCollisionShape::MakeBox(Box->GetScaledBoxExtent());
            if(!OnLadderPath)SweepClearance(Box->GetComponentLocation(),Box->GetComponentQuat(),Shape,Capsule->GetCollisionObjectType());
            SweepClearance(Box->GetComponentLocation(),Box->GetComponentQuat(),Shape,ECC_GameTraceChannel2);
        }
    }
    // A clearance probe can start inside cover after a turn. Report a stop at
    // time zero, otherwise SafeMove pushes the whole capsule out on every retry.
    // The physical capsule and prone body still resolve their own penetrations.
    if (Blocked && BodyHit.bStartPenetrating)
    {
        BodyHit.bStartPenetrating=false;
        BodyHit.PenetrationDepth=0.f;
        BodyHit.Time=0.f;
        BodyHit.Location=UpdatedComponent->GetComponentLocation();
    }
    if (Blend>0.f)
    for(float Side : {-5.f,0.f,5.f})
    {
        const FVector SideCentre=Centre+Rotation.RotateVector(FVector(0,Side*Blend*Scale,0));
        FHitResult Candidate;
        if(GetWorld()->SweepSingleByChannel(Candidate,SideCentre,SideCentre+Delta,
            Rotation*FRotator(90,0,0).Quaternion(),Capsule->GetCollisionObjectType(),
            FCollisionShape::MakeCapsule(32.f*Scale,(32.f+83.f*Blend)*Scale),Query) &&
            !(IsFalling() && Delta.Z < 0 && IsWalkable(Candidate) &&
              !IsWithinEdgeTolerance(UpdatedComponent->GetComponentLocation(),Candidate.ImpactPoint,Capsule->GetScaledCapsuleRadius())) &&
            (!Blocked || Candidate.Time<BodyHit.Time))
        {
            BodyHit=Candidate;
            BodyHit.Location-=SideCentre-UpdatedComponent->GetComponentLocation();
            Blocked=true;
        }
    }
    if(Blocked)
    {
        BodyHit.TraceStart=UpdatedComponent->GetComponentLocation();
        BodyHit.TraceEnd=BodyHit.TraceStart+Delta;
    }
    const float Fraction = Blocked ? FMath::Max(0.f, BodyHit.Time - .001f) : 1.f;
    FHitResult CapsuleHit;
    const bool Moved = Super::MoveUpdatedComponentImpl(Delta * Fraction, Rotation, true, &CapsuleHit, Teleport);
    CapsuleHit.Time *= Fraction;
    if (OutHit) *OutHit = CapsuleHit.bBlockingHit ? CapsuleHit : Blocked ? BodyHit : CapsuleHit;
    return Moved;
}
float UERMovement::GetEyeOffset() const
{
    // Feet stay fixed. The eye and camera share this physical offset, including transitions.
    const float H = Locomotion.HalfHeight;
    return H >= 62.5f ? FMath::GetMappedRangeValueClamped(FVector2D(62.5f,92.5f), FVector2D(50.f,77.5f), H) :
        FMath::GetMappedRangeValueClamped(FVector2D(34.f,62.5f), FVector2D(8.f,50.f), H);
}
FVector UERMovement::GetLocalEyePosition() const
{
    return FVector((ProneBodyCentreX + 83.f) * Locomotion.ProneBlend, 12.f * Locomotion.ProneBlend, GetEyeOffset());
}
void UERMovement::ApplyPosturePresentation()
{
    auto* C = Cast<AERCharacter>(CharacterOwner);
    if (!C) return;
    C->BaseEyeHeight = GetEyeOffset();
    C->Camera->SetRelativeLocation(GetLocalEyePosition());
    const float Blend = Locomotion.ProneBlend;
    C->ProneHitVolume->SetCollisionEnabled(Blend > .5f && !C->Health->bDead ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
    // FeetOffset seats the idle clip on the capsule bottom. Walking hovers that bottom
    // 2.15cm and the live idle stands about .85cm taller, so seat soles on the real floor.
    constexpr float FloorContact = 3.f;
    const auto& Appearance = C->GetTeamAppearance();
    const float FeetOffset = (Appearance.Mesh ? Appearance.FeetOffset : -92.5f) - FloorContact;
    auto* SkinMesh=Appearance.Mesh.Get();
    if(GroundingMesh.IsStale() || GroundingMesh.Get()!=SkinMesh)
    {
        GroundingMesh=SkinMesh;CachedProneFloorOffset=0;CachedCrouchFloorOffset=0;
        if(SkinMesh)
        {
            const FString Path=SkinMesh->GetPathName();
            GConfig->GetFloat(TEXT("RespawnAndRage.ProneGrounding"),*Path,CachedProneFloorOffset,GGameIni);
            GConfig->GetFloat(TEXT("RespawnAndRage.CrouchGrounding"),*Path,CachedCrouchFloorOffset,GGameIni);
        }
    }
    const float CrouchFraction=FMath::Clamp((92.5f-Locomotion.HalfHeight)/30.f,0.f,1.f);
    const float StandingOrCrouchingZ=FeetOffset+92.5f-Locomotion.HalfHeight+CrouchFraction*CachedCrouchFloorOffset;
    const FVector MeshLocation = FMath::Lerp(FVector(0,0,StandingOrCrouchingZ), FVector(ProneBodyCentreX-85.f,0,-18+FMath::Clamp(CachedProneFloorOffset,0.f,30.f)), Blend);
    const FQuat Rotation = FQuat(FVector::YAxisVector, Blend * PI * .5f) * FRotator(0,-90,0).Quaternion();
    C->CacheInitialMeshOffset(MeshLocation, Rotation.Rotator());
    const bool Smooth = !C->IsLocallyControlled() && NetworkSmoothingMode != ENetworkSmoothingMode::Disabled &&
        (C->GetLocalRole() == ROLE_SimulatedProxy || GetNetMode() == NM_ListenServer);
    // Exponential smoothing writes both transforms from the cached base pose.
    // Avoid snapping the mesh and its attachments to the capsule first. Linear
    // smoothing only writes translation, so still apply its posture rotation.
    if (!Smooth || NetworkSmoothingMode != ENetworkSmoothingMode::Exponential || C->GetMesh()->IsSimulatingPhysics())
        C->GetMesh()->SetRelativeLocationAndRotation(MeshLocation, Rotation);
    if (Smooth)
    {
        SmoothClientPosition_UpdateVisuals();
        // Character tick rebuilds the mesh transform after movement smoothing.
        // Apply the same bound to the final transform used by the renderer.
        LimitBrakingTravel();
    }
}
bool UERMovement::CanDelaySendingMove(const FSavedMovePtr& NewMove)
{
    // Stationary moves otherwise wait up to 83ms, and the shot would use an older view.
    const bool bDelay=!bSendMoveNow && Super::CanDelaySendingMove(NewMove);
    bSendMoveNow=false;
    return bDelay;
}
void UERMovement::PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker)
{
    Super::PreReplication(ChangedPropertyTracker);
    ReplicatedStamina = Stamina;
}
void UERMovement::OnRep_Stamina()
{
    if (CharacterOwner && CharacterOwner->GetLocalRole() == ROLE_AutonomousProxy &&
        ReplicatedStamina.Sequence != Stamina.Sequence) return;
    Stamina = ReplicatedStamina;
}
void UERMovement::OnRep_Locomotion()
{
    if (CharacterOwner && CharacterOwner->GetLocalRole() == ROLE_SimulatedProxy &&
        CharacterOwner->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight()!=Locomotion.HalfHeight)
        CharacterOwner->GetCapsuleComponent()->SetCapsuleHalfHeight(Locomotion.HalfHeight, true);
    ApplyPosturePresentation();
}
bool UERMovement::DoJump(bool bReplayingMoves, float DeltaTime)
{
    const auto* C=Cast<AERCharacter>(CharacterOwner);
    if(C && C->Weapon && C->Weapon->bPlacingClaymore)return false;
    if(IsOnLadder())
    {
        const auto* Ladder=FindLadder();
        const FVector Out=Ladder ? Ladder->GetActorForwardVector():-CharacterOwner->GetActorForwardVector();
        bLadderNeedsRelease=true;SetMovementMode(MOVE_Falling);Velocity=Out*180+FVector(0,0,180);RetryAfter=GetWorld()->GetTimeSeconds()+.6;return true;
    }
    return Locomotion.HalfHeight >= 92.f && !bProneWanted && !IsChangingPosture() && Super::DoJump(bReplayingMoves, DeltaTime);
}
void UERMovement::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(UERMovement, Locomotion);
    DOREPLIFETIME(UERMovement, ReplicatedStamina);
}

bool UERMovement::ClientUpdatePositionAfterServerUpdate()
{
    // Unreal restores its own jump/crouch inputs after replay. Preserve our current
    // physical key intents too: an older saved move must not release a newly held key.
    const bool Walk = bWalkHeld, Climb = bClimbHeld, Sprint = bSprintHeld, Prone = bProneWanted;
    const bool PreviousSprint = bPreviousSprintHeld;
    const double Request = SprintRequestUntil;
    const FERStaminaState CurrentStamina = Stamina;
    const bool Updated = Super::ClientUpdatePositionAfterServerUpdate();
    bWalkHeld = Walk; bClimbHeld = Climb; bSprintHeld = Sprint; bProneWanted = Prone;
    bPreviousSprintHeld = PreviousSprint; SprintRequestUntil = Request;
    Stamina = CurrentStamina;
    return Updated;
}

void UERMovement::OnMovementModeChanged(EMovementMode PreviousMovementMode, uint8 PreviousCustomMode)
{
    Super::OnMovementModeChanged(PreviousMovementMode,PreviousCustomMode);
    if(auto* C=Cast<AERCharacter>(CharacterOwner); C && C->HasAuthority() && C->IsWeaponStowed())
        C->Weapon->Cancel();
}
bool UERMovement::CanClimbLadder() const
{
    const auto* C=Cast<AERCharacter>(CharacterOwner);
    return C && !C->Health->bDead && Locomotion.HalfHeight>=92 && !bProneWanted && !bWantsToCrouch &&
        !IsChangingPosture();
}
bool UERMovement::ShouldLowerWeaponForLedge() const
{
    if (IsMantling()) return CustomMovementMode == 1;
    if ((!IsMovingOnGround() && !IsFalling()) || GetWorld()->GetTimeSeconds() < RetryAfter ||
        !CharacterOwner || FVector::DotProduct(Acceleration.GetSafeNormal2D(), CharacterOwner->GetActorForwardVector()) < .5)
        return false;

    const auto* Player = Cast<AERCharacter>(CharacterOwner);
    const auto* Data = Player && Player->Weapon ? Player->Weapon->Data.Get() : nullptr;
    if (!Data || !Data->Mesh || !Data->bWorldReferencePose) return false;

    const auto Bounds = Data->Mesh->GetBounds();
    const double MuzzleReach = FMath::Max(0.0, Bounds.Origin.X + Bounds.BoxExtent.X - Data->WorldStockContact.X) * Data->WorldWeaponScale;
    const double Reach = 52.0 * Player->GetCapsuleComponent()->GetShapeScale() + MuzzleReach;
    FVector Destination;
    float Height;
    return FindLedge(Destination, Height, Reach + 5.0);
}

bool UERMovement::IsWeaponAtRock() const
{
    const auto* Player=Cast<AERCharacter>(CharacterOwner);
    const auto* Data=Player && Player->Weapon ? Player->Weapon->Data.Get() : nullptr;
    if(!Data || !Data->Mesh || !CanClimbLadder() || !IsMovingOnGround())return false;
    const auto Bounds=Data->Mesh->GetBounds();
    const double Reach=52.+FMath::Max(0.,Bounds.Origin.X+Bounds.BoxExtent.X-Data->WorldStockContact.X)*Data->WorldWeaponScale;
    FHitResult Rock;
    return FindRockClimbFace(Player->GetActorForwardVector(),FMath::Max(1.,Reach-Player->GetCapsuleComponent()->GetScaledCapsuleRadius()),Rock) && !IsWalkable(Rock);
}

bool UERMovement::IsWeaponAtLadder() const
{
    // Rung proximity only stows gear on approach. Once attached, the ladder carry rules apply.
    if(IsOnLadder())return false;
    const auto* Player=Cast<AERCharacter>(CharacterOwner);
    const auto* Data=Player && Player->Weapon ? Player->Weapon->Data.Get():nullptr;
    if(!Data || !Data->Mesh || !CanClimbLadder() || !UpdatedComponent ||
        GetWorld()->GetTimeSeconds()<RetryAfter ||
        (!IsMovingOnGround() && Acceleration.IsNearlyZero()))return false;
    const auto Bounds=Data->Mesh->GetBounds();
    const double Reach=52.0+FMath::Max(0.0,Bounds.Origin.X+Bounds.BoxExtent.X-Data->WorldStockContact.X)*Data->WorldWeaponScale;
    const float Half=Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const FVector Position=UpdatedComponent->GetComponentLocation();
    for(TActorIterator<AERLadder> It(GetWorld());It;++It)
    {
        if(It->IsActorBeingDestroyed())continue;
        const FTransform& Frame=It->GetActorTransform();
        const FVector Local=Frame.InverseTransformPosition(Position);
        const float Feet=Local.Z-Half;
        if(Local.X<30 || Local.X>Reach+20 || FMath::Abs(Local.Y)>60 ||
            Feet< -35 || Feet>It->Height+8 || !It->HasRung(Feet))continue;
        if(FVector::DotProduct(Player->GetActorForwardVector(),-It->GetActorForwardVector())<.5f)continue;
        // The ladder cells belong to the map, not to the ladder actor.
        // Reject a separate wall between the weapon and the rung plane.
        FHitResult Cover;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(ERLadderWeaponContact),false,Player);
        const float RungZ=FMath::Clamp(FMath::RoundToFloat((Feet+60)/25)*25,25.f,It->Height-5);
        const FVector Target=Frame.TransformPosition(FVector(0,0,RungZ));
        if(GetWorld()->LineTraceSingleByChannel(Cover,Position,Target,ECC_Visibility,Query) &&
            Frame.InverseTransformPosition(Cover.ImpactPoint).X>20)continue;
        return true;
    }
    return false;
}
float UERMovement::LadderSpeed() const
{
    const auto* C=Cast<AERCharacter>(CharacterOwner);
    return ERServer::Get(GetWorld(),C && C->CanHoldWeaponOnLadder()?FName("Move.LadderLight"):FName("Move.LadderHeavy"))/.036f;
}
AERLadder* UERMovement::FindLadder(bool Entry) const
{
    if(!CharacterOwner || !UpdatedComponent || (Entry && (bLadderNeedsRelease || Acceleration.IsNearlyZero())))return nullptr;
    const float Half=CharacterOwner->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    AERLadder* Best=nullptr;float Distance=MAX_flt;
    for(TActorIterator<AERLadder> It(GetWorld());It;++It)
    {
        if(It->IsActorBeingDestroyed())continue;
        const FVector P=It->GetActorTransform().InverseTransformPosition(UpdatedComponent->GetComponentLocation());
        const float Feet=P.Z-Half;
        const bool FromRoof=(Entry || IsOnLadder()) && FMath::Abs(Feet-It->DeckHeight)<15 && P.X>=-130 && P.X<30;
        if(FMath::Abs(P.Y)>60 || (P.X<30 && !FromRoof) || P.X>115 || Feet< -35 || Feet>It->Height+8)continue;
        const FVector Toward=FromRoof ? It->GetActorForwardVector():-It->GetActorForwardVector();
        if(Entry && FVector::DotProduct(Acceleration.GetSafeNormal2D(),Toward)<.5f)continue;
        if(!It->HasRung(Feet))continue;
        const float D=FMath::Square(P.X-55)+FMath::Square(P.Y);
        if(D<Distance){Distance=D;Best=*It;}
    }
    return Best;
}
void UERMovement::PhysLadder(float DeltaTime,int32 Iterations)
{
    if(CharacterOwner->GetLocalRole()==ROLE_SimulatedProxy)return;
    auto* Ladder=FindLadder();
    if(!Ladder || !CanClimbLadder())
    {bLadderNeedsRelease=true;SetMovementMode(MOVE_Falling);RetryAfter=GetWorld()->GetTimeSeconds()+.35;StartNewPhysics(DeltaTime,Iterations);return;}
    const float Half=CharacterOwner->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const FVector Local=Ladder->GetActorTransform().InverseTransformPosition(UpdatedComponent->GetComponentLocation());
    const FVector Before = UpdatedComponent->GetComponentLocation();
    const FVector Attach = Ladder->ClimbPosition(Local.Z-Half, Half);
    const FVector ToAttach = Attach-Before;
    if (!ToAttach.IsNearlyZero(.1))
    {
        // Align to the rungs at a bounded speed before applying vertical input.
        constexpr float AttachSpeed = 300.f;
        FHitResult Hit;
        SafeMoveUpdatedComponent(ToAttach.GetClampedToMaxSize(AttachSpeed*DeltaTime),
            UpdatedComponent->GetComponentQuat(), true, Hit);
        Velocity = FVector::ZeroVector;
        if (Hit.IsValidBlockingHit() || Hit.bStartPenetrating)
        {
            bLadderNeedsRelease = true;
            RetryAfter = GetWorld()->GetTimeSeconds()+.35;
            SetMovementMode(MOVE_Falling);
        }
        return;
    }
    const float Input=FMath::Clamp(FVector::DotProduct(Acceleration,-Ladder->GetActorForwardVector())/GetMaxAcceleration(),-1.f,1.f);
    const float Feet=Local.Z-Half,Next=Feet+Input*LadderSpeed()*DeltaTime;
    FVector Target=Ladder->ClimbPosition(FMath::Clamp(Next,0.f,Ladder->Height),Half);
    // The rails project above the parapet. Sweep across only after clearing it.
    if(Next>=Ladder->Height && Input>0)
    {
        Target=Ladder->Landing(Half);
        // Clear the deck before moving inward, even if this tick crossed the
        // climb limit from below the threshold.
        Target.Z=FMath::Max(Target.Z,Before.Z);
        TraversalStart=UpdatedComponent->GetComponentLocation();TraversalEnd=Target;
        TraversalElapsed=0;TraversalDuration=.45f;bHighClimb=false;
        Velocity=FVector::ZeroVector;SetMovementMode(MOVE_Custom,3);
        return;
    }
    FHitResult Hit;
    SafeMoveUpdatedComponent(Target-Before,UpdatedComponent->GetComponentQuat(),true,Hit);
    Velocity=(UpdatedComponent->GetComponentLocation()-Before)/FMath::Max(DeltaTime,SMALL_NUMBER);
    if(Next<=0 && Input<0){bLadderNeedsRelease=true;SetMovementMode(MOVE_Falling);Velocity=FVector::ZeroVector;RetryAfter=GetWorld()->GetTimeSeconds()+.5;}
}

bool UERMovement::FindRockClimbFace(const FVector& Inward,double Reach,FHitResult& Hit) const
{
    if(Inward.IsNearlyZero() || !CharacterOwner || !UpdatedComponent)return false;

    const auto* Capsule=CharacterOwner->GetCapsuleComponent();
    const double Radius=Capsule->GetScaledCapsuleRadius();
    const FVector Lower=UpdatedComponent->GetComponentLocation()-
        FVector::UpVector*(Capsule->GetScaledCapsuleHalfHeight()-Radius);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(ERRockClimb),false,CharacterOwner);
    for(double Offset:{0.,32.})
    {
        const FVector Start=Lower+FVector::UpVector*Offset;
        if(!GetWorld()->SweepSingleByChannel(Hit,Start,Start+Inward*Reach,FQuat::Identity,ECC_Pawn,
            FCollisionShape::MakeSphere(FMath::Max(1.,Radius-3.)),Query) || Hit.bStartPenetrating)continue;
        const auto* Map=Cast<AERProceduralMap>(Hit.GetActor());
        if(Map && Map->IsClimbableRock(Hit.GetComponent(),Hit.ImpactPoint) &&
            Hit.ImpactNormal.Z>UE_KINDA_SMALL_NUMBER &&
            FVector::DotProduct(Inward,-Hit.ImpactNormal.GetSafeNormal2D())>.45)
            return true;
    }
    return false;
}

void UERMovement::PhysRockClimb(float DeltaTime,int32 Iterations)
{
    if(CharacterOwner->GetLocalRole()==ROLE_SimulatedProxy)return;
    const FVector Inward=RockClimbInward.IsNearlyZero()
        ? CharacterOwner->GetActorForwardVector().GetSafeNormal2D():RockClimbInward;
    const double Input=FMath::Clamp(FVector::DotProduct(Acceleration,Inward)/GetMaxAcceleration(),-1.,1.);
    FHitResult Face;
    const bool Holding=bClimbHeld && !IsPreMatchFrozen() && CanClimbLadder();
    const bool Contact=Holding && FindRockClimbFace(Inward,90.,Face);
    if(!Contact || IsWalkable(Face))
    {
        const FVector ExitVelocity=Holding && Input>0
            ? Inward*FMath::Max(90.,Velocity.Size2D()):FVector::ZeroVector;
        RetryAfter=GetWorld()->GetTimeSeconds()+.25;
        SetMovementMode(MOVE_Falling);
        Velocity=ExitVelocity;
        StartNewPhysics(DeltaTime,Iterations);
        return;
    }

    RockClimbInward=-Face.ImpactNormal.GetSafeNormal2D();
    const FVector UpSlope=FVector::VectorPlaneProject(FVector::UpVector,Face.ImpactNormal).GetSafeNormal();
    const double MaxTravel=GetMaxSpeed()*DeltaTime;
    const double Approach=FMath::Clamp(Face.Distance-5.,0.,MaxTravel);
    const FVector AlongFace=Face.Distance>12. ? FVector::ZeroVector:UpSlope*(Input*MaxTravel);
    const FVector Delta=(AlongFace+Inward*Approach).GetClampedToMaxSize(MaxTravel);
    const FVector Before=UpdatedComponent->GetComponentLocation();
    FHitResult Hit;
    SafeMoveUpdatedComponent(Delta,UpdatedComponent->GetComponentQuat(),true,Hit);
    if(Hit.IsValidBlockingHit() && IsWalkable(Hit))
        SlideAlongSurface(Delta,1.-Hit.Time,Hit.Normal,Hit,true);
    Velocity=(UpdatedComponent->GetComponentLocation()-Before)/FMath::Max(DeltaTime,SMALL_NUMBER);
}

void UERMovement::PhysFalling(float DeltaTime,int32 Iterations)
{
    // UE integrates velocity for the whole substep before the impact sweep.
    // Bound that velocity by energy at the actual impact position, so a long
    // frame cannot turn a safe drop into damage or inflate a six-meter fall.
    TGuardValue<bool> Measuring(bMeasuringFall,true);
    TGuardValue<float> Height(FallFrameZ,UpdatedComponent->GetComponentLocation().Z);
    TGuardValue<float> Speed(FallFrameVelocityZ,Velocity.Z);
    Super::PhysFalling(DeltaTime,Iterations);
}
float UERMovement::LandingSpeed() const
{
    const float Down=FMath::Max(0.f,-Velocity.Z);
    if(!bMeasuringFall || !UpdatedComponent)return Down;
    const float Energy=FMath::Square(FallFrameVelocityZ)+2*FMath::Abs(GetGravityZ())*(FallFrameZ-UpdatedComponent->GetComponentLocation().Z);
    return FMath::Min(Down,FMath::Sqrt(FMath::Max(0.f,Energy)));
}
