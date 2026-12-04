#include "ERRecon.h"
#include "ERProceduralMap.h"
#include "Components/DecalComponent.h"
#include "Components/PrimitiveComponent.h"
#include "EngineUtils.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Kismet/KismetMathLibrary.h"

void AERReconDirector::DecorateBases()
{
    for(UDecalComponent* Mark:Graffiti) if(IsValid(Mark)) Mark->DestroyComponent();
    Graffiti.Reset(); GraffitiEpoch=Frame.Epoch;
    FVector Starts[2]; bool Found[2]={false,false};
    FVector Size(Frame.Span*.7,Frame.Span*.7,0), Center=Frame.Center;
    int32 Seed=17413;
    if(TActorIterator<AERProceduralMap> It(GetWorld());It)
    {
        const auto& L=It->GetLayout(); Size=L.ArenaSize; Center=It->GetActorLocation();
        Seed=It->LayoutConfig.Seed;
        for(int32 T=0;T<2;++T)
        {
            const auto& Points=T ? L.OmegaSpawns : L.AlphaSpawns;
            if(!Points.IsEmpty()) { Starts[T]=It->GetActorTransform().TransformPosition(Points[0].GetLocation()); Found[T]=true; }
        }
    }
    else for(TActorIterator<AERTeamPlayerStart> StartIt(GetWorld());StartIt;++StartIt)
    {
        const int32 T=StartIt->Team==EERTeam::Omega ? 1 : 0;
        if(StartIt->Team!=EERTeam::None && !Found[T]) { Starts[T]=StartIt->GetActorLocation(); Found[T]=true; }
    }
    if(!Found[0] || !Found[1]) return;
    FVector Axis=Starts[1]-Starts[0]; Axis.Z=0;
    const double Length=Axis.Size(); if(Length<100) return; Axis/=Length;
    FRandomStream Random(Seed ^ 0x47af);
    auto Query=SightQuery(); TArray<FVector> Positions;
    const auto AddMark = [&](UMaterialInterface* Material, const FVector& Point, const FVector& Normal,
                             double HalfHeight, double MarkHalfWidth)
    {
        auto* Mark=NewObject<UDecalComponent>(this);
        Mark->SetDecalMaterial(Material);
        Mark->DecalSize=FVector(4,HalfHeight,MarkHalfWidth);
        Mark->SetFadeScreenSize(.001f);
        Mark->SetWorldLocation(Point+Normal);
        Mark->SetWorldRotation(UKismetMathLibrary::MakeRotFromXY(-Normal,-FVector::UpVector));
        Mark->RegisterComponent();
        Graffiti.Add(Mark);
    };
    // A sparse 5.5m grid: probability falls toward the unmarked central 30%.
    for(int32 T=0;T<2;++T)
    {
        auto* Material=T ? OmegaGraffiti.Get() : AlphaGraffiti.Get(); if(!Material) continue;
        int32 Count=0;
        for(double X=-Size.X*.5+275; X<Size.X*.5 && Count<36; X+=550)
        for(double Y=-Size.Y*.5+275; Y<Size.Y*.5 && Count<36; Y+=550)
        {
            FVector P=Center+FVector(X,Y,0);
            const double Along=FVector::DotProduct(P-Starts[0],Axis)/Length;
            const double Depth=T ? 1-Along : Along;
            if(Depth>.35 || Depth<-.25 || Random.FRand()>.62f*(1-FMath::Clamp(Depth/ .35,0.,1.))) continue;
            FHitResult Ground;
            // Roofed arenas: start below the eave, never on the hidden ceiling.
            if(!GetWorld()->LineTraceSingleByChannel(Ground,P+FVector(0,0,(Frame.Indoor>0 ? Frame.Indoor-10 : Frame.Top+300)-Center.Z),P-FVector(0,0,600),ECC_Visibility,Query)) continue;
            P.Z=Ground.ImpactPoint.Z+145;
            for(int32 D=0;D<8;++D)
            {
                const FVector Ray=FRotator(0,D*45,0).Vector(); FHitResult Hit;
                if(!GetWorld()->LineTraceSingleByChannel(Hit,P,P+Ray*600,ECC_Visibility,Query) || FMath::Abs(Hit.ImpactNormal.Z)>.12) continue;
                const float Half=Random.FRandRange(48,72);
                const FVector Tangent=FVector::CrossProduct(FVector::UpVector,Hit.ImpactNormal).GetSafeNormal();
                const double HitAlong=FVector::DotProduct(Hit.ImpactPoint-Starts[0],Axis)/Length;
                // Include the whole image footprint in the central exclusion.
                if((T ? 1-HitAlong : HitAlong)+(Half+15)/Length>.35) continue;
                if(Positions.ContainsByPredicate([&](const FVector& V){return FVector::DistSquared(V,Hit.ImpactPoint)<FMath::Square(500.f);})) continue;
                bool Fits=true;
                for(int32 A:{-1,1}) for(int32 B:{-1,1})
                {
                    const FVector Corner=Hit.ImpactPoint+Tangent*Half*A+FVector::UpVector*Half*B;
                    FHitResult Edge;
                    Fits &= GetWorld()->LineTraceSingleByChannel(Edge,Corner+Hit.ImpactNormal*20,Corner-Hit.ImpactNormal*20,ECC_Visibility,Query)
                        && FVector::DotProduct(Edge.ImpactNormal,Hit.ImpactNormal)>.98;
                }
                if(!Fits) continue;
                AddMark(Material,Hit.ImpactPoint,Hit.ImpactNormal,Half,Half);
                Positions.Add(Hit.ImpactPoint); ++Count; break;
            }
        }
        UE_LOG(LogTemp,Display,TEXT("ER_BASE_GRAFFITI team=%d count=%d epoch=%u"),T,Count,Frame.Epoch);
    }
    if (!CentralLogo || !CentralIcon) return;

    constexpr double LogoHalfWidth=95, LogoHalfHeight=LogoHalfWidth*414/1024;
    constexpr double IconHalfSize=28, IconOffset=140, WallHalfWidth=IconOffset+IconHalfSize+7;
    const FVector Midpoint=(Starts[0]+Starts[1])*.5;
    FHitResult Best;
    double BestDistance=MAX_dbl;
    const auto ConsiderWall = [&](const FVector& From, const FVector& To, const FBox* Building)
    {
        FHitResult Hit;
        if (!GetWorld()->LineTraceSingleByChannel(Hit,From,To,ECC_Visibility,Query)
            || Hit.bStartPenetrating || FMath::Abs(Hit.ImpactNormal.Z)>.05
            || !Hit.GetComponent() || !Hit.GetComponent()->IsVisible()
            || (Building && !Building->IsInsideOrOn(Hit.ImpactPoint))) return;

        const FVector Across=FVector::CrossProduct(FVector::UpVector,Hit.ImpactNormal).GetSafeNormal();
        const double Depth=FMath::Abs(FVector::DotProduct(Hit.ImpactPoint-Midpoint,Axis));
        if (Depth+WallHalfWidth*FMath::Abs(FVector::DotProduct(Across,Axis))+15>Length*.15) return;
        const double Distance=FVector::DistSquared2D(Building ? Building->GetCenter() : Midpoint,Hit.ImpactPoint);
        if (Distance>=BestDistance) return;

        // Sample the whole group and its viewing space, including the gaps next to the logo.
        for (int32 Column=-6; Column<=6; ++Column)
        for (int32 Row=-2; Row<=2; ++Row)
        {
            const FVector Point=Hit.ImpactPoint+Across*(Column*WallHalfWidth/6)
                +FVector::UpVector*(Row*(LogoHalfHeight+8)/2);
            FHitResult Sample;
            if (!GetWorld()->LineTraceSingleByChannel(Sample,Point+Hit.ImpactNormal*180,
                    Point-Hit.ImpactNormal*5,ECC_Visibility,Query)
                || Sample.bStartPenetrating || Sample.GetActor()!=Hit.GetActor()
                || FVector::DotProduct(Sample.ImpactNormal,Hit.ImpactNormal)<.99
                || FVector::DistSquared(Sample.ImpactPoint,Point)>FMath::Square(2.0)) return;
        }
        Best=Hit;
        BestDistance=Distance;
    };

    // Prefer the main building, including villas offset towards the shore.
    if (TActorIterator<AERProceduralMap> It(GetWorld()); It)
    {
        const auto& Layout=It->GetLayout();
        if (Layout.CentralBuildingSize.Z>0)
        {
            const FVector Base=It->GetActorTransform().TransformPosition(Layout.CentralBuildingCenter);
            const FVector Half=Layout.CentralBuildingSize*.5;
            const FBox Building(Base-FVector(Half.X+25,Half.Y+25,5),
                Base+FVector(Half.X+25,Half.Y+25,Layout.CentralBuildingSize.Z));
            for (double Height : {175., 445.})
            for (int32 Side=0; Side<4; ++Side)
            {
                const FVector Out=FRotator(0,Side*90,0).Vector();
                const FVector Across=FVector::CrossProduct(FVector::UpVector,Out);
                const double Reach=FMath::Abs(FVector::DotProduct(Half,Out));
                const double Width=FMath::Abs(FVector::DotProduct(Half,Across));
                for (int32 Slot=-4; Slot<=4; ++Slot)
                {
                    const FVector P=Base+FVector(0,0,Height)+Across*(Width*Slot/5);
                    ConsiderWall(P+Out*(Reach+240),P,&Building);
                }
            }
        }
    }

    if (!Best.bBlockingHit)
    {
        // Other maps can use a continuous wall near the midpoint of the two bases.
        for (int32 X=-4; X<=4; ++X)
        for (int32 Y=-4; Y<=4; ++Y)
        {
            const FVector P(Midpoint.X+X*300,Midpoint.Y+Y*300,Center.Z);
            FHitResult Ground;
            const double Top=Frame.Indoor>0 ? Frame.Indoor-10 : Frame.Top+300;
            if (!GetWorld()->LineTraceSingleByChannel(Ground,FVector(P.X,P.Y,Top),
                    P-FVector(0,0,600),ECC_Visibility,Query) || Ground.ImpactNormal.Z<.7) continue;
            const FVector Eye=Ground.ImpactPoint+FVector(0,0,165);
            for (int32 Dir=0; Dir<8; ++Dir)
                ConsiderWall(Eye,Eye+FRotator(0,Dir*45,0).Vector()*450,nullptr);
        }
    }

    if (!Best.bBlockingHit) return;
    const FVector Normal=Best.ImpactNormal;
    const FVector Across=FVector::CrossProduct(FVector::UpVector,Normal).GetSafeNormal();
    AddMark(CentralLogo,Best.ImpactPoint,Normal,LogoHalfHeight,LogoHalfWidth);
    for (double Side : {-1.,1.})
        AddMark(CentralIcon,Best.ImpactPoint+Across*(Side*IconOffset),Normal,IconHalfSize,IconHalfSize);
    UE_LOG(LogTemp,Display,TEXT("ER_CENTRAL_BRANDING logo=1 icons=2 epoch=%u position=%s"),
        Frame.Epoch,*Best.ImpactPoint.ToCompactString());

}

