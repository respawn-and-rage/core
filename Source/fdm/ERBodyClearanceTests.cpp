#include "ERCharacter.h"
#include "ERMovement.h"
#include "Camera/CameraComponent.h"
#include "AIController.h"
#include "ERWeapon.h"
#include "Components/BoxComponent.h"
#include "ERLadder.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Misc/AutomationTest.h"
#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERStablePostureTest,"EclipseRecoil.Movement.StablePosture",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERStablePostureTest::RunTest(const FString&)
{
    UWorld::InitializationValues Values;
    Values.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Values);
    if(!TestNotNull(TEXT("posture world"),World))return false;
    auto* Pawn=World->SpawnActor<AERCharacter>(FVector(0,0,92.5),FRotator::ZeroRotator);
    auto* Movement=CastChecked<UERMovement>(Pawn->GetCharacterMovement());
    Movement->SetMovementMode(MOVE_Walking);
    const FVector Standing=Pawn->GetActorLocation();
    for(int32 Frame=0;Frame<30;++Frame)Movement->UpdateCharacterStateBeforeMovement(1.f/60);
    TestEqual(TEXT("stable standing height"),Pawn->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight(),92.5f);
    TestTrue(TEXT("stable posture does not drift"),Pawn->GetActorLocation().Equals(Standing,.0001));
    Pawn->GetCapsuleComponent()->SetCapsuleHalfHeight(34);
    Pawn->SetActorLocation(FVector(0,0,34));
    Movement->Locomotion.HalfHeight=34;Movement->Locomotion.ProneBlend=.3f;Movement->bProneWanted=true;
    const FVector Low=Pawn->GetActorLocation();
    Movement->UpdateCharacterStateBeforeMovement(.1f);
    TestTrue(TEXT("prone blend advances even when capsule reached its target"),Movement->Locomotion.ProneBlend>.3f);
    TestEqual(TEXT("blend update retains the settled capsule"),Pawn->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight(),34.f);
    for(int32 Frame=0;Frame<90;++Frame)Movement->UpdateCharacterStateBeforeMovement(1.f/60);
    TestEqual(TEXT("prone blend finishes"),Movement->Locomotion.ProneBlend,1.f);
    TestTrue(TEXT("settled prone feet do not move"),Pawn->GetActorLocation().Equals(Low,.0001));
    Movement->bProneWanted=false;
    for(int32 Frame=0;Frame<120;++Frame)Movement->UpdateCharacterStateBeforeMovement(1.f/60);
    TestEqual(TEXT("standing transition remains available"),Pawn->GetCapsuleComponent()->GetUnscaledCapsuleHalfHeight(),92.5f);
    TestEqual(TEXT("standing transition clears prone blend"),Movement->Locomotion.ProneBlend,0.f);
    TestTrue(TEXT("standing transition preserves the feet"),FMath::IsNearlyEqual(Pawn->GetActorLocation().Z,92.5,.001));
    World->DestroyWorld(false);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERBodyClearanceTest,"EclipseRecoil.Movement.BodyClearance",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERBodyClearanceTest::RunTest(const FString&)
{
    UWorld::InitializationValues Values;
    Values.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Values);
    if(!TestNotNull(TEXT("Collision world"),World))return false;
    auto Box=[&](FVector Position,FVector Size)
    {
        auto* Actor=World->SpawnActor<AActor>();
        auto* Component=NewObject<UStaticMeshComponent>(Actor);
        Actor->SetRootComponent(Component);Actor->AddInstanceComponent(Component);
        Component->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube")));
        Component->SetCollisionProfileName(TEXT("BlockAll"));Component->RegisterComponent();
        Component->SetWorldLocation(Position);Component->SetWorldScale3D(Size/100.0);
        return Component;
    };
    Box(FVector(0,0,-25),FVector(2000,2000,50));
    auto* Pawn=World->SpawnActor<AERCharacter>(FVector(0,0,36.15),FRotator::ZeroRotator);
    auto* Move=Cast<UERMovement>(Pawn->GetCharacterMovement());
    Pawn->GetCapsuleComponent()->SetCapsuleHalfHeight(34);
    Move->Locomotion.HalfHeight=34;Move->Locomotion.ProneBlend=1;
    TestTrue(TEXT("Lying footprint clears flat floor"),Move->HasProneClearance(Pawn->GetActorLocation(),FQuat::Identity,1));
    Move->ApplyPosturePresentation();
    TestTrue(TEXT("Prone view is at the head end of the body"),Pawn->GetPawnViewLocation().X>50);
    FVector Eye; FRotator Sight;
    Pawn->GetActorEyesViewPoint(Eye,Sight);
    TestTrue(TEXT("Server eyes and first-person camera coincide"),Eye.Equals(Pawn->Camera->GetComponentLocation(),.01));
    Pawn->SetActorRotation(FRotator(0,90,0));
    const FVector VisualOffset(12,-5,3);
    Pawn->GetMesh()->AddWorldOffset(VisualOffset);
    TestTrue(TEXT("Visual centre keeps network correction and removes rotated prone offset"),
        Pawn->GetVisualCenter().Equals(Pawn->GetActorLocation()+VisualOffset,.01));
    Pawn->SetActorRotation(FRotator::ZeroRotator);
    Move->ApplyPosturePresentation();
    // The edge ends at x=0. The feet are still on the sill while the torso is beyond it.
    Box(FVector(-100,-700,175),FVector(200,200,50));
    FFindFloorResult Floor;
    Pawn->SetActorLocation(FVector(-15,-700,236.15));
    Move->FindFloor(Pawn->GetActorLocation(),Floor,false);
    TestTrue(TEXT("Torso on the sill supports a prone pawn"),Floor.IsWalkableFloor());
    Pawn->SetActorLocation(FVector(24,-700,236.15));
    Move->FindFloor(Pawn->GetActorLocation(),Floor,false);
    TestFalse(TEXT("A trailing capsule rim cannot balance the torso beyond the sill"),Floor.IsWalkableFloor());
    Pawn->SetActorLocation(FVector(45,-700,236.15));
    Move->SetMovementMode(MOVE_Falling);
    FHitResult EdgeHit;
    Move->MoveUpdatedComponent(FVector(2,0,-18),FQuat::Identity,true,&EdgeHit);
    TestTrue(TEXT("Unsupported prone torso drops past the sill while feet trail"),Pawn->GetActorLocation().Z<220);
    Pawn->SetActorLocation(FVector(0,0,36.15));
    Move->SetMovementMode(MOVE_Walking);
    auto* Wall=Box(FVector(130,0,100),FVector(10,400,200));
    FHitResult Hit;
    Move->MoveUpdatedComponent(FVector(100,0,0),FQuat::Identity,true,&Hit);
    TestTrue(TEXT("Head stops before wall outside central capsule"),Hit.bBlockingHit && Pawn->GetActorLocation().X<31);
    Pawn->SetActorLocation(FVector(0,0,36.15));
    Wall->SetWorldLocation(FVector(-70,0,100));
    TestFalse(TEXT("Entry rejected when future feet intersect wall"),Move->HasProneClearance(Pawn->GetActorLocation(),FQuat::Identity,1));
    Wall->SetWorldLocation(FVector(0,80,100));Wall->SetWorldScale3D(FVector(4,.1,2));
    TestTrue(TEXT("Parallel body fits beside wall"),Move->HasProneClearance(Pawn->GetActorLocation(),FQuat::Identity,1));
    TestTrue(TEXT("Turning cannot swing head through wall"),FMath::Abs(Move->ConstrainProneRotation(FRotator(0,90,0)).Yaw)<80);
    Wall->SetWorldLocation(FVector(80,0,100));Wall->SetWorldScale3D(FVector(.1,4,2));
    for(const TCHAR* Key : {TEXT("Pistol"),TEXT("SMG"),TEXT("Shotgun"),TEXT("Assault"),TEXT("Carbine"),TEXT("Sniper"),TEXT("Launcher")})
    {
        const FString Path=FString::Printf(TEXT("/Game/EclipseRecoil/Weapons/Sketchfab/%s/DA_%s"),Key,Key);
        auto* Data=LoadObject<UERWeaponData>(nullptr,*Path);
        if(!TestNotNull(*Path,Data) || !Data->Mesh)continue;
        Pawn->SetActorLocation(FVector(-250,0,94.65));
        Pawn->GetCapsuleComponent()->SetCapsuleHalfHeight(92.5);
        Move->Locomotion.ProneBlend=0;
        Move->Locomotion.HalfHeight=92.5;
        if(!Pawn->Weapon)Pawn->Weapon=World->SpawnActor<AERWeapon>();
        Pawn->Weapon->Data=Data;
        Move->MoveUpdatedComponent(FVector(360,0,0),FQuat::Identity,true,&Hit);
        // UE pulls a swept capsule back by up to 1cm plus .001 of the move.
        TestTrue(*FString::Printf(TEXT("%s stays drawn while the body reaches cover x=%.2f"),Key,Pawn->GetActorLocation().X),
            Hit.bBlockingHit && FMath::Abs(Pawn->GetActorLocation().X+Pawn->GetCapsuleComponent()->GetScaledCapsuleRadius()-75.)<1.5
            && !Pawn->IsWeaponStowed());
        Move->ApplyPosturePresentation();
        const FVector WallEye=Pawn->GetPawnViewLocation();
        const double Reach=Move->GetWeaponReach();
        TestTrue(TEXT("Cover shortens the weapon room"),Move->GetWeaponRoom(WallEye,FVector::ForwardVector,Reach,true)<45.);
        TestEqual(TEXT("Turning clear restores full room"),Move->GetWeaponRoom(WallEye,-FVector::ForwardVector,Reach,true),Reach);
        TestEqual(TEXT("Only the launcher is held back by near cover"),
            Move->IsLaunchObstructed(WallEye,FRotator::ZeroRotator),Data->Payload==EERPayload::LaunchedHE);
        TestFalse(TEXT("The launcher fires away from cover"),Move->IsLaunchObstructed(WallEye,FRotator(0,180,0)));
        Wall->SetWorldLocation(FVector(80,0,30));
        TestFalse(TEXT("The launcher fires over low cover"),Move->IsLaunchObstructed(WallEye,FRotator::ZeroRotator));
        Wall->SetWorldLocation(FVector(80,0,100));
    }
    // Approach a stationary player's projecting weapon from the muzzle end.
    Pawn->SetActorLocation(FVector(-400,400,120));
    auto* Other=World->SpawnActor<AERCharacter>(FVector(-100,400,120),FRotator(0,180,0));
    Move->MoveUpdatedComponent(FVector(300,0,0),FQuat::Identity,true,&Hit);
    TestTrue(*FString::Printf(TEXT("Armed players stop only at body contact x=%.2f"),Pawn->GetActorLocation().X),
        Hit.GetActor()==Other && FMath::Abs(Pawn->GetActorLocation().X+168.)<1.5 && !Pawn->IsWeaponStowed());
    const double PeerReach=Move->GetWeaponReach();
    TestTrue(TEXT("Another player shortens the weapon room"),
        Move->GetWeaponRoom(Pawn->GetPawnViewLocation(),FVector::ForwardVector,PeerReach,true)<45.);
    TestEqual(TEXT("Players do not hold back the launcher"),
        Move->GetWeaponRoom(Pawn->GetPawnViewLocation(),FVector::ForwardVector,PeerReach,false),PeerReach);
    auto* Rifle=World->SpawnActor<AERWeapon>();
    Rifle->Data=LoadObject<UERWeaponData>(nullptr,TEXT("/Game/EclipseRecoil/Weapons/Sketchfab/Assault/DA_Assault"));
    Pawn->Weapon=Rifle;
    World->SpawnActor<AERLadder>(FVector(0,-600,0),FRotator::ZeroRotator);
    Box(FVector(0,-600,50),FVector(8,90,8));
    Move->SetMovementMode(MOVE_Walking);
    Pawn->SetActorLocationAndRotation(FVector(65,-600,94.65),FRotator(0,180,0));
    TestTrue(TEXT("Approaching an intact rung stows the rifle"),Pawn->IsWeaponStowed());
    Pawn->SetActorLocation(FVector(400,-600,94.65));
    TestFalse(TEXT("Leaving the ladder restores the rifle"),Pawn->IsWeaponStowed());
    // A short per-frame approach used to alternate between advancing and bouncing off the wall.
    auto* Viewer=World->SpawnActor<AERCharacter>(FVector(0,1200,100),FRotator::ZeroRotator);
    // A standalone AI controller is local even in a test world without a viewport.
    World->SpawnActor<AAIController>()->Possess(Viewer);
    Viewer->Health->bDead=true;
    Viewer->bHasDeathFocus=true;
    Viewer->DeathFocusPosition=FVector(560,1200,100);
    auto* Barrier=Box(FVector(105,1200,200),FVector(10,400,400));
    Barrier->SetCollisionObjectType(ECC_WorldStatic);
    TestTrue(TEXT("Local death camera is active"),Viewer->IsLocallyControlled() && Viewer->IsDeathCameraActive());
    FMinimalViewInfo View;
    double PreviousX=-1000;
    bool Stable=true;
    for(int32 Frame=0;Frame<240;++Frame)
    {
        Viewer->CalcCamera(1.f/120.f,View);
        Stable &= View.Location.X>=PreviousX-.001 && View.Location.X<=85.01;
        PreviousX=View.Location.X;
    }
    AddInfo(FString::Printf(TEXT("Blocked camera %s, FOV %.2f"),*View.Location.ToString(),View.FOV));
    TestTrue(TEXT("Death camera approaches cover without reversing or crossing it"),Stable && PreviousX>84);
    TestTrue(TEXT("Camera can still slide down the wall"),FMath::Abs(View.Location.Z-125.)<1.);
    Barrier->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Viewer->CalcCamera(.05f,View);
    TestTrue(TEXT("Death camera resumes when cover disappears"),View.Location.X>PreviousX+1);
    World->DestroyWorld(false);
    return true;
}
#endif
