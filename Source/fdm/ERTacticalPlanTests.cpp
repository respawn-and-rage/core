#include "ERCellSupport.h"
#include "ERLadder.h"
#include "ERCharacter.h"
#include "ERMovement.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "ERMapPlayability.h"
#include "ERProceduralMap.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Algo/Reverse.h"
// Top-down drawing data for one built layout: boxes, walls, interiors, routes, starts.
static FString AlleyLayoutDrawing(const FERProceduralLayout& L)
{
    auto V=[](FVector P){return FString::Printf(TEXT("[%.0f,%.0f,%.0f]"),P.X,P.Y,P.Z);};
    auto List=[](const TArray<FString>& Items){return TEXT("[")+FString::Join(Items,TEXT(","))+TEXT("]");};
    TArray<FString> Fixed,Panels,Interiors,Routes,Streets,Starts,Ladders,Features;
    for(const auto& P:L.FixedPieces)
        Fixed.Add(FString::Printf(TEXT("{\"c\":%s,\"s\":%s,\"yaw\":%.0f,\"m\":%d,\"town\":%d}"),*V(P.Transform.GetLocation()),*V(P.Transform.GetScale3D()*100),
            P.Transform.Rotator().Yaw,int32(P.Material),P.TownConstruction ? 1:0));
    for(const auto& P:L.Panels)
        Panels.Add(FString::Printf(TEXT("{\"o\":%s,\"yaw\":%.0f,\"s\":%s,\"m\":%d,\"holes\":%d}"),*V(P.Transform.GetLocation()),P.Transform.Rotator().Yaw,*V(P.Size),int32(P.Material),P.Holes.Num()));
    for(const auto& I:L.Interiors)
        Interiors.Add(FString::Printf(TEXT("{\"c\":%s,\"yaw\":%.0f,\"half\":[%.0f,%.0f],\"kind\":%d}"),*V(I.Frame.GetLocation()),I.Frame.Rotator().Yaw,I.Half.X,I.Half.Y,int32(I.Kind)));
    auto Paths=[&](const TArray<TArray<FVector>>& From,TArray<FString>& To){for(const auto& Path:From){TArray<FString> Pts;for(const auto& P:Path)Pts.Add(V(P));To.Add(List(Pts));}};
    Paths(L.RoomAccessRoutes,Routes);Paths(L.TownStreetRoutes,Streets);
    for(const auto* Set:{&L.AlphaSpawns,&L.OmegaSpawns})for(const auto& S:*Set)Starts.Add(V(S.GetLocation()));
    for(const auto& Ladder:L.Ladders)Ladders.Add(FString::Printf(TEXT("{\"c\":%s,\"yaw\":%.0f}"),*V(Ladder.Frame.GetLocation()),Ladder.Frame.Rotator().Yaw));
    for(const FName& F:L.FeatureNames)Features.Add(FString::Printf(TEXT("\"%s\""),*F.ToString()));
    return FString::Printf(TEXT("{\"arena\":%s,\"area_m2\":%.0f,\"features\":%s,\"fixed\":%s,\"panels\":%s,\"interiors\":%s,\"routes\":%s,\"streets\":%s,\"starts\":%s,\"ladders\":%s}"),
        *V(L.ArenaSize),ERProcedural::PlayableAreaM2(L),*List(Features),*List(Fixed),*List(Panels),*List(Interiors),*List(Routes),*List(Streets),*List(Starts),*List(Ladders));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERAlleyStreetLayoutTest,"EclipseRecoil.Maps.TacticalPlan.AlleyStreetLayout",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERAlleyStreetLayoutTest::RunTest(const FString&)
{
    auto* Recipe=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys"));
    if(!TestNotNull(TEXT("Alleys template"),Recipe))return false;
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("Street layout collision world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    auto* Map=World->SpawnActor<AERProceduralMap>();
    Map->LayoutConfig.TemplateAsset=Recipe;
    Map->LayoutConfig.ExpectedTeamSize=4;
    Map->LayoutConfig.Seed=308;
    Map->LayoutConfig.bAlleyStreetLayout=true;
    if(TestTrue(TEXT("Street layout builds in the world"),Map->Regenerate()))
    {
        const auto& L=Map->GetLayout();
        TestTrue(TEXT("Starts have physical screening"),ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L));
        TestTrue(TEXT("Spawn pockets and exits have clearance"),ERProcedural::SpawnZonesClearInWorld(World,Map->GetActorTransform(),L));
        TestEqual(TEXT("Two stairs connect the overpass"),L.StairRoutes.Num(),2);
        const double Area=ERProcedural::PlayableAreaM2(L);
        TestTrue(FString::Printf(TEXT("Street layout area within 4v4 budget (%.0f m²)"),Area),FMath::Abs(Area-8000)<=800);
        double Below=0,Above=0;
        for(const auto& Road:L.TownStreetRoutes)
        {
            for(int32 I=0;I<Road.Num();++I)
            {
                const FVector P=Road[I];
                const double Z=ERProcedural::GroundHeight(L,FVector2D(P));
                Below=FMath::Min(Z,Below);
                Above=FMath::Max(Z,Above);
                FHitResult Hit;
                const FVector Ground(P.X,P.Y,Z);
                TestTrue(TEXT("Street sample has support"),World->LineTraceSingleByChannel(Hit,
                    Ground+FVector(0,0,45),Ground-FVector(0,0,8),ECC_Visibility));
                if(I==0)continue;
                const bool Blocked=World->SweepSingleByChannel(Hit,Road[I-1],P,FQuat::Identity,ECC_Pawn,
                    FCollisionShape::MakeCapsule(34,92.5));
                TestTrue(FString::Printf(TEXT("Street segment is clear at %s"),*P.ToCompactString()),
                    !Blocked || Hit.ImpactNormal.Z>.72);
            }
        }
        TestTrue(TEXT("Roads reach the raised and lower terraces"),Above>=150 && Below<=-95);
        if(L.StairRoutes.Num()==2)
        {
            for(const auto& Flight:L.StairRoutes)
            {
                const FVector Inward=(Flight.Last()-Flight[0]).GetSafeNormal2D();
                for(const bool Up:{true,false})
                {
                    const FVector Start=Up ? Flight[0]:Flight.Last();
                    const FVector End=Up ? Flight.Last():Flight[0];
                    const FVector Direction=Up ? Inward:-Inward;
                    auto* Walker=World->SpawnActor<AERCharacter>(Start,Direction.Rotation());
                    if(!TestNotNull(TEXT("Character for the stair test"),Walker))continue;
                    auto* Move=CastChecked<UERMovement>(Walker->GetCharacterMovement());
                    Move->bRunPhysicsWithNoController=true;
                    Move->SetMovementMode(MOVE_Walking);
                    bool Reached=false,Climbed=false;
                    for(int32 I=0;I<210 && !Reached && !Climbed;++I)
                    {
                        Move->MoveAutonomous(0,1.f/60,0,Direction*Move->GetMaxAcceleration());
                        Climbed=Move->MovementMode==MOVE_Custom;
                        const FVector Error=End-Walker->GetActorLocation();
                        Reached=Move->IsMovingOnGround() && FMath::Abs(Error.Z)<22 && (Error|Direction)<25;
                    }
                    TestTrue(Up ? TEXT("Stair ascends at walking speed"):TEXT("Stair descends at walking speed"),Reached && !Climbed);
                    Walker->Destroy();
                }
            }
        }
        FHitResult Hit;
        const FVector Upper(1110,0,320),Lower(1110,0,0);
        const auto FloorAt=[&](FVector Point)
        {
            return World->LineTraceSingleByChannel(Hit,Point+FVector(0,0,25),Point-FVector(0,0,25),ECC_Visibility) &&
                FMath::Abs(Hit.ImpactPoint.Z-Point.Z)<2;
        };
        TestTrue(TEXT("Deck and street have separate floors at the crossing"),FloorAt(Upper) && FloorAt(Lower));
        const FString Directory=FPaths::ProjectSavedDir()/TEXT("Testing/AlleysStreet");
        IFileManager::Get().MakeDirectory(*Directory,true);
        FFileHelper::SaveStringToFile(AlleyLayoutDrawing(L),*(Directory/TEXT("street-layout.json")));
    }
    World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERAlleyGraphLayoutTest,"EclipseRecoil.Maps.TacticalPlan.AlleyGraphLayout",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERAlleyGraphLayoutTest::RunTest(const FString&)
{
    auto* Recipe=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys"));
    if(!TestNotNull(TEXT("Alleys template"),Recipe))return false;
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("Graph layout world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    auto* Map=World->SpawnActor<AERProceduralMap>();
    Map->LayoutConfig.TemplateAsset=Recipe;
    Map->LayoutConfig.ExpectedTeamSize=4;
    Map->LayoutConfig.Seed=308;
    Map->LayoutConfig.bAlleyGraphLayout=true;
    if(TestTrue(TEXT("Graph layout builds in the world"),Map->Regenerate()))
    {
        const auto& L=Map->GetLayout();
        TestTrue(TEXT("Starts and exits validate against collision"),ERProcedural::SpawnZonesClearInWorld(World,Map->GetActorTransform(),L));
        TestTrue(TEXT("Opposing starts are screened"),ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L));
        FBox2D Footprint(ForceInit);
        for(const auto& P:L.FlatGroundQuads)Footprint+=FVector2D(P);
        for(const auto& Piece:L.FixedPieces)
            for(const double X:{-50.,50.})for(const double Y:{-50.,50.})
                Footprint+=FVector2D(Piece.Transform.TransformPosition({X,Y,0}));
        const FVector2D Size=Footprint.GetSize()/100.;
        TestTrue(FString::Printf(TEXT("Compact footprint is near 114 by 135 m (%.1f by %.1f)"),Size.X,Size.Y),
            FMath::Abs(Size.X-114.)<=11.4 && FMath::Abs(Size.Y-135.)<=13.5);
        TestEqual(TEXT("All characterized links become passages"),L.TownStreetRoutes.Num()+L.TownInteriorRoutes.Num(),27);
        TestEqual(TEXT("The covered passage is retained"),L.TownInteriorRoutes.Num(),1);
        TestEqual(TEXT("The staggered junction contributes one crossing"),L.CrossingRoutes.Num(),1);
        for(const auto& Crossing:L.CrossingRoutes)
        {
            TestEqual(TEXT("The staggered junction has two internal turns"),Crossing.Num(),4);
            for(int32 I=1;I<Crossing.Num();++I)
            {
                FHitResult Hit;
                TestFalse(TEXT("Standing capsule clears the junction"),
                    World->SweepSingleByChannel(Hit,Crossing[I-1],Crossing[I],FQuat::Identity,ECC_Pawn,
                        FCollisionShape::MakeCapsule(34,92.5)));
            }
        }

        for(int32 I=0;I<L.RoomAccessRoutes.Num();++I)
        {
            const auto& Way=L.RoomAccessRoutes[I];
            for(int32 J=0;J<Way.Num();++J)
            {
                const FVector P=Way[J];
                FHitResult Hit;
                if(J>0 && FMath::IsNearlyEqual(P.Z,Way[J-1].Z))
                    TestFalse(FString::Printf(TEXT("Level segment on route %d is clear at %s"),I,*P.ToCompactString()),
                        World->SweepSingleByChannel(Hit,Way[J-1],P,FQuat::Identity,ECC_Pawn,
                            FCollisionShape::MakeCapsule(34,92.5)));
                const FVector Floor=P-FVector(0,0,100);
                const bool Supported=World->LineTraceSingleByChannel(Hit,Floor+FVector(0,0,5),Floor-FVector(0,0,5),ECC_Visibility);
                TestTrue(FString::Printf(TEXT("Route %d has physical support at %s"),I,*P.ToCompactString()),Supported);
            }
        }
        TestEqual(TEXT("Only roofed passages retain stairs"),L.StairRoutes.Num(),2);
        TArray<TArray<FVector>> Traversals=L.StairRoutes;
        for(const auto& Way : L.TownStreetRoutes)
            for(int32 I=1;I<Way.Num();++I)
            {
                const FVector Delta=Way[I]-Way[I-1];
                if(FMath::Abs(Delta.Z)<1. || Delta.Size2D()<200.)continue;
                const FVector Along=Delta.GetSafeNormal2D()*95.;
                Traversals.Add({Way[I-1]-Along,Way[I]+Along});
            }
        TestEqual(TEXT("Each of the 25 remaining links has a road ramp"),Traversals.Num()-L.StairRoutes.Num(),25);
        for(int32 I=0;I<Traversals.Num();++I)
        {
            const auto& Flight=Traversals[I];
            const FVector Along=(Flight.Last()-Flight[0]).GetSafeNormal2D();
            for(const bool Forward:{true,false})
            {
                const FVector Direction=Forward ? Along:-Along;
                const FVector End=Forward ? Flight.Last():Flight[0];
                const FVector Start=Forward ? Flight[0]:Flight.Last();
                auto* Walker=World->SpawnActor<AERCharacter>(Start,Direction.Rotation());
                if(!TestNotNull(TEXT("Character for flight test"),Walker))continue;
                auto* Move=CastChecked<UERMovement>(Walker->GetCharacterMovement());
                Move->bRunPhysicsWithNoController=true;
                Move->SetMovementMode(MOVE_Walking);
                bool Reached=false,Climbed=false;
                for(int32 Tick=0;Tick<600 && !Reached && !Climbed;++Tick)
                {
                    Move->MoveAutonomous(0,1.f/60,0,Direction*Move->GetMaxAcceleration());
                    Climbed=Move->MovementMode==MOVE_Custom;
                    const FVector Remaining=End-Walker->GetActorLocation();
                    Reached=Move->IsMovingOnGround() && FMath::Abs(Remaining.Z)<22 && (Remaining|Direction)<25;
                }
                TestTrue(FString::Printf(TEXT("Grade change %d is walkable %s"),I,Forward ? TEXT("forward"):TEXT("backward")),Reached && !Climbed);
                Walker->Destroy();
            }
        }
        const FString Directory=FPaths::ProjectSavedDir()/TEXT("Testing/AlleysGraph");
        IFileManager::Get().MakeDirectory(*Directory,true);
        FFileHelper::SaveStringToFile(AlleyLayoutDrawing(L),*(Directory/TEXT("blockout-world.json")));
    }
    World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERDistrictRuntimeTest,"EclipseRecoil.Maps.TacticalPlan.DistrictRuntime",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERDistrictRuntimeTest::RunTest(const FString&)
{
    auto* Recipe=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys"));
    if(!TestNotNull(TEXT("Alleys template"),Recipe))return false;
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    auto* Map=World->SpawnActor<AERProceduralMap>();
    Map->LayoutConfig.TemplateAsset=Recipe;
    for(int32 Team=2;Team<=8;++Team)
    {
        Map->LayoutConfig.ExpectedTeamSize=Team;
        TSet<int32> Areas;
        for(int32 Sample=0;Sample<24;++Sample)
        {
            FERProceduralConfig Study=Map->LayoutConfig;
            Study.Seed=Sample%2 ? -Sample:Sample;
            FERProceduralLayout Candidate;
            if(!TestTrue(FString::Printf(TEXT("District team %d seed %d"),Team,Study.Seed),
                ERProcedural::Build(Study,FERBlockRoomConfig(),Candidate)))continue;
            const double Area=ERProcedural::PlayableAreaM2(Candidate);
            Areas.Add(FMath::RoundToInt32(Area));
            TestTrue(TEXT("Seed respects area budget"),FMath::Abs(Area-Team*1300.)<=Team*130.);
            const double Side=Candidate.FeatureNames.Contains(TEXT("SidesSwapped")) ? -1.:1.;
            TestTrue(TEXT("Classic bases are staggered across Mid"),
                Candidate.SpawnZones.Num()==2 && Side*Candidate.SpawnZones[0].Center.X>=600 &&
                Candidate.SpawnZones[1].Center.X==-Candidate.SpawnZones[0].Center.X);
            TestTrue(TEXT("Both spawn banks"),Candidate.AlphaSpawns.Num()>=Team && Candidate.OmegaSpawns.Num()>=Team);
        }
        TestTrue(TEXT("Different seeds change the footprint"),Areas.Num()>1);
        Map->LayoutConfig.Seed=616;
        if(!TestTrue(FString::Printf(TEXT("Regenerate %dv%d"),Team,Team),Map->Regenerate()))continue;
        const auto& L=Map->GetLayout();
        TestTrue(TEXT("Default district generator"),L.FeatureNames.Contains(TEXT("Alleys.DistrictGraph")));
        TestEqual(TEXT("Paired stair halls"),L.StairRoutes.Num(),Team<6 ? 2:Team<8 ? 4:6);
        const double Target=ERProcedural::TargetAreaM2(Team,Recipe->Archetype);
        TestTrue(TEXT("District area"),FMath::Abs(ERProcedural::PlayableAreaM2(L)-Target)<=Target*.1);
        for(const auto& Flight:L.StairRoutes)
        {
            if(!TestEqual(TEXT("Two flights and landings"),Flight.Num(),36))continue;
            const double Sign=Flight[17].Y>Flight[0].Y ? 1.:-1.;
            const double Across=L.FeatureNames.Contains(TEXT("SidesSwapped")) ? -Sign:Sign;
            FHitResult Barrier;
            const auto Guarded=[&](FVector Start,FVector Travel)
            {
                Start.Z-=20;
                return World->LineTraceSingleByChannel(Barrier,Start,Start+Travel,ECC_Pawn);
            };
            TestTrue(TEXT("U-turn rear guard"),Guarded(Flight[17],{0,120*Sign,0}));
            TestTrue(TEXT("U-turn side guards"),Guarded(Flight[17],{-120*Across,0,0}) &&
                Guarded(Flight[18],{120*Across,0,0}));
            TestTrue(TEXT("Guard over the lower flight"),Guarded(Flight.Last()-FVector(200*Across,0,0),{0,150*Sign,0}));
            TestFalse(TEXT("Metre-wide U-turn"),World->SweepSingleByChannel(Barrier,Flight[17],Flight[18],
                FQuat::Identity,ECC_Pawn,FCollisionShape::MakeCapsule(50,92.5)));
        }
        for(const double Z:{0.,569.})
        {
            FHitResult Hit;
            TestTrue(TEXT("Seed 616 stacked floors"),World->LineTraceSingleByChannel(Hit,{1105,5,Z+20},{1105,5,Z-20},ECC_Visibility));
        }
        TestEqual(TEXT("Paired ramps and sunken courts"),L.GroundRoutes.Num(),4);
        for(int32 I=2;I<L.GroundRoutes.Num();++I)
        {
            FHitResult Floor;
            const FVector At=L.GroundRoutes[I].Last();
            TestTrue(TEXT("Pit floor is 2.2 m below Long"),World->LineTraceSingleByChannel(
                Floor,At+FVector(0,0,350),At-FVector(0,0,130),ECC_Visibility) && FMath::Abs(Floor.ImpactPoint.Z+220.)<2.);
        }
        const auto CheckRoute=[&](const TArray<FVector>& Route,bool Closed)
        {
            for(int32 I=0;I<Route.Num()-(Closed ? 0:1);++I)
            {
                FHitResult Hit;
                const FVector A=Route[I],B=Route[(I+1)%Route.Num()];
                const bool Blocked=World->SweepSingleByChannel(Hit,A,B,FQuat::Identity,ECC_Pawn,FCollisionShape::MakeCapsule(34,92.5));
                TestFalse(FString::Printf(TEXT("%dv%d route %s to %s at %s"),Team,Team,*A.ToString(),*B.ToString(),
                    *Hit.ImpactPoint.ToString()),Blocked && (Closed || Hit.ImpactNormal.Z<.72));
            }
        };
        CheckRoute(L.Routes[1],true);
        for(const auto& Path:L.CrossingRoutes)CheckRoute(Path,false);
        for(const auto& Path:L.DistrictRoutes)CheckRoute(Path,false);
        if(!TestEqual(TEXT("Long, Short and tunnel for both sides"),L.DistrictRoutes.Num(),6) ||
           L.GroundRoutes.Num()!=4 || L.StairRoutes.IsEmpty())continue;
        TArray<FVector> Short=L.DistrictRoutes[2];
        Short.Append(L.StairRoutes[0]);
        Short.Append(L.DistrictRoutes[1]);
        TArray<FVector> FromPit=L.GroundRoutes[2];
        Algo::Reverse(FromPit);
        FromPit.Append(L.DistrictRoutes[0].GetData()+2,L.DistrictRoutes[0].Num()-2);
        // Keep the isolated checks and walk both complete approaches from
        // their low entrances to the same elevated court.
        const TArray<FVector>* Tests[]={&L.StairRoutes[0],&L.GroundRoutes[0],&Short,&FromPit};
        for(const auto* It:Tests)
        {
            const auto& Route=*It;
            const FVector Start=Route[0],End=Route.Last(),Direction=(End-Start).GetSafeNormal2D();
            auto* Walker=World->SpawnActor<AERCharacter>(Start,Direction.Rotation());
            if(!TestNotNull(TEXT("District walker"),Walker))continue;
            auto* Move=CastChecked<UERMovement>(Walker->GetCharacterMovement());
            Move->bRunPhysicsWithNoController=true;
            Move->SetMovementMode(MOVE_Walking);
            int32 TargetIndex=1;
            for(int32 Tick=0;Tick<3600 && Route.IsValidIndex(TargetIndex);++Tick)
            {
                const FVector Delta=Route[TargetIndex]-Walker->GetActorLocation();
                if(Delta.Size2D()<25.){++TargetIndex;continue;}
                Move->MoveAutonomous(0,1.f/60,0,Delta.GetSafeNormal2D()*Move->GetMaxAcceleration());
                if(Move->MovementMode==MOVE_Custom)break;
            }
            TestTrue(FString::Printf(TEXT("Walk from %s to %s, ended at %s on the way to point %d"),*Start.ToString(),*End.ToString(),*Walker->GetActorLocation().ToString(),TargetIndex),
                FVector::Dist(End,Walker->GetActorLocation())<45. && Move->IsMovingOnGround());
            Walker->Destroy();
        }
        if(Team==3)
        {
            const auto& Cells=Map->GetCellWorld();
            const auto CheckBreach=[&](FVector Size,FVector LocalNormal)
            {
                const int32 Index=Cells.GetPanels().IndexOfByPredicate([&](const FERCellPanel& Part)
                {
                    return Part.Material==EERBlockMaterial::Brick && Part.Size.Equals(Size,0.01);
                });
                if(!TestTrue(TEXT("Thin brick element is built from damage cells"),Index!=INDEX_NONE))return;
                const auto& Part=Cells.GetPanels()[Index];
                TestTrue(TEXT("Thin brick uses displaced fracture"),Part.bIrregularFracture && !Part.bIndestructible);
                const FVector Center=Part.Transform.TransformPosition(Part.Size*.5);
                const FVector Offset=Part.Transform.TransformVectorNoScale(LocalNormal)*30.;
                TestTrue(TEXT("Intact brick blocks a trace"),World->LineTraceTestByChannel(Center-Offset,Center+Offset,ECC_Visibility));
                TMap<FERCellId,float> Patch;
                for(int32 X=0;X<Part.Dims.X;++X)
                    for(int32 Y=0;Y<Part.Dims.Y;++Y)
                        for(int32 Z=0;Z<Part.Dims.Z;++Z)
                        {
                            const FERCellId Id{Index,X,Y,Z};
                            if(FVector::DistSquared(Cells.GetCellCenter(Id),Center)<FMath::Square(55.))
                                Patch.Add(Id,TNumericLimits<float>::Max());
                        }
                Map->ApplyCellBatch(Patch);
                TestFalse(TEXT("The breach leaves no fixed collision"),World->LineTraceTestByChannel(
                    Center-Offset,Center+Offset,ECC_Visibility));
            };
            CheckBreach({400,100,15},FVector::UpVector);
            CheckBreach({780,40,320},FVector::RightVector);
            const double Edge=L.ArenaSize.Y*.5;
            for(const double Sign:{1.,-1.})
            {
                const double Start=FMath::Abs(L.SpawnZones[0].Center.Y);
                FHitResult Boundary;
                TestTrue(TEXT("Outer buildings close the base, without a rectangular rim"),
                    World->LineTraceSingleByChannel(Boundary,{0,Start*Sign,1000},{0,Edge*Sign,1000},ECC_Visibility) &&
                    FMath::Abs(Boundary.ImpactPoint.Y)<Edge-500);
            }
        }
    }
    World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    return !HasAnyErrors();
}
#endif
