#include "ERPostureMesh.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "ERCharacter.h"
#include "ERMovement.h"
#include "Components/CapsuleComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "ERWeapon.h"
#include "ERWorldWeaponPose.h"
#include "Math/RotationMatrix.h"
#include "ERMatch.h"
#include "GameFramework/PlayerState.h"
#include "Camera/CameraComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

void FERPostureRigCache::Initialize(const FReferenceSkeleton& Ref)
{
    const int32 Count=Ref.GetNum();
    BoneIndices.Reset();ParentIndices.SetNum(Count);TraversalOrder.SetNum(Count);SubtreeEnd.SetNum(Count);ReferenceComponentPose.SetNum(Count);
    TArray<TArray<int32>> ChildBones;ChildBones.SetNum(Count);
    for(int32 Bone=0;Bone<Count;++Bone)
    {
        BoneIndices.Add(Ref.GetBoneName(Bone),Bone);ParentIndices[Bone]=Ref.GetParentIndex(Bone);
        const int32 Parent=ParentIndices[Bone];
        if(Parent!=INDEX_NONE)ChildBones[Parent].Add(Bone);
        ReferenceComponentPose[Bone]=Parent==INDEX_NONE ? Ref.GetRefBonePose()[Bone]:Ref.GetRefBonePose()[Bone]*ReferenceComponentPose[Parent];
    }
    // DFS intervals make ancestry queries constant time without an N-squared
    // table or assuming that sibling branches occupy consecutive bone indices.
    int32 NextOrder=0;
    auto Visit=[&](auto&& Self,int32 Bone)->void
    {
        TraversalOrder[Bone]=NextOrder++;
        for(int32 Child:ChildBones[Bone])Self(Self,Child);
        SubtreeEnd[Bone]=NextOrder;
    };
    for(int32 Bone=0;Bone<Count;++Bone)if(ParentIndices[Bone]==INDEX_NONE)Visit(Visit,Bone);
}

void UERPostureMesh::RefreshRigCache()
{
    auto* RigMesh=GetSkeletalMeshAsset();
    if(!RigMesh || (CachedRigMesh.Get()==RigMesh && RigCache.ParentIndices.Num()==RigMesh->GetRefSkeleton().GetNum()))return;
    CachedRigMesh=RigMesh;RigCache.Initialize(RigMesh->GetRefSkeleton());
    CachedKneeOffset=CachedToeOffset=0;CachedPelvisDepth=4;CachedContactsLeft=CachedContactsRight=FVector::ZeroVector;
    const FString MeshPath=RigMesh->GetPathName();
    TArray<FString> HeelPoints,ToePoints;
    GConfig->GetArray(TEXT("RespawnAndRage.RunningHeel"),*MeshPath,HeelPoints,GGameIni);
    GConfig->GetArray(TEXT("RespawnAndRage.RunningToe"),*MeshPath,ToePoints,GGameIni);
    for(int32 Side=0;Side<2;++Side)
    {
        auto& Boot=RunningBoots[Side];
        Boot.Foot=RigCache.FindBoneIndex(Side==0 ? TEXT("foot_l"):TEXT("foot_r"));
        Boot.Ball=RigCache.FindBoneIndex(Side==0 ? TEXT("ball_l"):TEXT("ball_r"));
        Boot.Thigh=RigCache.FindBoneIndex(Side==0 ? TEXT("thigh_l"):TEXT("thigh_r"));
        Boot.Calf=RigCache.FindBoneIndex(Side==0 ? TEXT("calf_l"):TEXT("calf_r"));
        auto CachePoints=[&](const TArray<FString>& Strings,int32 Bone,TArray<FVector>& Points)
        {
            Points.Reset();
            if(!RigCache.ReferenceComponentPose.IsValidIndex(Bone))return;
            for(const FString& Entry:Strings)
            {
                FVector Point;
                if(!Point.InitFromString(Entry))continue;
                if(Side==1)Point.X=-Point.X;
                Points.Add(RigCache.ReferenceComponentPose[Bone].InverseTransformPosition(Point));
            }
        };
        CachePoints(HeelPoints,Boot.Foot,Boot.HeelPoints);
        CachePoints(ToePoints,Boot.Ball,Boot.ToePoints);
    }
    GConfig->GetFloat(TEXT("RespawnAndRage.KneelingKnee"),*MeshPath,CachedKneeOffset,GGameIni);
    GConfig->GetFloat(TEXT("RespawnAndRage.KneelingToe"),*MeshPath,CachedToeOffset,GGameIni);
    GConfig->GetVector(TEXT("RespawnAndRage.ProneContactsLeft"),*MeshPath,CachedContactsLeft,GGameIni);
    GConfig->GetVector(TEXT("RespawnAndRage.ProneContactsRight"),*MeshPath,CachedContactsRight,GGameIni);
    GConfig->GetFloat(TEXT("RespawnAndRage.PronePelvisDepth"),*MeshPath,CachedPelvisDepth,GGameIni);
}

