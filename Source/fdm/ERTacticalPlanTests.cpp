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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERAlleyGalleriaTest,"EclipseRecoil.Maps.TacticalPlan.AlleyGalleria",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERAlleyGalleriaTest::RunTest(const FString&)
{
    auto* Recipe=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys"));
    if(!TestNotNull(TEXT("Alleys template"),Recipe))return false;
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("Galleria layout world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    auto* Map=World->SpawnActor<AERProceduralMap>();
    Map->LayoutConfig.TemplateAsset=Recipe;
    Map->LayoutConfig.ExpectedTeamSize=3;
    Map->LayoutConfig.bAlleyGalleria=true;
    if(TestTrue(TEXT("Galleria builds with accepted spawn collision"),Map->Regenerate()))
    {
        const auto& L=Map->GetLayout();
        TestTrue(TEXT("Galleria is the active layout"),L.FeatureNames.Contains(TEXT("Alleys.SurfaceGalleria")));
        for(const double Height : {0.,569.})
        {
            FHitResult Hit;
            TestTrue(TEXT("Separate supported crossing floor"),
                World->LineTraceSingleByChannel(Hit,FVector(0,0,Height+15),FVector(0,0,Height-15),ECC_Visibility)
                && FMath::Abs(Hit.ImpactPoint.Z-Height)<3);
        }
        for(const double Sign : {-1.,1.})
        {
            FHitResult Hit;
            TestTrue(TEXT("Standing pawn is blocked at the outside edge of each terminal court"),
                World->SweepSingleByChannel(Hit,FVector(1000*Sign,5160*Sign,459),
                    FVector(1000*Sign,5500*Sign,459),FQuat::Identity,ECC_Pawn,
                    FCollisionShape::MakeCapsule(34,92.5)));
            // The outside walls must still block a pawn well above the
            // tallest crate in the court.
            for(const auto& End : {FVector(1000,5400,850),FVector(2100,4800,850),FVector(-100,4800,850)})
            {
                const FVector Start(1000,4800,850);
                TestTrue(TEXT("Terminal court blocks elevated escape"),World->SweepSingleByChannel(
                    Hit,Start*FVector(Sign,Sign,1),End*FVector(Sign,Sign,1),FQuat::Identity,ECC_Pawn,
                    FCollisionShape::MakeCapsule(34,92.5)));
            }
            const FVector PlazaEye(425*Sign,0,729),StreetEye(1600*Sign,0,340);
            TestFalse(TEXT("The low parapet allows a view down to the street"),
                World->LineTraceSingleByChannel(Hit,PlazaEye,StreetEye,ECC_Visibility));
            TestFalse(TEXT("The street has a view back to the plaza edge"),
                World->LineTraceSingleByChannel(Hit,StreetEye,PlazaEye,ECC_Visibility));
            TestTrue(TEXT("Standing pawn is blocked before walking off the plaza"),
                World->SweepSingleByChannel(Hit,FVector(440*Sign,0,669),
                    FVector(650*Sign,0,669),FQuat::Identity,ECC_Pawn,
                    FCollisionShape::MakeCapsule(34,92.5)));
        }
        TestEqual(TEXT("Both market galleries have interior routes"),L.TownInteriorRoutes.Num(),2);
        TArray<TArray<FVector>> Walks=L.TownInteriorRoutes;
        int32 Terraces=0,Markets=0;
        for(const auto& Route:L.TownStreetRoutes)
            if(Route.Num()>1 && FMath::IsNearlyEqual(Route[0].Z,669.,.1))
            {
                Walks.Add(Route);
                ++Terraces;
            }
            else if(Route.Num()==4 && FMath::IsNearlyEqual(Route[0].Z,320.,.1))
            {
                Walks.Add(Route);
                ++Markets;
            }
        TestEqual(TEXT("Both mirrored pairs of market routes are registered"),Markets,4);
        TestEqual(TEXT("Both terrace access routes are registered"),Terraces,2);
        TestFalse(TEXT("No permanent timber collision remains"),L.FixedPieces.ContainsByPredicate(
            [](const FERLayoutFixedPiece& Piece){return Piece.Material==EERBlockMaterial::Wood;}));
        for(const double Sign:{-1.,1.})
        {
            FHitResult Cover;
            FERCellId CoverCell;
            TestTrue(TEXT("Tall wooden cover blocks standing eye height"),
                World->LineTraceSingleByChannel(Cover,{300*Sign,4600*Sign,549},
                    {300*Sign,4810*Sign,549},ECC_Visibility) &&
                Map->ResolveCell(Cover,CoverCell) &&
                Map->GetCellWorld().GetPanels()[CoverCell.Panel].Material==EERBlockMaterial::Wood);
            Walks.Add({FVector(-660*Sign,1190*Sign,765),FVector(-660*Sign,1880*Sign,870)});
            Walks.Add({FVector(-300*Sign,335*Sign,669),FVector(-300*Sign,1150*Sign,765)});
        }
        Walks.Add({FVector(0,2350,459),FVector(0,-2350,459)});
        Walks.Add({FVector(-2200,0,320),FVector(-515,90,100),FVector(-245,-90,100),
            FVector(245,90,100),FVector(515,-90,100),FVector(2200,0,320)});
        const auto CheckWalk=[&](const TArray<FVector>& Walk,bool BothDirections=true)
        {
            for(const bool Forward:{true,false})
            {
                if(!Forward && !BothDirections)continue;
                const FVector Start=Forward ? Walk[0]:Walk.Last();
                const FVector End=Forward ? Walk.Last():Walk[0];
                const FVector Direction=(End-Start).GetSafeNormal2D();
                auto* Walker=World->SpawnActor<AERCharacter>(Start,Direction.Rotation());
                if(!TestNotNull(TEXT("Character for Galleria traversal"),Walker))continue;
                auto* Move=CastChecked<UERMovement>(Walker->GetCharacterMovement());
                Move->bRunPhysicsWithNoController=true;
                Move->SetMovementMode(MOVE_Walking);
                int32 Target=Forward ? 1:Walk.Num()-2;
                bool Reached=false;
                for(int32 Tick=0;Tick<1250 && !Reached;++Tick)
                {
                    const FVector Delta=Walk[Target]-Walker->GetActorLocation();
                    Move->MoveAutonomous(0,1.f/60,0,Delta.GetSafeNormal2D()*Move->GetMaxAcceleration());
                    if(Move->MovementMode==MOVE_Custom)
                    {
                        if(Walk[0].Z!=669. && Walk[0].Z!=765.)break;
                        continue;
                    }
                    if(FVector::Dist2D(Walk[Target],Walker->GetActorLocation())<20.)
                    {
                        Target+=Forward ? 1:-1;
                        Reached=!Walk.IsValidIndex(Target);
                        if(Reached)break;
                    }
                }
                Reached=Reached && Move->IsMovingOnGround() && FMath::Abs(Walker->GetActorLocation().Z-End.Z)<22.;
                TestTrue(FString::Printf(TEXT("Walk between %s and %s"),*Start.ToCompactString(),*End.ToCompactString()),Reached);
                Walker->Destroy();
            }
        };
        for(const auto& Walk:Walks)CheckWalk(Walk,Walk[0].Z!=765.);
        FHitResult GapHit;
        TestTrue(TEXT("The void beside the central balcony has a solid cap"),
            World->LineTraceSingleByChannel(GapHit,{650,600,800},{650,600,500},ECC_Visibility));
        for(const double Sign:{1.,-1.})
        {
            TestTrue(TEXT("Stone closes the upper road end just below the surface"),
                L.FixedPieces.ContainsByPredicate([&](const FERLayoutFixedPiece& Piece)
                {
                    if(Piece.Material!=EERBlockMaterial::Stone)return false;
                    return Piece.Transform.InverseTransformPosition({150*Sign,951*Sign,560}).GetAbsMax()<50.;
                }));
            TestTrue(TEXT("Permanent stone supports the side of the deck"),
                L.FixedPieces.ContainsByPredicate([&](const FERLayoutFixedPiece& Piece)
                {
                    if(Piece.Material!=EERBlockMaterial::Stone)return false;
                    const FVector Local=Piece.Transform.InverseTransformPosition({0,650*Sign,553});
                    return Local.GetAbsMax()<50.;
                }));
        }
        const auto& Panels=Map->GetCellWorld().GetPanels();
        const int32 Deck=Panels.IndexOfByPredicate([](const FERCellPanel& Panel)
        {
            return Panel.Material==EERBlockMaterial::Brick && Panel.Bounds.IsInside(FVector(12,12,555));
        });
        if(TestTrue(TEXT("A brick panel spans the street"),Deck!=INDEX_NONE))
        {
            TestEqual(TEXT("Deck layer count"),Panels[Deck].Dims.Z,Panels[Deck].bIrregularFracture ? 2:3);
            auto* Mode=IConsoleManager::Get().FindConsoleVariable(TEXT("rr.AlleysIrregular"));
            const int32 Original=Mode->GetInt();
            for(int32 Variant=0;Variant<=2;++Variant)
            {
                Mode->Set(Variant,ECVF_SetByCode);
                for(int32 Trial=0;Trial<6;++Trial)
                {
                    const double Start=FPlatformTime::Seconds();
                    if(!TestTrue(TEXT("Comparison layout builds"),Map->Regenerate()))break;
                    const double BuildMs=(FPlatformTime::Seconds()-Start)*1000.;
                    const auto& Cells=Map->GetCellWorld();
                    const auto& Panel=Cells.GetPanels()[Deck];
                    TestEqual(TEXT("Requested fracture mode"),Panel.bIrregularFracture,Variant!=0);
                    TestEqual(TEXT("Voronoi selection"),Panel.bVoronoi,Variant==2);
                    for(const auto& Part:Cells.GetPanels())
                        if(!Part.bIndestructible)
                            TestEqual(TEXT("Every breakable panel uses the selected grid"),Part.bIrregularFracture,Variant!=0);
                    int64 BrickCount=0;
                    for(const auto& Part:Cells.GetPanels())
                        if(Part.Material==EERBlockMaterial::Brick && Part.Bounds.Max.Z<=569.01)BrickCount+=int64(Part.Dims.X)*Part.Dims.Y*Part.Dims.Z;
                    TMap<FERCellId,float> Damage;
                    for(int32 X=0;X<Panel.Dims.X;++X)
                        for(int32 Y=0;Y<Panel.Dims.Y;++Y)
                            for(int32 Z=0;Z<Panel.Dims.Z;++Z)
                            {
                                const FERCellId Id{Deck,X,Y,Z};
                                if(Cells.GetCellCenter(Id).Size2D()<30.)Damage.Add(Id,TNumericLimits<float>::Max());
                            }
                    Map->ApplyCellBatch(Damage);
                    TestTrue(TEXT("Fracture mesh and collision agree"),Map->ValidateCells());
                    UE_LOG(LogTemp,Display,TEXT("ER_FRACTURE_SAMPLE mode=%d trial=%d bricks=%lld build_ms=%.3f update_ms=%.3f mesh_ms=%.3f collision_ms=%.3f"),
                        Variant,Trial,static_cast<long long>(BrickCount),BuildMs,Map->LastUpdateMs,
                        Map->UpdateProfile.MeshMs,Map->UpdateProfile.CollisionMs);
                    bool OffGrid=false;
                    for(const double Height:{556.,561.,566.})
                    {
                        FHitResult Edge;
                        if(!TestTrue(TEXT("Fracture edge has collision"),World->LineTraceSingleByChannel(
                            Edge,{0,2,Height},{100,2,Height},ECC_Visibility)))continue;
                        if(Panel.bVoronoi)
                        {
                            FERCellId Contact;
                            if(TestTrue(TEXT("Resolve Voronoi collision"),Map->ResolveCell(Edge,Contact)))
                            {
                                const FVector Surface=Map->GetActorTransform().InverseTransformPosition(Edge.ImpactPoint);
                                const double SolidDistance=FVector::Dist(Surface,Cells.GetCellCenter(Contact));
                                double EmptyDistance=TNumericLimits<double>::Max();
                                for(const auto& Pair:Damage)
                                    EmptyDistance=FMath::Min(EmptyDistance,FVector::Dist(Surface,Cells.GetCellCenter(Pair.Key)));
                                TestTrue(TEXT("Collision lies on the bisector of the surviving and removed sites"),
                                    FMath::Abs(SolidDistance-EmptyDistance)<.01);
                            }
                        }
                        const double GridX=Panel.Transform.InverseTransformPosition(Edge.ImpactPoint).X/Panel.Cell.X;
                        OffGrid|=FMath::Abs(GridX-FMath::RoundToDouble(GridX))>.005;
                    }
                    TestEqual(TEXT("Only irregular collision departs from the grid"),OffGrid,Variant!=0);
                    TestFalse(TEXT("All modes open the requested hole"),
                        World->LineTraceTestByChannel({12,12,600},{12,12,420},ECC_Visibility));
                    if(Variant==1 && Trial==5)
                    {
                        // A missing 15 cm patch over the stone abutment must be
                        // walkable in both directions, including the exposed lip.
                        TMap<FERCellId,float> Patch;
                        for(int32 I=0;I<Cells.GetPanels().Num();++I)
                        {
                            const auto& Part=Cells.GetPanels()[I];
                            if(Part.Material!=EERBlockMaterial::Brick || Part.Bounds.Max.Z>570.)continue;
                            for(int32 X=0;X<Part.Dims.X;++X)
                                for(int32 Y=0;Y<Part.Dims.Y;++Y)
                                    for(int32 Z=0;Z<Part.Dims.Z;++Z)
                                    {
                                        const FERCellId Id{I,X,Y,Z};
                                        if((Cells.GetCellCenter(Id)-FVector(150,620,0)).Size2D()<105.)
                                            Patch.Add(Id,TNumericLimits<float>::Max());
                                    }
                        }
                        Map->ApplyCellBatch(Patch);
                        FHitResult LipFloor;
                        TestTrue(TEXT("Step test starts on exposed stone"),World->LineTraceSingleByChannel(
                            LipFloor,{150,620,690},{150,620,500},ECC_Visibility) &&
                            FMath::Abs(LipFloor.ImpactPoint.Z-554.)<.1);
                        for(int32 Angle=0;Angle<16;++Angle)
                        {
                            const FVector Offset=FVector(190,0,0).RotateAngleAxis(22.5*Angle,FVector::UpVector);
                            CheckWalk({FVector(150,620,654),FVector(150,620,669)+Offset});
                        }
                        FERCellSupport Support;
                        Support.Build(Cells);
                        TArray<TArray<FERCellId>> Loose;
                        Support.Evaluate(Cells,Loose);
                        TestTrue(TEXT("Intact boards and straps are supported"),Loose.IsEmpty());
                        TMap<FERCellId,float> RemoveLeaves;
                        TArray<FVector> Centers,Normals;
                        int32 StrapCells=0;
                        for(int32 I=0;I<Cells.GetPanels().Num();++I)
                        {
                            const auto& Part=Cells.GetPanels()[I];
                            if(Part.Material==EERBlockMaterial::Metal)
                                StrapCells+=Part.Dims.X*Part.Dims.Y*Part.Dims.Z;
                            if(Part.Material!=EERBlockMaterial::Wood || Part.Size.Y<5.)continue;
                            TestTrue(TEXT("Door is breakable and held at the jamb"),!Part.bIndestructible &&
                                Part.bIrregularFracture && Part.bAnchorBottom);
                            Centers.Add(Part.Transform.TransformPosition(Part.Size*.5));
                            Normals.Add(Part.Transform.GetRotation().GetAxisY());
                            for(int32 X=0;X<Part.Dims.X;++X)
                                for(int32 Z=0;Z<Part.Dims.Z;++Z)
                                    RemoveLeaves.Add({I,X,0,Z},TNumericLimits<float>::Max());
                        }
                        TestEqual(TEXT("Four wooden leaves"),Centers.Num(),4);
                        Map->ApplyCellBatch(RemoveLeaves);
                        Support.Evaluate(Cells,Loose);
                        int32 LooseMetal=0;
                        for(const auto& Group:Loose)
                            for(const auto& Id:Group)
                                if(Cells.GetPanels()[Id.Panel].Material==EERBlockMaterial::Metal)++LooseMetal;
                        TestTrue(TEXT("Straps lose support with the leaf"),StrapCells>0 && LooseMetal==StrapCells);
                        for(int32 I=0;I<Centers.Num();++I)
                            TestFalse(TEXT("No invisible door after removal"),World->LineTraceTestByChannel(
                                Centers[I]-Normals[I]*20.,Centers[I]+Normals[I]*20.,ECC_Pawn));
                        const int32 Board=Cells.GetPanels().IndexOfByPredicate([](const FERCellPanel& Part)
                            {return Part.Material==EERBlockMaterial::Wood && Part.Size.Y<5.;});
                        if(!TestTrue(TEXT("Galleria has breakable boards"),Board!=INDEX_NONE))continue;
                        const auto& Wood=Cells.GetPanels()[Board];
                        TestEqual(TEXT("Board keeps physical thickness"),Wood.Dims.Y,1);
                        TestTrue(TEXT("Board pitch near 10 cm"),FMath::Abs(Wood.Cell.X-10.)<1.);
                        const FERCellId Cut{Board,Wood.Dims.X/2,0,Wood.Dims.Z/2};
                        const FVector StartPoint=Map->GetActorTransform().TransformPosition(Cells.GetCellCenter(Cut));
                        const FVector Along=Map->GetActorTransform().TransformVectorNoScale(
                            Wood.Transform.TransformVectorNoScale(FVector::ForwardVector));
                        TMap<FERCellId,float> CutBoard;
                        CutBoard.Add(Cut,TNumericLimits<float>::Max());
                        Map->ApplyCellBatch(CutBoard);
                        FHitResult Side;
                        if(TestTrue(TEXT("Broken board has an exposed edge"),World->LineTraceSingleByChannel(
                            Side,StartPoint,StartPoint+Along*Wood.Cell.X,ECC_Visibility)))
                        {
                            FERCellId Contact;
                            TestTrue(TEXT("Board fracture leaves the regular grid"),FMath::Abs(Side.Distance-Wood.Cell.X*.5)>.001);
                            TestTrue(TEXT("Board edge resolves to adjacent wood"),Map->ResolveCell(Side,Contact) &&
                                Contact==FERCellId{Board,Cut.X+1,0,Cut.Z});
                        }
                        TestTrue(TEXT("Board collision matches rebuilt geometry"),Map->ValidateCells());
                        // Cut through both street-facing parapets and the deck at an
                        // abutment. A fixed duplicate would still block the opening.
                        for(const double Sign:{-1.,1.})
                        {
                            const FVector Top(500*Sign,640*Sign,720);
                            const FVector Bottom(Top.X,Top.Y,500);
                            FHitResult WallHit;
                            FERCellId WallCell;
                            if(!TestTrue(TEXT("Parapet resolves to breakable cells"),
                                World->LineTraceSingleByChannel(WallHit,Top,Bottom,ECC_Visibility) &&
                                Map->ResolveCell(WallHit,WallCell)))continue;
                            const auto& Wall=Cells.GetPanels()[WallCell.Panel];
                            TestTrue(TEXT("Low parapet is displaced brick supported by the deck"),
                                Wall.Material==EERBlockMaterial::Brick && Wall.bIrregularFracture && !Wall.bVoronoi &&
                                !Wall.bAnchorBottom && FMath::Abs(WallHit.ImpactPoint.Z-654.)<.1);
                            TMap<FERCellId,float> Opening;
                            for(int32 I=0;I<Cells.GetPanels().Num();++I)
                            {
                                const auto& Part=Cells.GetPanels()[I];
                                if(Part.Material!=EERBlockMaterial::Brick)continue;
                                for(int32 X=0;X<Part.Dims.X;++X)
                                    for(int32 Y=0;Y<Part.Dims.Y;++Y)
                                        for(int32 Z=0;Z<Part.Dims.Z;++Z)
                                        {
                                            const FERCellId Id{I,X,Y,Z};
                                            if((Cells.GetCellCenter(Id)-Top).Size2D()<55.)
                                                Opening.Add(Id,TNumericLimits<float>::Max());
                                        }
                            }
                            Map->ApplyCellBatch(Opening);
                            FHitResult BaseHit;
                            FERCellId BaseCell;
                            TestTrue(TEXT("Opening exposes fixed stone below the deck"),
                                World->LineTraceSingleByChannel(BaseHit,Top,Bottom,ECC_Visibility) &&
                                FMath::Abs(BaseHit.ImpactPoint.Z-554.)<.1 && !Map->ResolveCell(BaseHit,BaseCell));
                        }
                    }
                }
            }
            Mode->Set(Original,ECVF_SetByCode);
            if(TestTrue(TEXT("Rebuild deck for directional explosion"),Map->Regenerate()))
            {
                FERBlockExplosionProfile Blast;
                Blast.SectorForward=FVector::ForwardVector;
                Blast.SectorMinDot=.57;
                const FVector Origin(0,0,579);
                const auto& Cells=Map->GetCellWorld();
                int32 Front=0,Rear=0;
                AERBlockRoom::ApplyWorldExplosion(World,Origin,Blast);
                const auto& Slab=Cells.GetPanels()[Deck];
                for(int32 X=0;X<Slab.Dims.X;++X)
                    for(int32 Y=0;Y<Slab.Dims.Y;++Y)
                    {
                        const FERCellId Id{Deck,X,Y,Slab.Dims.Z-1};
                        const FVector Offset=Cells.GetCellCenter(Id)-Origin;
                        if(Offset.Size2D()>100. || Cells.IsAlive(Id))continue;
                        if(Offset.X>0)++Front;
                        if(Offset.X<0)++Rear;
                    }
                TestTrue(TEXT("Directional HE profile breaks floor in front"),Front>0);
                TestEqual(TEXT("Directional HE profile leaves rear floor intact"),Rear,0);
            }
        }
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
        for(const double Z:{0.,569.})
        {
            FHitResult Hit;
            TestTrue(TEXT("Seed 616 stacked floors"),World->LineTraceSingleByChannel(Hit,{1105,5,Z+20},{1105,5,Z-20},ECC_Visibility));
        }
        const auto& Patrol=L.Routes[1];
        for(int32 I=0;I<Patrol.Num();++I)
        {
            FHitResult Hit;
            const FVector A=Patrol[I],B=Patrol[(I+1)%Patrol.Num()];
            const bool Blocked=World->SweepSingleByChannel(Hit,A,B,FQuat::Identity,ECC_Pawn,FCollisionShape::MakeCapsule(34,92.5));
            TestFalse(FString::Printf(TEXT("Patrol %s to %s"),*A.ToString(),*B.ToString()),Blocked);
        }
        for(const auto* Paths:{&L.StairRoutes,&L.GroundRoutes})
        {
            if(Paths->IsEmpty())continue;
            const auto& Route=(*Paths)[0];
            const FVector Start=Route[0],End=Route.Last(),Direction=(End-Start).GetSafeNormal2D();
            auto* Walker=World->SpawnActor<AERCharacter>(Start,Direction.Rotation());
            if(!TestNotNull(TEXT("District walker"),Walker))continue;
            auto* Move=CastChecked<UERMovement>(Walker->GetCharacterMovement());
            Move->bRunPhysicsWithNoController=true;
            Move->SetMovementMode(MOVE_Walking);
            int32 TargetIndex=1;
            for(int32 Tick=0;Tick<1000 && Route.IsValidIndex(TargetIndex);++Tick)
            {
                const FVector Delta=Route[TargetIndex]-Walker->GetActorLocation();
                if(Delta.Size2D()<25.){++TargetIndex;continue;}
                Move->MoveAutonomous(0,1.f/60,0,Delta.GetSafeNormal2D()*Move->GetMaxAcceleration());
                if(Move->MovementMode==MOVE_Custom)break;
            }
            TestTrue(FString::Printf(TEXT("Walk from %s to %s, ended at %s"),*Start.ToString(),*End.ToString(),*Walker->GetActorLocation().ToString()),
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
            TestTrue(TEXT("Perimeter still blocks after brick damage"),World->LineTraceTestByChannel(
                {0,Edge-30,1000},{0,Edge+30,1000},ECC_Visibility));
        }
    }
    World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    return !HasAnyErrors();
}
#endif
