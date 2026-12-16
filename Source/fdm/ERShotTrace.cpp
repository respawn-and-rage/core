#include "ERShotTrace.h"
#include "ERCharacter.h"
#include "ERPostureMesh.h"
#include "ERMovement.h"
#include "GameFramework/PlayerState.h"
#include "Components/SkeletalMeshComponent.h"
#include "EngineUtils.h"
#include "Engine/World.h"

double ERShotTrace::RewindSeconds(double PingMilliseconds,double ValidatedViewAge)
{
    const double Ping=FMath::IsFinite(PingMilliseconds) ? FMath::Max(0.,PingMilliseconds):0.;
    const double Age=FMath::IsFinite(ValidatedViewAge) ? FMath::Max(0.,ValidatedViewAge):0.;
    return FMath::Clamp(Ping*.0005+Age,0.,FERShotHistory::MaxRewind);
}
double ERShotTrace::ResolveTime(double Now,double Estimate,double SceneTime,double Receipt)
{
    // Bound the correction instead of abruptly dropping it when a server
    // tick batches several moves. The receipt estimate is already capped.
    if(!FMath::IsFinite(SceneTime) || SceneTime<=0)return Estimate;
    const double Earliest=Now-FERShotHistory::MaxRewind;
    if(SceneTime>Now || SceneTime<Earliest)
    {
        // With a validated receipt, saturate small projection errors at the
        // history boundary. Never sample outside it or widen the 50 ms budget.
        if(!FMath::IsFinite(Receipt) || Receipt<Earliest || Receipt>Now ||
            SceneTime>Now+1./30. || SceneTime<Earliest-1./15.)return Estimate;
        SceneTime=FMath::Clamp(SceneTime,Earliest,Now);
    }
    // A long ping sample may overstate the delay. Reduce it only as far
    // as the server's receipt of this validated move permits. The allowance
    // for additional rewind stays unchanged.
    const double Latest=FMath::Max(Estimate+.05,Receipt);
    return FMath::Clamp(SceneTime,Estimate-.05,Latest);
}
double ERShotTrace::BulletTime(const AERCharacter* Shooter, bool UseSceneTime)
{
    const double Now=Shooter->GetWorld()->GetTimeSeconds();
    if(!Shooter->HasAuthority())return Now;
    const auto* Movement=Cast<UERMovement>(Shooter->GetCharacterMovement());
    const auto* View=Movement ? Movement->ShotView():nullptr;
    if(Shooter->IsLocallyControlled())return View ? View->Time:Now;
    const auto* State=Shooter->GetPlayerState();
    const double Ping=State ? State->GetPingInMilliseconds():0;
    const double Receipt=View ? View->Time:(Movement ? Movement->LastAcceptedMoveServerTime:-1.);
    const double Age=Receipt>=0 ? Now-Receipt:0.;
    // No client wall clock or fixed interpolation bonus. Automatic shots may
    // still use the latest validated view while a slower client sends its next move.
    const double Estimate=Now-RewindSeconds(Ping,Age);
    return View && UseSceneTime ? ResolveTime(Now,Estimate,View->SceneTime,Receipt):Estimate;
}
ERShotTrace::FContext::FContext(UWorld* InWorld,const FCollisionQueryParams& Query,double Time)
    : World(InWorld),ShotTime(Time),WorldQuery(Query)
{
    for(TActorIterator<AERCharacter> It(World);It;++It)
    {
        if(!Query.GetIgnoredSourceObjects().Contains(It->GetUniqueID()) && !It->Health->bDead && It->bNetworkReady)
        {
            auto& Target=Targets.AddDefaulted_GetRef();Target.Character=*It;Target.Posture=Cast<UERPostureMesh>(It->GetMesh());
            Target.Historical=Target.Posture && Time>=0 && Time<World->GetTimeSeconds() &&
                Target.Posture->ShotHistory.Sample(Time,Target.Pose) && Target.Pose.Num()==Target.Posture->Bodies.Num();
        }
        // Movement capsules are broad locomotion volumes, not bullet anatomy.
        WorldQuery.AddIgnoredActor(*It);
    }
}
bool ERShotTrace::Pellet(UWorld* World,FHitResult& Hit,const FVector& Start,const FVector& End,const FCollisionQueryParams& Query,double ShotTime,FContext* Context)
{
    if(!Context || Context->World!=World || Context->ShotTime!=ShotTime)
    {FContext Local(World,Query,ShotTime);return Pellet(World,Hit,Start,End,Query,ShotTime,&Local);}
    bool Found=World->LineTraceSingleByChannel(Hit,Start,End,ECC_GameTraceChannel1,Context->WorldQuery);
    FVector Limit=Found ? Hit.ImpactPoint : End;
    double Nearest=FVector::DistSquared(Start,Limit);
    for(const auto& Target:Context->Targets)
    {
        if(!IsValid(Target.Character) || Target.Character->Health->bDead || !Target.Character->bNetworkReady)continue;
        FHitResult BodyHit;
        auto* Posture=Target.Posture;
        const bool bBodyHit=Posture ? Posture->ShotHistory.TracePose(Posture,BodyHit,Start,Limit,Query,Target.Historical ? &Target.Pose:nullptr,
            ShotTime>=0 ? FERShotHistory::EdgeTolerance:0.f):Target.Character->GetMesh()->LineTraceComponent(BodyHit,Start,Limit,Query);
        if(bBodyHit &&
            FMath::Square(BodyHit.Distance)<Nearest)
        {
            // A forgiving edge must also be visible at its actual surface point.
            FHitResult SurfaceCover;
            if(ShotTime>=0 && World->LineTraceSingleByChannel(SurfaceCover,Start,BodyHit.ImpactPoint,ECC_GameTraceChannel1,Context->WorldQuery))continue;
            Limit=Start+(Limit-Start)*BodyHit.Time;
            Hit=BodyHit;Found=true;Nearest=FVector::DistSquared(Start,Limit);
        }
    }
    return Found;
}