void ERPosturePose::RotateBranch(const FERPostureRigCache& Ref,TArray<FTransform>& Pose,const TCHAR* RootName,FQuat Rotation)
{
    const int32 Root=Ref.FindBoneIndex(RootName);if(!Pose.IsValidIndex(Root))return;
    const FVector Pivot=Pose[Root].GetLocation();
    for(int32 I=0;I<Pose.Num();++I)if(Ref.InSubtree(I,Root))
    {
        Pose[I].SetLocation(Pivot+Rotation.RotateVector(Pose[I].GetLocation()-Pivot));
        Pose[I].SetRotation(Rotation*Pose[I].GetRotation());
    }
}
void ERPosturePose::FitLimb(const FERPostureRigCache& Ref,TArray<FTransform>& Pose,const TCHAR* UpperName,const TCHAR* LowerName,const TCHAR* HandName,FVector Target,FQuat Rotation,FVector Pole)
{
    const int32 Upper=Ref.FindBoneIndex(UpperName),Lower=Ref.FindBoneIndex(LowerName),Hand=Ref.FindBoneIndex(HandName);
    if(!Pose.IsValidIndex(Upper) || !Pose.IsValidIndex(Lower) || !Pose.IsValidIndex(Hand))return;
    const FTransform OldUpper=Pose[Upper],OldLower=Pose[Lower],OldHand=Pose[Hand];
    const FVector S=Pose[Upper].GetLocation(),E=Pose[Lower].GetLocation(),W=Pose[Hand].GetLocation();
    const float A=FVector::Dist(S,E),B=FVector::Dist(E,W),D=FMath::Clamp(float(FVector::Dist(S,Target)),FMath::Abs(A-B)+.1f,A+B-.1f);
    const FVector Direction=(Target-S).GetSafeNormal();FVector Bend=FVector::VectorPlaneProject(Pole,Direction).GetSafeNormal();
    if(Bend.IsNearlyZero())Bend=FVector::VectorPlaneProject(E-S,Direction).GetSafeNormal();
    const float Along=(A*A-B*B+D*D)/(2*D);const FVector NewE=S+Direction*Along+Bend*FMath::Sqrt(FMath::Max(0.f,A*A-Along*Along)),NewW=S+Direction*D;
    FTransform U=OldUpper,L=OldLower,H=OldHand;
    U.SetRotation(FQuat::FindBetweenNormals((E-S).GetSafeNormal(),(NewE-S).GetSafeNormal())*U.GetRotation());
    L.SetLocation(NewE);L.SetRotation(FQuat::FindBetweenNormals((W-E).GetSafeNormal(),(NewW-NewE).GetSafeNormal())*L.GetRotation());H.SetLocation(NewW);H.SetRotation(Rotation);
    for(int32 I=0;I<Pose.Num();++I)
    {
        const FTransform* Before=Ref.InSubtree(I,Hand) ? &OldHand:Ref.InSubtree(I,Lower) ? &OldLower:Ref.InSubtree(I,Upper) ? &OldUpper:nullptr;
        const FTransform* After=Before==&OldHand ? &H:Before==&OldLower ? &L:&U;
        if(Before)Pose[I]=Pose[I].GetRelativeTransform(*Before)**After;
    }
}
void ERPosturePose::SpreadTwist(const FERPostureRigCache& Ref,TArray<FTransform>& Pose,const TCHAR* LowerName,const TCHAR* HandName,std::initializer_list<const TCHAR*> TwistNames)
{
    const auto& Bind=Ref.ReferenceComponentPose;
    const int32 Lower=Ref.FindBoneIndex(LowerName),Hand=Ref.FindBoneIndex(HandName);
    if(!Pose.IsValidIndex(Lower) || !Pose.IsValidIndex(Hand) || !Bind.IsValidIndex(Lower) || !Bind.IsValidIndex(Hand))return;
    const FVector Forearm=Bind[Hand].GetLocation()-Bind[Lower].GetLocation();
    const double Length=Forearm.Size();
    if(Length<UE_KINDA_SMALL_NUMBER)return;
    const FVector Axis=Forearm/Length;
    // Each bone's rotation since the bind pose, taken relative to the forearm's own and read about the bind forearm axis.
    const FQuat LowerDelta=Pose[Lower].GetRotation()*Bind[Lower].GetRotation().Inverse();
    auto Roll=[&](int32 Bone)
    {
        return (LowerDelta.Inverse()*Pose[Bone].GetRotation()*Bind[Bone].GetRotation().Inverse()).GetTwistAngle(Axis);
    };
    const double HandRoll=Roll(Hand);
    const FVector PosedAxis=LowerDelta.RotateVector(Axis);
    for(const TCHAR* Name:TwistNames)
    {
        const int32 Twist=Ref.FindBoneIndex(Name);
        if(!Pose.IsValidIndex(Twist) || !Bind.IsValidIndex(Twist) || Ref.InSubtree(Hand,Twist))continue;
        const double Share=FMath::Clamp(FVector::DotProduct(Bind[Twist].GetLocation()-Bind[Lower].GetLocation(),Axis)/Length,0.,1.);
        const FQuat Turn(PosedAxis,HandRoll*Share-Roll(Twist));
        const FVector Pivot=Pose[Twist].GetLocation();
        for(int32 I=0;I<Pose.Num();++I)if(Ref.InSubtree(I,Twist))
        {
            Pose[I].SetLocation(Pivot+Turn.RotateVector(Pose[I].GetLocation()-Pivot));
            Pose[I].SetRotation(Turn*Pose[I].GetRotation());
        }
    }
}
namespace
{
using ERPosturePose::RotateBranch;
using ERPosturePose::FitLimb;
// Rebuild only the free hand from its own relaxed skeleton pose. The incoming
// locomotion animation closes the fingers around a rifle even for a sidearm.
void RestPistolHand(const FERPostureRigCache& Ref,TArray<FTransform>& Pose,int32 Wrist,
    const FVector& Forearm,const FVector& ThumbSide)
{
    const int32 Middle=Ref.FindBoneIndex(TEXT("middle_01_l"));
    const int32 Index=Ref.FindBoneIndex(TEXT("index_01_l"));
    const int32 Little=Ref.FindBoneIndex(TEXT("pinky_01_l"));
    if(!Pose.IsValidIndex(Middle) || !Pose.IsValidIndex(Index) || !Pose.IsValidIndex(Little)) return;
    const auto& Bind=Ref.ReferenceComponentPose;
    const FQuat RestBasis=FRotationMatrix::MakeFromXY(Bind[Middle].GetLocation()-Bind[Wrist].GetLocation(),
        Bind[Index].GetLocation()-Bind[Little].GetLocation()).ToQuat();
    const FQuat HandBasis=FRotationMatrix::MakeFromXY(Forearm,ThumbSide).ToQuat();
    FTransform Hand=Pose[Wrist];
    Hand.SetRotation(HandBasis*RestBasis.Inverse()*Bind[Wrist].GetRotation());
    for(int32 Bone=Wrist; Bone<Pose.Num(); ++Bone)
        if(Ref.InSubtree(Bone,Wrist)) Pose[Bone]=Bind[Bone].GetRelativeTransform(Bind[Wrist])*Hand;
    // Curl towards the palm, gradually more from index to little finger.
    const FVector Across=HandBasis.GetAxisY();
    const TCHAR* Roots[]={TEXT("index_01_l"),TEXT("middle_01_l"),TEXT("ring_01_l"),TEXT("pinky_01_l")};
    for(int32 I=0; I<UE_ARRAY_COUNT(Roots); ++I)
        RotateBranch(Ref,Pose,Roots[I],FQuat(Across,FMath::DegreesToRadians(8.f+I*4.f)));
}
FVector GroundedArmPole(const FVector& Shoulder,const FVector& Elbow,const FVector& Wrist,const FVector& Target,const FVector& Up,const FVector& Side,const FVector& Ground,const AActor* Character,const FTransform& Frame,double FloorZ)
{
    const double A=FVector::Distance(Shoulder,Elbow),B=FVector::Distance(Elbow,Wrist);
    const double D=FMath::Clamp(FVector::Distance(Shoulder,Target),FMath::Abs(A-B)+.1,A+B-.1);
    const FVector Direction=(Target-Shoulder).GetSafeNormal();
    const FVector PlaneUp=FVector::VectorPlaneProject(Up,Direction).GetSafeNormal();
    FVector PlaneSide=FVector::CrossProduct(Direction,PlaneUp).GetSafeNormal();
    if(FVector::DotProduct(PlaneSide,Side)<0)PlaneSide=-PlaneSide;
    const double Along=(A*A-B*B+D*D)/(2*D),Radius=FMath::Sqrt(FMath::Max(0.0,A*A-Along*Along));
    const double Vertical=Radius*FVector::DotProduct(PlaneUp,Up);
    if(Vertical<.01)return Side-Up*.15f;
    const double Height=FMath::Clamp(FVector::DotProduct(Ground-Shoulder-Direction*Along,Up)/Vertical,-1.0,1.0);
    const FVector GroundPole=PlaneUp*Height+PlaneSide*FMath::Sqrt(FMath::Max(0.0,1-Height*Height));
    if(Character)
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(ERProneArmRoom),false,Character);
        auto Clear=[&](const FVector& Pole)
        {
            const FVector Joint=Shoulder+Direction*Along+Pole*Radius;
            FHitResult Contact;
            FVector Start=Frame.TransformPosition(Shoulder), End=Frame.TransformPosition(Joint);
            Start.Z=FMath::Max(Start.Z,FloorZ+7.0);
            End.Z=FMath::Max(End.Z,FloorZ+7.0);
            return !Character->GetWorld()->SweepSingleByChannel(Contact,Start,End,
                FQuat::Identity,ECC_Pawn,FCollisionShape::MakeBox(FVector(16,16,6)),Query);
        };
        if(Clear(GroundPole))return GroundPole;
        // In tight cover the elbow may lift off its support point, but never
        // pass through the wall. The wrist and both segment lengths stay fixed.
        for(float Raise=.5f;Raise<=4.f;Raise+=.5f)
        {
            const FVector Candidate=(GroundPole+PlaneUp*Raise).GetSafeNormal();
            if(Clear(Candidate))return Candidate;
        }
        return PlaneUp;
    }
    return GroundPole;
}
}
void UERPostureMesh::TickComponent(float DeltaTime,ELevelTick TickType,FActorComponentTickFunction* ThisTickFunction)
{
    const auto* C=Cast<AERCharacter>(GetOwner());const auto* D=C && C->Weapon ? C->Weapon->Data.Get():nullptr;
    const bool Aiming=D && D->bWorldReferencePose && C->Weapon->ScopeLevel>0 && !C->Health->bDead && !C->IsWeaponStowed();
    WorldAimBlend=FMath::FInterpConstantTo(WorldAimBlend,Aiming ? 1.f:0.f,FMath::Min(DeltaTime,.05f),7.f);
    if(!D || !D->bWorldReferencePose || C->Health->bDead || C->IsWeaponStowed())WeaponTuckTarget=FVector4f(0,0,0,0);
    WeaponTuck+=(WeaponTuckTarget-WeaponTuck)*(1.f-FMath::Exp(-16.f*DeltaTime));
    if(D && D->bWorldReferencePose)
    {
        bEnableUpdateRateOptimizations=false;
        // The server needs current bones for hit bodies, and a headless peer never draws.
        // A rendering client refreshes a remote pawn's bones only while it is drawn; its pose still ticks.
        const bool RemoteView=C->GetLocalRole()==ROLE_SimulatedProxy && FApp::CanEverRender();
        VisibilityBasedAnimTickOption=RemoteView ? EVisibilityBasedAnimTickOption::AlwaysTickPose:EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    }
    Super::TickComponent(DeltaTime,TickType,ThisTickFunction);
}