void AERReconDirector::TickGraffitiGallery()
{
#if !UE_BUILD_SHIPPING
    if(!FParse::Param(FCommandLine::Get(),TEXT("ERGraffitiGallery")) || !HasAuthority()) return;
    auto* PC=GetWorld()->GetFirstPlayerController(); auto* Base=Teams[0].Base.Get();
    if(!PC || !Base || GetWorld()->GetTimeSeconds()<8) return;
    if(GraffitiGalleryStart<0)
    {
        GraffitiGalleryStart=GetWorld()->GetTimeSeconds();
        GraffitiCamera=GetWorld()->SpawnActor<ACameraActor>();
        GraffitiCamera->GetCameraComponent()->SetFieldOfView(60);
        const FVector Focus=Base->GetActorLocation()+FVector(0,0,25);
        GraffitiCamera->SetActorLocation(Focus+Base->GetActorRotation().RotateVector(FVector(115,125,105)));
        GraffitiCamera->SetActorRotation((Focus-GraffitiCamera->GetActorLocation()).Rotation()); PC->SetViewTarget(GraffitiCamera);
        Base->LaunchAt=GetWorld()->GetGameState()->GetServerWorldTimeSeconds()+2;
    }
    const double Age=GetWorld()->GetTimeSeconds()-GraffitiGalleryStart;
    const double Times[]={1.5,3.6,4.1,6.5,7,9,11};
    if(GraffitiGalleryStep>=7 || Age<Times[GraffitiGalleryStep]) return;
    if(GraffitiGalleryStep<4)
    {
        FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir()/FString::Printf(TEXT("Testing/GraffitiCase%d.png"),GraffitiGalleryStep),false,false);
        UE_LOG(LogTemp,Display,TEXT("ER_GRAFFITI_CASE_CAPTURE step=%d roll=%.1f"),GraffitiGalleryStep,Base->Lid->GetRelativeRotation().Roll);
    }
    else if(GraffitiGalleryStep==4)
    {
        const bool bCentral=FParse::Param(FCommandLine::Get(),TEXT("ERCentralBrandingGallery"));
        const auto* Branding=bCentral ? Graffiti.FindByPredicate([this](const auto& Mark)
        {
            return Mark->GetDecalMaterial()==CentralLogo.Get();
        }) : nullptr;
        const auto* Mark=Branding ? Branding->Get() : Graffiti.IsEmpty() ? nullptr : Graffiti[0].Get();
        if(Mark)
        {
            const FVector Focus=Mark->GetComponentLocation();
            GraffitiCamera->GetCameraComponent()->SetFieldOfView(Branding ? 105 : 60);
            GraffitiCamera->SetActorLocation(Focus-Mark->GetForwardVector()*(Branding ? 165 : 300));
            GraffitiCamera->SetActorRotation((Focus-GraffitiCamera->GetActorLocation()).Rotation());
        }
    }
    else if(GraffitiGalleryStep==5) FScreenshotRequest::RequestScreenshot(
        FPaths::ProjectSavedDir()/(FParse::Param(FCommandLine::Get(),TEXT("ERCentralBrandingGallery"))
            ? TEXT("Testing/GraffitiCentral.png") : TEXT("Testing/GraffitiWall.png")),false,false);
    else
    {
        UE_LOG(LogTemp,Display,TEXT("ER_GRAFFITI_GALLERY_PASS marks=%d"),Graffiti.Num());
        FPlatformMisc::RequestExitWithStatus(false,Graffiti.IsEmpty()?1:0);
    }
    ++GraffitiGalleryStep;
#endif
}
