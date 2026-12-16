#pragma once
#include "CoreMinimal.h"
#include "CollisionQueryParams.h"
class AERCharacter;
class UERPostureMesh;
namespace ERShotTrace
{
// One synchronous cartridge reuses targets/history, but rechecks current cover
// and alive state for every pellet and penetration.
struct FContext
{
    struct FTarget
    {
        AERCharacter* Character=nullptr;
        UERPostureMesh* Posture=nullptr;
        TArray<FTransform> Pose;
        bool Historical=false;
    };
    UWorld* World=nullptr;
    double ShotTime=-1;
    FCollisionQueryParams WorldQuery;
    TArray<FTarget,TInlineAllocator<24>> Targets;
    FContext(UWorld* InWorld,const FCollisionQueryParams& Query,double Time);
};
double RewindSeconds(double PingMilliseconds,double ValidatedViewAge);
double ResolveTime(double Now,double Estimate,double SceneTime,double Receipt=-1.);
// Compare presentation timing with the existing server estimate on the same shot.
double BulletTime(const AERCharacter* Shooter, bool UseSceneTime=true);
bool Melee(UWorld* World,FHitResult& Hit,const FVector& Start,const FVector& End,const FCollisionQueryParams& Query);
// Negative time queries exact current bodies.
bool Pellet(UWorld* World,FHitResult& Hit,const FVector& Start,const FVector& End,const FCollisionQueryParams& Query,double ShotTime=-1,FContext* Context=nullptr);
}