void UERPostureMesh::RetractWeapon(const UERWeaponData& Data,const UERMovement& Movement,FTransform& Gun,
    const FVector& Aim,const FVector& Right,const FVector& Up,float ProneWeight)
{
    const FTransform& Frame=GetComponentTransform();
    const bool Pistol=Data.bOneHanded && Data.Payload==EERPayload::Bullet;
    // Long guns swing about the stock contact and pistols about the grip, so the hands stay near the body.
    const FVector Pivot=Pistol ? Gun.GetLocation() : Gun.TransformPosition(Data.WorldStockContact);
    const auto Bounds=Data.Mesh->GetBounds();
    const double Length=FMath::Max(1.,(Bounds.Origin.X+Bounds.BoxExtent.X-(Pistol ? 0. : Data.WorldStockContact.X))*Data.WorldWeaponScale);
    const FVector Start=Frame.TransformPosition(Pivot),Line=Frame.TransformVectorNoScale(Aim).GetSafeNormal();
    const double Unit=1./FMath::Max(.1,GetComponentScale().X);
    // Half the thickness of a turned gun. Sweep from the body axis: a pistol held ahead may already be past a thin wall.
    constexpr double Margin=6.;
    const FVector Body=Movement.UpdatedComponent->GetComponentLocation();
    const double Ahead=ProneWeight<.5 ? FMath::Max(0.,FVector::DotProduct(Start-Body,Line.GetSafeNormal2D())) : 0.;
    const double Wanted=Ahead+Length+Margin;
    auto Room=[&](double Lift){return Movement.GetWeaponRoom(Start-Line*Ahead+FVector(0,0,Lift),Line,Wanted,true)-Ahead;};
    const double Free=Room(0.);
    FVector4f Target(0,0,0,0);
    if(Free<Length+Margin)
    {
        const double Lift=25.*(1.-ProneWeight);
        if(!Pistol && ProneWeight<.5 && Room(Lift)>=Length+Margin)
            Target.W=Lift; // Low cover: carry the gun over its top.
        else
        {
            const double Flat=(Free-Margin)*Line.Size2D();
            const double AimPitch=-FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(Line.Z,-1.,1.)));
            // Point down first, which never shows above cover. Beyond the support hand's reach, swing across the chest.
            const auto* Capsule=CastChecked<AERCharacter>(GetOwner())->GetCapsuleComponent();
            const double Height=Start.Z-(Body.Z-Capsule->GetScaledCapsuleHalfHeight());
            const double FloorPitch=FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp((Height-12.)/Length,0.,1.)));
            const double Down=FMath::Max(AimPitch,FMath::Min3(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Flat/Length,0.,1.))),Pistol ? 65. : 35.,FloorPitch)*(1.-ProneWeight));
            const double Reach=Length*FMath::Cos(FMath::DegreesToRadians(Down));
            auto Swing=[Reach](double Depth){return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Depth/FMath::Max(1.,Reach),0.,1.)));};
            // Swinging about the shoulder would cut through the vest. Slide a long gun in front of the chest as it turns.
            constexpr double Chest=27.;
            const double Turned=FMath::Clamp(Swing(Flat)/45.,0.,1.)*(1.-ProneWeight);
            const double Slide=Pistol ? 0. : FMath::Max(0.,FMath::Min(Chest,Ahead+Flat-3.)-Ahead)*Turned;
            const double Across=FMath::Min(Swing(Flat-Slide),Pistol ? 75. : 88.);
            Target.X=Down-AimPitch;
            Target.Y=Across;
            Target.Z=FMath::Clamp(Reach*FMath::Cos(FMath::DegreesToRadians(Across))-Flat+Slide,0.,Pistol ? 46. : 10.)-Slide;
            // Bring a long gun up to the support shoulder as it turns, and a pistol down from the face to the ribs.
            Target.W=(1.-ProneWeight)*(Pistol ? -.5*Target.Z : 10.*Turned);
        }
    }
    WeaponTuckTarget=Target;
    if(WeaponTuck.IsNearlyZero3(.01f) && FMath::Abs(WeaponTuck.W)<.01f)return;
    const FQuat Turn=FQuat(Up,-FMath::DegreesToRadians(WeaponTuck.Y))*FQuat(Right,FMath::DegreesToRadians(WeaponTuck.X));
    const FVector Forward=FVector::VectorPlaneProject(Aim,Up).GetSafeNormal();
    Gun.SetLocation(Pivot+Turn.RotateVector(Gun.GetLocation()-Pivot)+(Up*WeaponTuck.W-Forward*WeaponTuck.Z)*Unit);
    Gun.SetRotation(Turn*Gun.GetRotation());
}

void UERPostureMesh::GroundRunningBoots(const UERMovement& Movement)
{
    if(RunningBoots[0].HeelPoints.IsEmpty() || !Movement.IsMovingOnGround() ||
        Movement.Locomotion.HalfHeight<92.49f || Movement.Locomotion.ProneBlend>0.f)return;
    const float Weight=FMath::Clamp(Movement.Velocity.Size2D()/50.,0.,1.);
    if(Weight<=0.f)return;

    const auto& Floor=Movement.CurrentFloor;
    if(!Floor.IsWalkableFloor())return;
    const FVector Normal=Floor.HitResult.ImpactNormal;
    if(Normal.Z<=UE_SMALL_NUMBER)return;
    const FTransform& Frame=GetComponentTransform();
    auto& Pose=GetEditableComponentSpaceTransforms();
    for(int32 Side=0;Side<2;++Side)
    {
        const auto& Boot=RunningBoots[Side];
        if(!Pose.IsValidIndex(Boot.Foot) || !Pose.IsValidIndex(Boot.Ball) ||
            !Pose.IsValidIndex(Boot.Calf) || !Pose.IsValidIndex(Boot.Thigh))continue;
        double Gap=DBL_MAX;
        auto Measure=[&](int32 Bone,const TArray<FVector>& Points)
        {
            const FTransform WorldBone=Pose[Bone]*Frame;
            for(const FVector& Point:Points)
                Gap=FMath::Min(Gap,FVector::DotProduct(WorldBone.TransformPosition(Point)-Floor.HitResult.ImpactPoint,Normal)/Normal.Z);
        };
        Measure(Boot.Foot,Boot.HeelPoints);
        Measure(Boot.Ball,Boot.ToePoints);
        // Only correct shallow penetration. Preserve the authored ankle rotation and knee plane.
        // Leave less than 1 mm for the rounded tread between the sampled vertices.
        const double Lift=Weight*FMath::Clamp(.09-Gap,0.,4.);
        if(Lift<=UE_SMALL_NUMBER)continue;
        const FVector Target=Pose[Boot.Foot].GetLocation()+Frame.InverseTransformVector(FVector(0,0,Lift));
        const FVector KneeDirection=Pose[Boot.Calf].GetLocation()-Pose[Boot.Thigh].GetLocation();
        ERPosturePose::FitLimb(RigCache,Pose,Side==0 ? TEXT("thigh_l"):TEXT("thigh_r"),
            Side==0 ? TEXT("calf_l"):TEXT("calf_r"),Side==0 ? TEXT("foot_l"):TEXT("foot_r"),
            Target,Pose[Boot.Foot].GetRotation(),KneeDirection);
    }
}