bool ERShotTrace::Melee(UWorld* World,FHitResult& Hit,const FVector& Start,const FVector& End,const FCollisionQueryParams& Query)
{
    FContext Context(World,Query,-1);
    // Bound the extra anatomy queries to nearby players. Allow a full body
    // length beyond the reach for prone limbs and network smoothing.
    const double Range=FVector::Distance(Start,End);
    Context.Targets.RemoveAll([&](const FContext::FTarget& Target)
    {
        return FVector::DistSquared(Start,Target.Character->GetActorLocation())>FMath::Square(Range+200.);
    });
    const bool Direct=Pellet(World,Hit,Start,End,Query,-1,&Context);
    if((Direct && Cast<AERCharacter>(Hit.GetActor())) || Context.Targets.IsEmpty())return Direct;

    // Prefer the reticle, then the closest visible body on the inner or outer ring.
    // Keep every sample within reach and stop at any cover under the reticle.
    const double Reach=Direct ? Hit.Distance : Range;
    if(Reach<=UE_KINDA_SMALL_NUMBER)return Direct;
    const FVector Forward=(End-Start).GetSafeNormal();
    FVector Right,Up;
    Forward.FindBestAxisVectors(Right,Up);
    for(int32 Ring=1;Ring<=2;++Ring)
    {
        const double Radius=FMath::Tan(FMath::DegreesToRadians(4.*Ring));
        const int32 Count=8*Ring;
        bool Found=false;
        for(int32 Index=0;Index<Count;++Index)
        {
            const double Angle=2.*UE_PI*Index/Count;
            const FVector Direction=(Forward+Radius*(Right*FMath::Cos(Angle)+Up*FMath::Sin(Angle))).GetSafeNormal();
            FHitResult Candidate;
            if(Pellet(World,Candidate,Start,Start+Direction*Reach,Query,-1,&Context) &&
                Cast<AERCharacter>(Candidate.GetActor()) && (!Found || Candidate.Distance<Hit.Distance))
            {
                Hit=Candidate;
                Found=true;
            }
        }
        if(Found)return true;
    }
    return Direct;
}