void UERPostureMesh::FinalizeBoneTransform()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ERPostureFinalize);
    const auto* C = Cast<AERCharacter>(GetOwner());
    const auto* M = C ? Cast<UERMovement>(C->GetCharacterMovement()) : nullptr;
    const auto* Mesh = GetSkeletalMeshAsset();
    RefreshRigCache();
    if(Mesh && M && C->Health && !C->Health->bDead)GroundRunningBoots(*M);
    const float Blend = M ? M->Locomotion.ProneBlend : bPreviewProne ? 1.f : 0.f;
    if (Mesh && ((M && Blend < 1.f && M->Locomotion.HalfHeight < 92.5f) || (!C && bPreviewKneeling)))
    {
        const auto& Ref = RigCache;
        auto& Pose = GetEditableComponentSpaceTransforms();
        const float CrouchDepth = M ? 92.5f - FMath::Max(M->Locomotion.HalfHeight, M->GetCrouchedHalfHeight()) : 30.f;
        const float Kneel = FMath::Clamp(CrouchDepth / 30.f, 0.f, 1.f) * (1.f - Blend);
        const FTransform& Frame = GetComponentTransform();
        const FVector Up = Frame.InverseTransformVector(FVector::UpVector);
        const FVector Forward = C ? Frame.InverseTransformVector(C->GetActorForwardVector()) : FVector::RightVector;
        const int32 LeftFoot = Ref.FindBoneIndex(TEXT("foot_l")), RightFoot = Ref.FindBoneIndex(TEXT("foot_r"));
        const int32 RightHip = Ref.FindBoneIndex(TEXT("thigh_r")), RightKnee = Ref.FindBoneIndex(TEXT("calf_r"));
        const int32 RightBall = Ref.FindBoneIndex(TEXT("ball_r"));
        if (Pose.IsValidIndex(LeftFoot) && Pose.IsValidIndex(RightFoot) &&
            Pose.IsValidIndex(RightHip) && Pose.IsValidIndex(RightKnee))
        {
            const FTransform LeftPlant = Pose[LeftFoot], RightPlant = Pose[RightFoot];
            const FVector Hip = Pose[RightHip].GetLocation();
            const double ThighLength = FVector::Distance(Hip, Pose[RightKnee].GetLocation());
            const double ShinLength = FVector::Distance(Pose[RightKnee].GetLocation(), RightPlant.GetLocation());
            const FVector Toe = Pose.IsValidIndex(RightBall) ? Pose[RightBall].GetLocation() :
                RightPlant.GetLocation() + Forward * 13.f - Up * 7.f;
            // Extend the boot behind the kneeling shin. Use the ball joint for the toe contact.
            const FVector Lateral=C ? Frame.InverseTransformVectorNoScale(C->GetActorRightVector()) : -FVector::ForwardVector;
            const FVector BootAxis=(Toe-RightPlant.GetLocation()).GetSafeNormal();
            const FVector BootTarget=(-Forward-Up*.45f).GetSafeNormal();
            const FQuat BootBasis=FRotationMatrix::MakeFromXY(BootAxis,Lateral).ToQuat();
            const FQuat ToePlant=FRotationMatrix::MakeFromXY(BootTarget,Lateral).ToQuat()*BootBasis.Inverse();
            const FVector AnkleFromToe = ToePlant.RotateVector(RightPlant.GetLocation() - Toe);

            const float KneeOffset=CachedKneeOffset,ToeOffset=CachedToeOffset;

            // Place the knee pad just above the contact plane. Construct the
            // kneeling triangle from the rig's own thigh and shin lengths.
            const FVector Knee = Hip - Up * (FVector::DotProduct(Hip-Toe, Up)/Up.SizeSquared() - 6.f - KneeOffset) - Forward * 12.f;
            // The source kneel puts the left foot forward and opens the grounded right thigh.
            const FVector Outward = Lateral.GetSafeNormal();
            const FVector HipRun = Forward * 12.f - Outward * (ThighLength * .23);
            const FVector KneelingHip = Knee + Up.GetSafeNormal() *
                FMath::Sqrt(FMath::Max(0.0, FMath::Square(ThighLength)-HipRun.SizeSquared())) + HipRun;
            const double AnkleRise = FVector::DotProduct(Toe + AnkleFromToe + Up*ToeOffset - Knee, Up.GetSafeNormal());
            const double ShinRun = FMath::Sqrt(FMath::Max(0.0, FMath::Square(ShinLength)-FMath::Square(AnkleRise)));
            const FVector RearAnkle = Knee - Forward.GetSafeNormal()*ShinRun + Up.GetSafeNormal()*AnkleRise;

            for (FTransform& Bone : Pose)
                Bone.AddToTranslation((KneelingHip-Hip)*Kneel);
            FitLimb(Ref, Pose, TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l"),
                LeftPlant.GetLocation()+Forward*(26.f*Kneel), LeftPlant.GetRotation(), Forward);
            FitLimb(Ref, Pose, TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r"),
                FMath::Lerp(RightPlant.GetLocation(), RearAnkle, Kneel),
                FQuat::Slerp(RightPlant.GetRotation(), ToePlant*RightPlant.GetRotation(), Kneel),
                FMath::Lerp(Forward.GetSafeNormal(), (Knee-KneelingHip).GetSafeNormal(), Kneel));
            if(Pose.IsValidIndex(RightBall))
                RotateBranch(Ref,Pose,TEXT("ball_r"),FQuat(Lateral,FMath::DegreesToRadians(22.f*Kneel)));
        }
    }
    FVector ProneGround=FVector::ZeroVector;
    const FVector ContactsLeft=CachedContactsLeft,ContactsRight=CachedContactsRight;
    double ProneFloorZ=0;
    const float PelvisDepth=CachedPelvisDepth;
    bool GroundedProne = !C && bPreviewProne;
    if (GroundedProne)
    {
        ProneFloorZ = PreviewFloorZ;
        FVector FloorPoint = GetComponentLocation();
        FloorPoint.Z = ProneFloorZ + 12.;
        ProneGround = GetComponentTransform().InverseTransformPosition(FloorPoint);
    }
    auto ElbowGround=[&](bool LeftHand)
    {
        const double Clearance = LeftHand ? ContactsLeft.Z : ContactsRight.Z;
        // The staged elbows rest directly on the asphalt; the joint still sits inside the sleeve.
        const double MenuElbowDrop = !C && bPreviewProne ? 6. : 0.;
        return ProneGround + GetComponentTransform().InverseTransformVector(
            FVector::UpVector * (Clearance - MenuElbowDrop));
    };
    if(C && M && !M->IsFalling() && Blend>0)
    {
        FHitResult Ground;FCollisionQueryParams Query(SCENE_QUERY_STAT(ERProneElbows),false,C);
        GroundedProne=GetWorld()->LineTraceSingleByChannel(Ground,C->GetActorLocation(),C->GetActorLocation()-FVector::UpVector*(C->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+12.f),ECC_Pawn,Query);
        if(GroundedProne)
        {
            ProneFloorZ=Ground.ImpactPoint.Z;
            ProneGround=GetComponentTransform().InverseTransformPosition(Ground.ImpactPoint+FVector::UpVector*12.f);
        }
    }
    if (Mesh && Blend > 0)
    {
        const auto& Ref = RigCache;
        auto& Pose = GetEditableComponentSpaceTransforms();
        const int32 Left = Ref.FindBoneIndex(TEXT("upperarm_l")), Right = Ref.FindBoneIndex(TEXT("upperarm_r"));
        const int32 Neck = Ref.FindBoneIndex(TEXT("neck_01"));
        const int32 Pelvis = Ref.FindBoneIndex(TEXT("pelvis"));
        const FVector NeckPivot=Pose.IsValidIndex(Neck) ? Pose[Neck].GetLocation():FVector::ZeroVector;
        const int32 ThighLeft = Ref.FindBoneIndex(TEXT("thigh_l")), ThighRight = Ref.FindBoneIndex(TEXT("thigh_r"));
        auto InSubtree = [&Ref](int32 Bone, int32 Root)
        {
            return Ref.InSubtree(Bone,Root);
        };
        const FVector Shoulder = Pose.IsValidIndex(Left) && Pose.IsValidIndex(Right) ?
            (Pose[Left].GetLocation() + Pose[Right].GetLocation()) * .5f : FVector::ZeroVector;
        // A common shoulder pivot keeps both rifle grips together while the body lies flat.
        const FQuat Arms(FVector::XAxisVector, Blend * PI * .5f);
        const FQuat Head(FVector::XAxisVector, Blend * FMath::DegreesToRadians(70.f));
        const auto& StraightLegs=Ref.ReferenceComponentPose;
        const FVector PelvisShift = Pose.IsValidIndex(Pelvis) ? Pose[Pelvis].GetLocation() - StraightLegs[Pelvis].GetLocation() : FVector::ZeroVector;
        for (int32 Bone = 0; Bone < Pose.Num(); ++Bone)
        {
            const FTransform Original=Pose[Bone];
            if (InSubtree(Bone,ThighLeft) || InSubtree(Bone,ThighRight))
            {
                const int32 Parent = Ref.GetParentIndex(Bone);
                if (Pose.IsValidIndex(Parent) && Pelvis != INDEX_NONE)
                {
                    FTransform Straight=StraightLegs[Bone];Straight.AddToTranslation(PelvisShift);
                    Pose[Bone].Blend(Original,Straight,Blend);
                }
            }
            else if (InSubtree(Bone,Left) || InSubtree(Bone,Right))
            {
                Pose[Bone].SetLocation(Shoulder + Arms.RotateVector(Original.GetLocation() - Shoulder));
                Pose[Bone].SetRotation(Arms * Original.GetRotation());
            }
            else if (InSubtree(Bone,Neck) && Pose.IsValidIndex(Neck))
            {
                const FVector Pivot = NeckPivot;
                Pose[Bone].SetLocation(Pivot + Head.RotateVector(Original.GetLocation() - Pivot));
                Pose[Bone].SetRotation(Head * Original.GetRotation());
            }
        }
        // The standing reference feet point forward. Counterturn the ankles
        // with the body, otherwise the toes point vertically into the floor.
        RotateBranch(Ref,Pose,TEXT("foot_l"),Arms);
        RotateBranch(Ref,Pose,TEXT("foot_r"),Arms);
        // Support the upper torso on the arms instead of laying the standing
        // chest depth through the floor. Keep the head and grips counterturned.
        const FQuat ChestLift(FVector::XAxisVector,Blend*FMath::DegreesToRadians(18.f));
        RotateBranch(Ref,Pose,TEXT("spine_01"),ChestLift);
        RotateBranch(Ref,Pose,TEXT("neck_01"),ChestLift.Inverse());
        RotateBranch(Ref,Pose,TEXT("clavicle_l"),ChestLift.Inverse());
        RotateBranch(Ref,Pose,TEXT("clavicle_r"),ChestLift.Inverse());
        const float ProneUnit=1.f/FMath::Max(.1f,float(GetComponentScale().X));
        const FVector ProneUp=GetComponentTransform().InverseTransformVectorNoScale(FVector::UpVector).GetSafeNormal();
        const FVector ProneForward=GetComponentTransform().InverseTransformVectorNoScale(C ? C->GetActorForwardVector() : PreviewAimRotation.Vector()).GetSafeNormal();
        const FVector ProneSide=GetComponentTransform().InverseTransformVectorNoScale(C ? C->GetActorRightVector() : FRotationMatrix(PreviewAimRotation).GetUnitAxis(EAxis::Y)).GetSafeNormal();
        const FVector PelvisDrop=-ProneUp*(PelvisDepth*Blend*ProneUnit);
        for(int32 Bone=0;Bone<Pose.Num();++Bone)
            if(Bone==Pelvis || InSubtree(Bone,ThighLeft) || InSubtree(Bone,ThighRight))
                Pose[Bone].AddToTranslation(PelvisDrop);
        for(bool LeftLeg : {true,false})
        {
            const TCHAR* FootName=LeftLeg ? TEXT("foot_l"):TEXT("foot_r");
            const int32 Foot=Ref.FindBoneIndex(FootName);
            const int32 Calf=Ref.FindBoneIndex(LeftLeg ? TEXT("calf_l"):TEXT("calf_r"));
            if(!Pose.IsValidIndex(Foot) || !Pose.IsValidIndex(Calf))continue;
            const FVector Side=LeftLeg ? -ProneSide:ProneSide;
            const TCHAR* ThighName=LeftLeg ? TEXT("thigh_l"):TEXT("thigh_r");
            const TCHAR* CalfName=LeftLeg ? TEXT("calf_l"):TEXT("calf_r");
            const int32 Thigh=Ref.FindBoneIndex(ThighName);
            if(!Pose.IsValidIndex(Thigh))continue;
            float Spread=1.f;
            if(C && GroundedProne)
            {
                const FVector WorldSide=C->GetActorRightVector()*(LeftLeg ? -1.f:1.f);
                const FVector FloorCentre=GetComponentTransform().TransformPosition(ProneGround)+FVector::UpVector*3.f;
                float Room=70.f;
                FCollisionQueryParams Query(SCENE_QUERY_STAT(ERProneLegRoom),false,C);
                for(float Back : {-10.f,-45.f,-80.f})
                {
                    const FVector Start=FloorCentre+C->GetActorForwardVector()*Back;
                    FHitResult Contact;
                    if(GetWorld()->SweepSingleByChannel(Contact,Start,Start+WorldSide*75.f,FQuat::Identity,ECC_Pawn,FCollisionShape::MakeSphere(10.f),Query))
                        Room=FMath::Min(Room,float(Contact.Distance));
                }
                Spread=FMath::Clamp((Room-25.f)/45.f,0.f,1.f);
            }
            const FVector Hip=Pose[Thigh].GetLocation();
            const FVector RestKnee=Pose[Calf].GetLocation();
            const FVector RestAnkle=Pose[Foot].GetLocation();
            const double ThighLength=FVector::Distance(Hip,RestKnee);
            const double ShinLength=FVector::Distance(RestKnee,RestAnkle);
            const int32 Ball=Ref.FindBoneIndex(LeftLeg ? TEXT("ball_l"):TEXT("ball_r"));
            const FVector Toe=Pose.IsValidIndex(Ball) ? Pose[Ball].GetLocation()-RestAnkle : ProneForward*(13.f*ProneUnit);
            const FVector ThighHeading=(-ProneForward+Side*((LeftLeg ? .60f : .32f)*Spread)).GetSafeNormal();
            const FVector ShinHeading=(-ProneForward-Side*((LeftLeg ? .32f : .12f)*Spread)).GetSafeNormal();
            const FVector Ground=GroundedProne ? ProneGround-ProneUp*(12.f*ProneUnit) : Hip-ProneUp*(24.f*ProneUnit);
            const FVector ContactOffsets=LeftLeg ? ContactsLeft:ContactsRight;
            const double KneeHeight=FMath::Clamp(FVector::DotProduct(Ground-Hip,ProneUp)+(12.f+ContactOffsets.Y)*ProneUnit,-.9*ThighLength,.9*ThighLength);
            const FVector Knee=Hip+ProneUp*KneeHeight+ThighHeading*FMath::Sqrt(FMath::Square(ThighLength)-FMath::Square(KneeHeight));
            const double AnkleHeight=FMath::Clamp(FVector::DotProduct(Ground-Knee,ProneUp)+Toe.Size()+(10.f+ContactOffsets.X)*ProneUnit,-.8*ShinLength,.8*ShinLength);
            const FVector Ankle=Knee+ProneUp*AnkleHeight+ShinHeading*FMath::Sqrt(FMath::Square(ShinLength)-FMath::Square(AnkleHeight));
            const FVector Shin=(Ankle-Knee).GetSafeNormal();
            const FVector DownToe=FVector::VectorPlaneProject(-ProneUp,Shin).GetSafeNormal();
            const FQuat BootFrame=FRotationMatrix::MakeFromXZ(Toe.GetSafeNormal(),ProneUp).ToQuat();
            const FQuat ContactFrame=FRotationMatrix::MakeFromXZ(DownToe,-Shin).ToQuat();
            const FQuat RestRotation=Pose[Foot].GetRotation();
            FitLimb(Ref,Pose,ThighName,CalfName,FootName,FMath::Lerp(RestAnkle,Ankle,Blend),
                FQuat::Slerp(RestRotation,ContactFrame*BootFrame.Inverse()*RestRotation,Blend),
                FMath::Lerp(Side-ProneUp*.1f,(Knee-Hip).GetSafeNormal(),Blend));
        }
        const auto* HeldData=C && C->Weapon ? C->Weapon->Data.Get():nullptr;
        if(HeldData && (!HeldData->bWorldReferencePose || C->IsWeaponStowed()))
        {
            const float Unit=1.f/FMath::Max(.1f,float(GetComponentScale().X));
            const FVector Up=GetComponentTransform().InverseTransformVectorNoScale(FVector::UpVector).GetSafeNormal();
            const FVector Aim=GetComponentTransform().InverseTransformVectorNoScale(FRotator(0,C->GetBaseAimRotation().Yaw,0).Vector()).GetSafeNormal();
            const FVector Side=GetComponentTransform().InverseTransformVectorNoScale(C->GetActorRightVector()).GetSafeNormal();
            for(bool LeftHand : {false,true})
            {
                const int32 Upper=Ref.FindBoneIndex(LeftHand ? TEXT("upperarm_l"):TEXT("upperarm_r"));
                const int32 Hand=Ref.FindBoneIndex(LeftHand ? TEXT("hand_l"):TEXT("hand_r"));
                const int32 Lower=Ref.FindBoneIndex(LeftHand ? TEXT("lowerarm_l"):TEXT("lowerarm_r"));
                if(!Pose.IsValidIndex(Upper) || !Pose.IsValidIndex(Hand) || !Pose.IsValidIndex(Lower))continue;
                const FVector ShoulderPosition=Pose[Upper].GetLocation();
                FVector Target=ShoulderPosition+Aim*(35.f*Unit);
                FHitResult Cover;
                const FTransform& Frame=GetComponentTransform();
                FCollisionQueryParams Query(SCENE_QUERY_STAT(ERProneHandRoom),false,C);
                if(GetWorld()->SweepSingleByChannel(Cover,Frame.TransformPosition(ShoulderPosition),Frame.TransformPosition(Target),
                    FQuat::Identity,ECC_Pawn,FCollisionShape::MakeBox(FVector(16,16,6)),Query))
                    Target=FMath::Lerp(ShoulderPosition,Target,FMath::Max(0.f,Cover.Time-.05f));
                const FVector Bend=GroundedProne ? GroundedArmPole(Pose[Upper].GetLocation(),Pose[Lower].GetLocation(),Pose[Hand].GetLocation(),Target,Up,LeftHand ? -Side:Side,ElbowGround(LeftHand),C,GetComponentTransform(),ProneFloorZ):(LeftHand ? -Side:Side)*.65f-Up*.15f;
                FitLimb(Ref,Pose,LeftHand ? TEXT("upperarm_l"):TEXT("upperarm_r"),LeftHand ? TEXT("lowerarm_l"):TEXT("lowerarm_r"),LeftHand ? TEXT("hand_l"):TEXT("hand_r"),
                    FMath::Lerp(Pose[Hand].GetLocation(),Target,Blend),Pose[Hand].GetRotation(),Bend);
            }
        }
    }
    const auto* Data=C ? (C->Weapon ? C->Weapon->Data.Get():nullptr):PreviewWeapon.Get();
    if (Mesh && !C && PreviewBreathPeriod > 0.f)
    {
        // Move the chest and everything carried above it as one branch, leaving the feet planted.
        const float Phase = 2.f * PI * GetWorld()->GetTimeSeconds() / PreviewBreathPeriod + PreviewBreathPhase;
        const float ChestPitch = FMath::DegreesToRadians(1.8f) * FMath::Sin(Phase);
        RotateBranch(RigCache, GetEditableComponentSpaceTransforms(), TEXT("spine_02"),
            FQuat(FVector::ForwardVector, ChestPitch));
    }
    if (Mesh && Data && Data->bWorldReferencePose && M && M->IsMovingOnGround() &&
        C->Health && !C->Health->bDead && !C->IsWeaponStowed())
    {
        const double IdleWeight = 1. - FMath::Clamp(C->GetVelocity().Size2D() / 40., 0., 1.);
        const double RecoveryRemaining = M->GetRecoveryRemaining();
        if (IdleWeight > 0. || RecoveryRemaining > 0.)
        {
            const auto* MatchState = GetWorld()->GetGameState();
            const auto* PlayerState = C->GetPlayerState();
            const double Time = MatchState ? MatchState->GetServerWorldTimeSeconds() : GetWorld()->GetTimeSeconds();
            const double Offset = PlayerState ? PlayerState->GetPlayerId() * 2.4 : 0.;
            const double Phase = 2. * UE_DOUBLE_PI * Time / 4.5 + Offset;
            const double IdleDegrees = FMath::Lerp(.85, .24, double(WorldAimBlend));
            double ChestPitch = IdleDegrees * IdleWeight * FMath::Sin(Phase);
            if (RecoveryRemaining > 0.)
            {
                const double SinceSprint = FMath::Max(0., Time - M->Stamina.SprintUntil);
                const double Fatigue = FMath::Clamp(RecoveryRemaining / M->RecoveryDuration(), 0., 1.);
                const double RecoveryWeight = FMath::SmoothStep(0., .22, SinceSprint) * FMath::Sqrt(Fatigue);
                const double RecoveryDegrees = FMath::Lerp(2.8, .7, double(WorldAimBlend));
                const double RecoveryPhase = 2. * UE_DOUBLE_PI * SinceSprint / 2.2;
                const double MotionWeight = FMath::Lerp(.5, 1., IdleWeight);
                const double RecoveryPitch = RecoveryDegrees * MotionWeight * FMath::Sin(RecoveryPhase);
                ChestPitch = FMath::Lerp(ChestPitch, RecoveryPitch, RecoveryWeight);
            }
            // The normal hand fit and authoritative body update consume this same pose.
            RotateBranch(RigCache, GetEditableComponentSpaceTransforms(), TEXT("spine_02"),
                FQuat(FVector::ForwardVector, FMath::DegreesToRadians(ChestPitch)));
        }
    }
    if(Mesh && Data && Data->bWorldReferencePose && ((!C && PreviewWeapon) || (C && !C->Health->bDead && !C->IsWeaponStowed())))
    {
        const auto& Ref=RigCache;auto& Pose=GetEditableComponentSpaceTransforms();
        const auto* PalmR=Mesh->FindSocket(TEXT("ER_Palm_R"));const auto* PalmL=Mesh->FindSocket(TEXT("ER_Palm_L"));
        const int32 ShoulderR=Ref.FindBoneIndex(TEXT("upperarm_r")),ShoulderL=Ref.FindBoneIndex(TEXT("upperarm_l"));
        if(PalmR && PalmL && Pose.IsValidIndex(ShoulderR) && Pose.IsValidIndex(ShoulderL))
        {
            const float BodyScale=GetComponentScale().X,Unit=1.f/FMath::Max(.1f,BodyScale);
            const FRotator BaseAim = C ? C->GetBaseAimRotation() :
                PreviewBreathPeriod > 0.f ? PreviewAimRotation : GetOwner()->GetActorRotation();
            const FVector ActorRight = C ? C->GetActorRightVector() :
                PreviewBreathPeriod > 0.f ? FRotationMatrix(PreviewAimRotation).GetUnitAxis(EAxis::Y) : GetOwner()->GetActorRightVector();
            const FVector Right=GetComponentTransform().InverseTransformVectorNoScale(ActorRight).GetSafeNormal();
            const FVector Up=GetComponentTransform().InverseTransformVectorNoScale(FVector::UpVector).GetSafeNormal();
            const bool Pistol=Data->bOneHanded && Data->Payload==EERPayload::Bullet;
            const bool SourcePistolPose=Pistol && !Data->WorldPistolReadyOffset.IsNearlyZero();
            const float Pitch=FMath::Clamp(FRotator::NormalizeAxis(BaseAim.Pitch),-65.f,65.f);
            const FVector Aim=GetComponentTransform().InverseTransformVectorNoScale(FRotator(Pitch,BaseAim.Yaw,0).Vector()).GetSafeNormal();
            const FQuat GunRotation=FRotationMatrix::MakeFromXZ(Aim,Up).ToQuat();
            const float ShoulderHalfWidth=FVector::Distance(Pose[ShoulderR].GetLocation(),Pose[ShoulderL].GetLocation())*.5f;
            // Turn the chest as well as the shoulder girdle. Rotating only the
            // clavicles left the jacket facing straight into the stock line.
            const float AimBlend = C ? WorldAimBlend : bPreviewScoped ? 1.f : 0.f;
            const float OpticalPose = Data->ScopeMode == 2 ? AimBlend : 0.f;
            if(!Pistol)
            {
                // Bring the upper torso toward the optic while the contact solver keeps both palms seated.
                const FQuat Lean(Right,FMath::DegreesToRadians(4.f*OpticalPose*(1.f-Blend)));
                RotateBranch(Ref,Pose,TEXT("spine_02"),Lean);
                const FQuat ChestTurn(Up,FMath::DegreesToRadians(FMath::Lerp(FMath::Lerp(30.f,15.f,AimBlend),FMath::Lerp(6.f,3.f,AimBlend),Blend)));
                const FQuat LowerTurn=FQuat::Slerp(FQuat::Identity,ChestTurn,.45f);
                RotateBranch(Ref,Pose,TEXT("spine_01"),LowerTurn);
                RotateBranch(Ref,Pose,TEXT("spine_03"),ChestTurn*LowerTurn.Inverse());
                const FQuat HeadTilt(GunRotation.GetAxisX(),FMath::DegreesToRadians(-7.f*OpticalPose*(1.f-Blend)));
                RotateBranch(Ref,Pose,TEXT("neck_01"),HeadTilt*ChestTurn.Inverse());
                // Lift the face to the ocular as the prone body rolls forward.
                const int32 HeadBone=Ref.FindBoneIndex(TEXT("head"));
                const float HeadAlignment = Blend * OpticalPose;
                if (HeadAlignment > 0.f && Pose.IsValidIndex(HeadBone))
                {
                    const FQuat StandingBasis=FRotator(Pitch,BaseAim.Yaw,0.f).Quaternion()*FRotator(0.f,-90.f,0.f).Quaternion();
                    const FQuat LookingForward=GetComponentQuat().Inverse()*StandingBasis*Ref.ReferenceComponentPose[HeadBone].GetRotation();
                    const FQuat NeckTurn=LookingForward*Pose[HeadBone].GetRotation().Inverse();
                    RotateBranch(Ref,Pose,TEXT("neck_01"),FQuat::Slerp(FQuat::Identity,NeckTurn,HeadAlignment));
                }
            }
            const float StandingShoulder=SourcePistolPose ? 0.f : Pistol ? FMath::Lerp(40.f,45.f,AimBlend):FMath::Lerp(14.f,16.f,AimBlend);
            const FQuat ShoulderTurn(Up,FMath::DegreesToRadians(FMath::Lerp(StandingShoulder,Pistol ? 15.f:FMath::Lerp(5.f,7.f,AimBlend),Blend)));
            const float CrouchWeight=M ? (1.f-Blend)*FMath::Clamp((92.5f-M->Locomotion.HalfHeight)/30.f,0.f,1.f) : bPreviewKneeling ? 1.f : 0.f;
            const float RelaxShoulder=Pistol ? 0.f : CrouchWeight;
            const FQuat ShoulderDrop(FVector::CrossProduct(Right,Up),FMath::DegreesToRadians(-14.f*RelaxShoulder));
            RotateBranch(Ref,Pose,TEXT("clavicle_r"),ShoulderDrop*FQuat::Slerp(ShoulderTurn,FQuat::Identity,.75f*RelaxShoulder));
            RotateBranch(Ref,Pose,TEXT("clavicle_l"),ShoulderTurn);
            if(RelaxShoulder>KINDA_SMALL_NUMBER)
            {
                const FVector ShoulderInset=(-Right*3.f-Up)*(Unit*RelaxShoulder);
                const int32 Clavicle=Ref.FindBoneIndex(TEXT("clavicle_r"));
                for(int32 Bone=0;Bone<Pose.Num();++Bone)
                    if(Ref.InSubtree(Bone,Clavicle))
                        Pose[Bone].AddToTranslation(ShoulderInset);
            }
            FTransform Gun(GunRotation,FVector::ZeroVector,FVector(Data->WorldWeaponScale*Unit));
            // Neutral carry follows the upper-arm length, at right-elbow height.
            // The stock passes below the upper arm rather than through the chest.
            const int32 ElbowR=Ref.FindBoneIndex(TEXT("lowerarm_r"));
            const float UpperArm=Pose.IsValidIndex(ElbowR) ? FVector::Distance(Pose[ShoulderR].GetLocation(),Pose[ElbowR].GetLocation()):30.f*Unit;
            const FVector ShoulderCentre=(Pose[ShoulderR].GetLocation()+Pose[ShoulderL].GetLocation())*.5f;
            // Bring the stock 4 cm inward from the previous outer-arm line,
            // into the middle of the opening between jacket and upper arm.
            const float StockSide=ShoulderHalfWidth-1.f*Unit;
            const float ShoulderSide=FVector::DotProduct(Pose[ShoulderR].GetLocation()-ShoulderCentre,Right);
            const FVector Ready=Pose[ShoulderR].GetLocation()+Aim*(FMath::Lerp(10.f,4.f,Blend)*Unit)
                +Right*(StockSide-ShoulderSide)-Up*(UpperArm*.9f*(1.f-Blend));
            const FVector StockXY(Data->WorldStockContact.X,Data->WorldStockContact.Y,0);
            const FVector NeutralOrigin=Ready-Gun.TransformVector(StockXY);
            const FVector AimedPocket=Pose[ShoulderR].GetLocation()+Aim*(7.f*Unit)-Right*(3.f*Unit)+Up*(5.f*Unit);
            const FVector OpticClearance=(Right*5.f+Aim*3.f-Up*11.5f)*(Unit*OpticalPose*(1.f-Blend));
            const FVector AimedOrigin=AimedPocket+OpticClearance-Gun.TransformVector(Data->WorldStockContact);
            FVector PistolOrigin=ShoulderCentre+Aim*(36*Unit)-Up*(12*Unit*(1.f-Blend));
            if (SourcePistolPose)
            {
                double ArmLengthSum=0.;
                for (const bool LeftHand : {false,true})
                {
                    const int32 Shoulder=LeftHand ? ShoulderL : ShoulderR;
                    const int32 Elbow=Ref.FindBoneIndex(LeftHand ? TEXT("lowerarm_l") : TEXT("lowerarm_r"));
                    const int32 Wrist=Ref.FindBoneIndex(LeftHand ? TEXT("hand_l") : TEXT("hand_r"));
                    ArmLengthSum+=Pose.IsValidIndex(Elbow) && Pose.IsValidIndex(Wrist)
                        ? FVector::Distance(Pose[Shoulder].GetLocation(),Pose[Elbow].GetLocation())+
                          FVector::Distance(Pose[Elbow].GetLocation(),Pose[Wrist].GetLocation())
                        : 54.*Unit;
                }
                const FVector SourceOrigin=ShoulderCentre+GunRotation.RotateVector(Data->WorldPistolReadyOffset)*(ArmLengthSum*.5);
                PistolOrigin=FMath::Lerp(SourceOrigin,PistolOrigin,Blend);
            }
            Gun.SetLocation(Pistol ? PistolOrigin : FMath::Lerp(NeutralOrigin,AimedOrigin,AimBlend));
            const bool GroundedRifle=GroundedProne && !Pistol && Data->Payload==EERPayload::Bullet;
            if(GroundedRifle)
                Gun.AddToTranslation((Aim*4.f-Up*7.f)*(Blend*Unit));
            if (GroundedRifle && OpticalPose < 1.f)
            {
                const FBox GunWorldBounds=Data->Mesh->GetBounds().GetBox().TransformBy(Gun*GetComponentTransform());
                const double Lift=FMath::Max(0.,ProneFloorZ+.75-GunWorldBounds.Min.Z);
                Gun.AddToTranslation(Up*(Lift*Unit*Blend*(1.f-OpticalPose)));
            }
            if (C && Blend > 0.f && OpticalPose > 0.f)
            {
                const FVector Eye=GetComponentTransform().InverseTransformPosition(C->GetPawnViewLocation());
                const FVector Lens=Gun.TransformPosition(Data->IronSightOffset);
                Gun.AddToTranslation(FVector::VectorPlaneProject(Eye-Lens,Aim)*(Blend*OpticalPose));
            }
            if (!C && PreviewAimTarget.IsSet())
            {
                const FVector Target = GetComponentTransform().InverseTransformPosition(PreviewAimTarget.GetValue());
                Gun.SetRotation(FRotationMatrix::MakeFromXZ(Target - Gun.GetLocation(), Up).ToQuat());
            }
            if(M)RetractWeapon(*Data,*M,Gun,Aim,Right,Up,Blend);
            auto FitPalm=[&](bool LeftHand,FVector Contact,FQuat PalmRotation)
            {
                const auto* Socket=LeftHand ? PalmL:PalmR;const int32 Hand=Ref.FindBoneIndex(Socket->BoneName);
                if(!Pose.IsValidIndex(Hand))return;
                const FQuat Rotation=Gun.GetRotation()*PalmRotation*Socket->GetSocketLocalTransform().GetRotation().Inverse();
                const FVector Wrist=Gun.TransformPosition(Contact)-Rotation.RotateVector(Socket->RelativeLocation*Pose[Hand].GetScale3D());
                const int32 Upper=Ref.FindBoneIndex(LeftHand ? TEXT("upperarm_l"):TEXT("upperarm_r")),Lower=Ref.FindBoneIndex(LeftHand ? TEXT("lowerarm_l"):TEXT("lowerarm_r"));
                // Elbows hang low and close in, as in a modern shooting stance, rather than winging out.
                const float ElbowWidth=FMath::Lerp(.48f,LeftHand ? .18f : .32f,OpticalPose);
                FVector Bend=(LeftHand ? -Right:Right)*ElbowWidth-Up;
                if (SourcePistolPose)
                {
                    const FVector SourceBend=LeftHand ? Data->WorldPistolLeftElbowPole : Data->WorldPistolRightElbowPole;
                    Bend=FMath::Lerp(Gun.GetRotation().RotateVector(SourceBend),Bend,Blend);
                }
                if(GroundedProne && Pose.IsValidIndex(Upper) && Pose.IsValidIndex(Lower))
                    Bend=FMath::Lerp(Bend,GroundedArmPole(Pose[Upper].GetLocation(),Pose[Lower].GetLocation(),Pose[Hand].GetLocation(),Wrist,Up,LeftHand ? -Right:Right,GroundedRifle ? ElbowGround(LeftHand):ProneGround,C,GetComponentTransform(),ProneFloorZ),Blend);
                FitLimb(Ref,Pose,LeftHand ? TEXT("upperarm_l"):TEXT("upperarm_r"),LeftHand ? TEXT("lowerarm_l"):TEXT("lowerarm_r"),LeftHand ? TEXT("hand_l"):TEXT("hand_r"),Wrist,Rotation,Bend);
            };
            FitPalm(false,Data->WorldRightPalmContact,Data->WorldRightPalmRotation.Quaternion());
            if (Pistol)
            {
                const int32 Elbow = Ref.FindBoneIndex(TEXT("lowerarm_l"));
                const int32 Wrist = Ref.FindBoneIndex(TEXT("hand_l"));
                if (Pose.IsValidIndex(Elbow) && Pose.IsValidIndex(Wrist))
                {
                    const FVector Forward = FVector::CrossProduct(Right,Up).GetSafeNormal();
                    const FVector Shoulder = Pose[ShoulderL].GetLocation();
                    const FVector AtHip = Shoulder + (Forward*8.f-Right*4.f-Up*46.f)*Unit;
                    const FVector BesideChest = Shoulder + (Forward*23.f-Right*9.f+Up*2.f)*Unit;
                    const FVector Target = FMath::Lerp(AtHip,BesideChest,Blend);
                    FVector Pole = -Forward*.8f-Right*.4f;
                    if (GroundedProne)
                        Pole = FMath::Lerp(Pole,GroundedArmPole(Shoulder,Pose[Elbow].GetLocation(),Pose[Wrist].GetLocation(),Target,Up,-Right,ElbowGround(true),C,GetComponentTransform(),ProneFloorZ),Blend);
                    FitLimb(Ref,Pose,TEXT("upperarm_l"),TEXT("lowerarm_l"),TEXT("hand_l"),Target,Pose[Wrist].GetRotation(),Pole);
                    const FVector Forearm = (Pose[Wrist].GetLocation()-Pose[Elbow].GetLocation()).GetSafeNormal();
                    RestPistolHand(Ref,Pose,Wrist,Forearm,FMath::Lerp(Forward,-Right,Blend));
                }
            }
            else
            {
                const int32 RH=Ref.FindBoneIndex(PalmR->BoneName);
                const float ParentScale=BodyScale*(PalmR->GetSocketLocalTransform()*Pose[RH]).GetScale3D().X;
                Gun=ERWorldWeaponPose::Attachment(*Data,ParentScale)*PalmR->GetSocketLocalTransform()*Pose[RH];
                Gun.SetScale3D(FVector(Data->WorldWeaponScale*Unit));
                FitPalm(true,ERWorldWeaponPose::SupportContact(*Data,C ? C->GetTeamAppearance():PreviewAppearance),Data->WorldLeftPalmRotation.Quaternion());
            }
        }
    }
    if (Mesh && Data && Data->bFitSupportHand && !Data->bWorldReferencePose)
    {
        const auto& Ref=RigCache;auto& Pose=GetEditableComponentSpaceTransforms();
        const auto* Right=Mesh->FindSocket(TEXT("HandGrip_R"));
        const auto* Surface=Data->SupportSurfaceContacts.IsEmpty() ? nullptr : Mesh->FindSocket(TEXT("ER_Palm_L"));
        const auto* Left=Surface ? Surface : Mesh->FindSocket(TEXT("HandGrip_L"));
        auto FitArm=[&](const TCHAR* UpperName,const TCHAR* LowerName,const TCHAR* HandName,FVector Target,FQuat Rotation)
        {
            const int32 Upper=Ref.FindBoneIndex(UpperName),Lower=Ref.FindBoneIndex(LowerName),Hand=Ref.FindBoneIndex(HandName);
            if (!Pose.IsValidIndex(Upper) || !Pose.IsValidIndex(Lower) || !Pose.IsValidIndex(Hand)) return;
            const FTransform OldUpper=Pose[Upper],OldLower=Pose[Lower],OldHand=Pose[Hand];
            const FVector Shoulder=Pose[Upper].GetLocation(),Elbow=Pose[Lower].GetLocation(),Wrist=Pose[Hand].GetLocation();
            const float A=FVector::Distance(Shoulder,Elbow),B=FVector::Distance(Elbow,Wrist);
            const FVector Direction=(Target-Shoulder).GetSafeNormal();
            const float D=FMath::Clamp(FVector::Distance(Shoulder,Target),FMath::Abs(A-B)+.1f,A+B-.1f);
            FVector Bend=FVector::VectorPlaneProject(Elbow-Shoulder,Direction).GetSafeNormal();
            if (Bend.IsNearlyZero()) Bend=FVector::VectorPlaneProject(-FVector::ZAxisVector,Direction).GetSafeNormal();
            const float Along=(A*A-B*B+D*D)/(2.f*D);
            const FVector NewElbow=Shoulder+Direction*Along+Bend*FMath::Sqrt(FMath::Max(0.f,A*A-Along*Along));
            const FVector NewWrist=Shoulder+Direction*D;
            FTransform NewUpper=Pose[Upper],NewLower=Pose[Lower],NewHand=Pose[Hand];
            NewUpper.SetRotation(FQuat::FindBetweenNormals((Elbow-Shoulder).GetSafeNormal(),(NewElbow-Shoulder).GetSafeNormal())*NewUpper.GetRotation());
            NewLower.SetRotation(FQuat::FindBetweenNormals((Wrist-Elbow).GetSafeNormal(),(NewWrist-NewElbow).GetSafeNormal())*NewLower.GetRotation());
            NewLower.SetLocation(NewElbow);NewHand.SetLocation(NewWrist);NewHand.SetRotation(Rotation);
            for (int32 Bone=Upper;Bone<Pose.Num();++Bone)
            {
                const FTransform* Before=Ref.InSubtree(Bone,Hand) ? &OldHand:Ref.InSubtree(Bone,Lower) ? &OldLower:Ref.InSubtree(Bone,Upper) ? &OldUpper:nullptr;
                const FTransform* After=Before==&OldHand ? &NewHand:Before==&OldLower ? &NewLower:&NewUpper;
                if(Before)Pose[Bone]=Pose[Bone].GetRelativeTransform(*Before)**After;
            }
        };
        const int32 RightBone=Right ? Ref.FindBoneIndex(Right->BoneName) : INDEX_NONE;
        const int32 Upper=Ref.FindBoneIndex(TEXT("upperarm_l")),Lower=Ref.FindBoneIndex(TEXT("lowerarm_l")),Hand=Ref.FindBoneIndex(TEXT("hand_l"));
        if (Right && Left && Pose.IsValidIndex(RightBone) && Pose.IsValidIndex(Upper) && Pose.IsValidIndex(Lower) && Pose.IsValidIndex(Hand))
        {
            FTransform Weapon=Data->GripTransform * Right->GetSocketLocalTransform() * Pose[RightBone];
            if (Surface)
            {
                // Seat the stock near the shoulder rather than holding the gun at full reach.
                FitArm(TEXT("upperarm_r"),TEXT("lowerarm_r"),TEXT("hand_r"),Pose[RightBone].GetLocation()-Weapon.GetUnitAxis(EAxis::X)*12.f,Pose[RightBone].GetRotation());
                Weapon=Data->GripTransform * Right->GetSocketLocalTransform() * Pose[RightBone];
            }
            const FQuat Rotation=Surface ? Weapon.GetRotation()*Data->SupportPalmRotation.Quaternion()*Left->GetSocketLocalTransform().GetRotation().Inverse() : Pose[Hand].GetRotation();
            const FVector Offset=Rotation.RotateVector(Left->RelativeLocation*Pose[Hand].GetScale3D());
            const FVector Shoulder=Pose[Upper].GetLocation();
            const float Reach=FVector::Distance(Shoulder,Pose[Lower].GetLocation())+FVector::Distance(Pose[Lower].GetLocation(),Pose[Hand].GetLocation())-.1f;
            FVector Target=Weapon.TransformPosition(Data->SupportHandOffset)-Offset;
            if (Surface)
            {
                for (const FVector& Point : Data->SupportSurfaceContacts)
                {
                    Target=Weapon.TransformPosition(Point)-Offset;
                    if (FVector::Distance(Shoulder,Target)<=Reach) break;
                }
            }
            else for (float Slide=.25f;Slide<=10.f && FVector::Distance(Shoulder,Target)>Reach;Slide+=.25f)
                Target=Weapon.TransformPosition(Data->SupportHandOffset-FVector(Slide,0,0))-Offset;
            FitArm(TEXT("upperarm_l"),TEXT("lowerarm_l"),TEXT("hand_l"),Target,Rotation);
        }
    }
    if(Mesh && C && C->Weapon && Data && AERWeapon::IsHandGrenade(Data->Payload) &&
        !C->Health->bDead && C->GrenadeThrowPoseBlend>.001f)
    {
        const auto& Ref=RigCache;auto& Pose=GetEditableComponentSpaceTransforms();
        const int32 Upper=Ref.FindBoneIndex(TEXT("upperarm_r")),Lower=Ref.FindBoneIndex(TEXT("lowerarm_r")),Hand=Ref.FindBoneIndex(TEXT("hand_r"));
        if(Pose.IsValidIndex(Upper) && Pose.IsValidIndex(Lower) && Pose.IsValidIndex(Hand))
        {
            const FTransform OldUpper=Pose[Upper],OldLower=Pose[Lower],OldHand=Pose[Hand];
            const FRotator Yaw(0,C->GetBaseAimRotation().Yaw,0);
            const FVector TargetWorld=C->Camera->GetComponentLocation()+
                Yaw.RotateVector(AERProjectile::ThrowHandOffset(C->Weapon->bThrowOverhead));
            const FVector Target=GetComponentTransform().InverseTransformPosition(TargetWorld);
            const FVector Shoulder=Pose[Upper].GetLocation(),Elbow=Pose[Lower].GetLocation(),Wrist=Pose[Hand].GetLocation();
            const float A=FVector::Distance(Shoulder,Elbow),B=FVector::Distance(Elbow,Wrist);
            const FVector Direction=(Target-Shoulder).GetSafeNormal();
            const float D=FMath::Clamp(FVector::Distance(Shoulder,Target),FMath::Abs(A-B)+.1f,A+B-.1f);
            FVector Bend=FVector::VectorPlaneProject(GetComponentTransform().InverseTransformVectorNoScale(Yaw.RotateVector(FVector(.2f,1.f,0))),Direction).GetSafeNormal();
            if(Bend.IsNearlyZero()) Bend=FVector::VectorPlaneProject(FVector::ZAxisVector,Direction).GetSafeNormal();
            const float Along=(A*A-B*B+D*D)/(2.f*D);
            const FVector NewElbow=Shoulder+Direction*Along+Bend*FMath::Sqrt(FMath::Max(0.f,A*A-Along*Along));
            const FVector NewWrist=Shoulder+Direction*D;
            const FQuat UpperTurn=FQuat::FindBetweenNormals((Elbow-Shoulder).GetSafeNormal(),(NewElbow-Shoulder).GetSafeNormal());
            const FQuat LowerTurn=FQuat::FindBetweenNormals((Wrist-Elbow).GetSafeNormal(),(NewWrist-NewElbow).GetSafeNormal());
            FTransform NewUpper=Pose[Upper],NewLower=Pose[Lower],NewHand=Pose[Hand];
            NewUpper.SetRotation(UpperTurn*NewUpper.GetRotation());
            NewLower.SetLocation(NewElbow);NewLower.SetRotation(LowerTurn*NewLower.GetRotation());
            NewHand.SetLocation(NewWrist);NewHand.SetRotation(LowerTurn*NewHand.GetRotation());
            for(int32 Bone=Upper;Bone<Pose.Num();++Bone)
            {
                const FTransform* Before=Ref.InSubtree(Bone,Hand) ? &OldHand:Ref.InSubtree(Bone,Lower) ? &OldLower:Ref.InSubtree(Bone,Upper) ? &OldUpper:nullptr;
                const FTransform* After=Before==&OldHand ? &NewHand:Before==&OldLower ? &NewLower:&NewUpper;
                if(Before)
                {
                    const FTransform Original=Pose[Bone];
                    const FTransform Ready=Original.GetRelativeTransform(*Before)**After;
                    Pose[Bone].Blend(Original,Ready,C->GrenadeThrowPoseBlend);
                }
            }
        }
    }
    if(Mesh && C && Data && AERWeapon::IsHandGrenade(Data->Payload) && !C->Health->bDead && C->GrenadeThrowPoseBlend>.001f)
    {
        // Relax the empty support arm instead of leaving the rifle support pose.
        const auto& Ref=RigCache;auto& Pose=GetEditableComponentSpaceTransforms();
        const int32 Upper=Ref.FindBoneIndex(TEXT("upperarm_l")),Lower=Ref.FindBoneIndex(TEXT("lowerarm_l"));
        if(Pose.IsValidIndex(Upper) && Pose.IsValidIndex(Lower))
        {
            const FVector Pivot=Pose[Upper].GetLocation();
            const FVector RestWorld=FMath::Lerp(FVector(0,0,-1),C->GetActorForwardVector(),Blend).GetSafeNormal();
            const FVector Down=GetComponentTransform().InverseTransformVectorNoScale(RestWorld).GetSafeNormal();
            const FQuat Turn=FQuat::FindBetweenNormals((Pose[Lower].GetLocation()-Pivot).GetSafeNormal(),Down);
            for(int32 Bone=Upper;Bone<Pose.Num();++Bone)
            {
                if(!Ref.InSubtree(Bone,Upper))continue;
                const FTransform Original=Pose[Bone];FTransform Rest=Original;
                Rest.SetLocation(Pivot+Turn.RotateVector(Original.GetLocation()-Pivot));Rest.SetRotation(Turn*Original.GetRotation());
                Pose[Bone].Blend(Original,Rest,C->GrenadeThrowPoseBlend);
            }
        }
    }
    if(Mesh)
    {
        // Grip and prone fits turn the hands without the forearms; spread that roll along each forearm.
        auto& Pose=GetEditableComponentSpaceTransforms();
        ERPosturePose::SpreadTwist(RigCache,Pose,TEXT("lowerarm_l"),TEXT("hand_l"),{TEXT("lowerarm_twist_01_l"),TEXT("lowerarm_twist_02_l")});
        ERPosturePose::SpreadTwist(RigCache,Pose,TEXT("lowerarm_r"),TEXT("hand_r"),{TEXT("lowerarm_twist_01_r"),TEXT("lowerarm_twist_02_r")});
    }
    // The engine pushes kinematic bodies before this override. Server hit volumes
    // must take the visible procedural pose, or bullets test an arm and head that moved.
    if(C && C->HasAuthority() && !Bodies.IsEmpty())
        UpdateKinematicBonesToAnim(GetEditableComponentSpaceTransforms(),ETeleportType::TeleportPhysics,false,EAllowKinematicDeferral::DisallowDeferral);
    Super::FinalizeBoneTransform();
    if(C && C->HasAuthority() && !C->Health->bDead && !Bodies.IsEmpty())ShotHistory.Record(this);
    else ShotHistory.Reset();
}
