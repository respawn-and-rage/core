#include "ERProceduralMap.h"
#include "ERAlleyReference.h"
#include "ERAlleyStreetLayout.h"
#include "ERAlleyGraphLayout.h"
#include "ERMeshCells.h"
#include "EROutdoorBackdrop.h"
#include "ERLadder.h"
#include "ERMapTemplate.h"
#include "ERMapTheme.h"
#include "ERIndustrialFence.h"
#include "ERPanelRender.h"
#include "ERMapPlayability.h"
#include "ERMapSelection.h"
#include "ERShotEffects.h"
#include "NiagaraSystem.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundAttenuation.h"
#include "ERMapMeshComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "HAL/IConsoleManager.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodySetup.h"
#if WITH_EDITOR
#include "StaticMeshCompiler.h"
#endif
#include "ERBotController.h"
#include "EngineUtils.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/ConstructorHelpers.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace ERProcedural { bool BuildGeometry(const FERProceduralConfig&,const FERBlockRoomConfig&,FERProceduralLayout&,const FERCellSettings&); bool BuildTemplate(const FERProceduralConfig&,const FERBlockRoomConfig&,FERProceduralLayout&,const FERCellSettings&); }
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"

static bool BuildLevel(const FERProceduralConfig& C, const FERBlockRoomConfig& B, FERProceduralLayout& Out,bool StairEntrance,bool ReturnEntrance,const FERCellSettings& Cells)
{
    // Bounded, aligned MVP. Reject unsupported dimensions before allocating.
    const FVector S = B.BlockSize;
    if (S != FVector(50,20,25) || !FMath::IsFinite(B.Height) || B.Height < 250 || B.Height > 500 ||
        FMath::Fmod(B.Height,25) != 0 || !FMath::IsFinite(B.ChunkSize) || B.ChunkSize < 100 ||
        C.RoomCount < 6 || C.RoomCount > 10 || C.MinRoomSize < 400 || C.MaxRoomSize > 800 || C.MinRoomSize > C.MaxRoomSize ||
        C.MinRoomSize % 50 || C.MaxRoomSize % 50 || C.CorridorWidth < 150 || C.CorridorWidth > 400 || C.CorridorWidth % 50 ||
        C.BranchLength < 150 || C.BranchLength > 800 || C.BranchLength % 50 || C.DoorWidth < 100 || C.DoorWidth > 200 || C.DoorWidth % 50 ||
        C.DoorHeight < 200 || C.DoorHeight > B.Height - 25 || C.DoorHeight % 25) return false;
    FERProceduralLayout L;
    FRandomStream Random(C.Seed);
    const int32 Columns = (C.RoomCount + 1) / 2;
    const float HalfHall = C.CorridorWidth * .5f;
    const float Near = HalfHall + C.BranchLength;
    L.Corridors.Add({FVector2D(-450,-HalfHall), FVector2D((Columns-1)*1000+450,HalfHall)});
    auto Wall = [&](FVector Start, FVector Direction, float Length, EERBlockMaterial Material)
    {
        return L.Walls.Add({Start, Direction, Length, Material});
    };
    auto Rectangle = [&](const FERLayoutRect& R, EERBlockMaterial M)
    {
        const int32 First = L.Walls.Num();
        // Horizontal sides stop at the inside corners. Vertical returns own them.
        Wall(FVector(R.Min.X,R.Min.Y-10,0), FVector(1,0,0), R.Max.X-R.Min.X, M);
        Wall(FVector(R.Max.X+10,R.Min.Y-20,0), FVector(0,1,0), R.Max.Y-R.Min.Y+40, M);
        Wall(FVector(R.Min.X,R.Max.Y+10,0), FVector(1,0,0), R.Max.X-R.Min.X, M);
        Wall(FVector(R.Min.X-10,R.Min.Y-20,0), FVector(0,1,0), R.Max.Y-R.Min.Y+40, M);
        return First;
    };
    const int32 Hall = Rectangle(L.Corridors[0], EERBlockMaterial::Concrete);
    if(StairEntrance)L.Openings.Add({Hall+3,float(20+(C.CorridorWidth-150)*.5),150,0,B.Height,false});
    if(ReturnEntrance)L.Openings.Add({Hall+2,0,100,0,float(C.DoorHeight),false});
    for (int32 Index = 0; Index < C.RoomCount; ++Index)
    {
        const int32 Col = Index / 2;
        const bool Top = Index % 2 == 0;
        const float X = Col * 1000;
        const float W = Random.RandRange(C.MinRoomSize/50,C.MaxRoomSize/50)*50;
        const float H = Random.RandRange(C.MinRoomSize/50,C.MaxRoomSize/50)*50;
        FERLayoutRect R{FVector2D(X-W*.5f, Top ? Near : -Near-H), FVector2D(X+W*.5f, Top ? Near+H : -Near), Index};
        L.Rooms.Add(R);
        const int32 Choice=(Index+Random.RandRange(0,2))%3;
        const auto Material=static_cast<EERBlockMaterial>(C.AdditionalMaterials ? (Index+uint32(C.Seed)%6)%6 : Choice);
        const int32 First = Rectangle(R, Material);
        const int32 DoorWall = First + (Top ? 0 : 2);
        L.Openings.Add({DoorWall, (W-C.DoorWidth)*.5f, float(C.DoorWidth), 0, float(C.DoorHeight), false});
        // Common hall door coordinates are aligned from its fixed -450cm origin.
        // Width=150 requires an offset25. Split intervals below clip exact jambs.
        L.Openings.Add({Hall+(Top ? 2 : 0), X+450-C.DoorWidth*.5f, float(C.DoorWidth), 0, float(C.DoorHeight), false});
        const int32 WindowColumn = Random.RandRange(1, int32(W/50)-3);
        L.Openings.Add({First+(Top ? 2 : 0), float(WindowColumn*50), 100, 100, 100, true});
        const float Y0 = Top ? HalfHall : -Near, Y1 = Top ? Near : -HalfHall;
        L.Corridors.Add({FVector2D(X-C.DoorWidth*.5f,Y0), FVector2D(X+C.DoorWidth*.5f,Y1)});
        // No end walls: the existing room/hall walls own each doorway. Trim
        // branch sides to touch their outer faces, avoiding corner duplication.
        for (float Side : {-1.f,1.f})
            Wall(FVector(X+Side*(C.DoorWidth*.5f+10),Y0+20,0), FVector(0,1,0), Y1-Y0-40, Material);
        const FVector Center((R.Min.X+R.Max.X)*.5f,(R.Min.Y+R.Max.Y)*.5f,100);
        L.Routes.Add({Center,FVector(X,Top ? Near-50 : -Near+50,100),FVector(X,0,100)});
        if (Index == 0) L.Spawn = Center;
    }
    // Each wall slot carries its openings through the final cell fit.
    const float T=B.BlockSize.Y;
    for (int32 W=0; W<L.Walls.Num(); ++W)
    {
        const auto& D=L.Walls[W];
        const FRotator R=D.Direction.Rotation();
        const FVector Across=R.RotateVector(FVector(0,1,0));
        const int32 First=L.Panels.Num();
        FERCellWorld::AddConstruction(W,D.Material,FTransform(R,D.Start-Across*T*.5f),FVector(D.Length,T,B.Height),Cells,L.Panels);
        for (int32 P=First; P<L.Panels.Num(); ++P)
        {
            L.Panels[P].bAnchorBottom=true;
            for (const auto& O:L.Openings) if (O.Wall==W) L.Panels[P].Holes.Add(FBox2D(FVector2D(O.Along,O.Sill-D.Start.Z),FVector2D(O.Along+O.Width,O.Sill-D.Start.Z+O.Height)));
        }
    }
    if (C.WindowGlass)
        for (const auto& O:L.Openings) if (O.bWindow)
        {
            // One pane per window, resting on its fixed frame.
            const auto& D=L.Walls[O.Wall];
            const FRotator R=D.Direction.Rotation();
            const FVector Across=R.RotateVector(FVector(0,1,0));
            const int32 First=L.Panels.Num();
            FERCellWorld::AddConstruction(100000+O.Wall,EERBlockMaterial::Glass,FTransform(R,D.Start-Across*T*.5f+D.Direction*O.Along+FVector(0,0,O.Sill)),FVector(O.Width,T,O.Height),Cells,L.Panels);
            for (int32 P=First; P<L.Panels.Num(); ++P) L.Panels[P].bAnchorBottom=true;
        }
    Out=MoveTemp(L); return true;
}
int32 ERProcedural::PlanSeed(const FERProceduralConfig& C)
{
    return C.TemplateAsset && C.TemplateAsset->SizingTeamSize>0 ? C.TemplateAsset->CompositionSeed:C.Seed;
}
bool ERProcedural::BuildGeometry(const FERProceduralConfig& C,const FERBlockRoomConfig& B,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    const EERMapArchetype Type=C.TemplateAsset ? C.TemplateAsset->Archetype:EERMapArchetype::LegacyAssembly;
    if(IsUrbanDistrict(Type) || Type==EERMapArchetype::Twbb || Type==EERMapArchetype::Wall)
    {
        const bool Built=Type==EERMapArchetype::Twbb ? BuildTwbb(C,Out,Cells):
            Type==EERMapArchetype::Wall ? BuildWall(C,Out,Cells):BuildUrbanDistrict(C,Out,Cells);
        if(Built && PlanChoice(PlanSeed(C),2,0x53494445u))SwapLayoutSides(Out);
        return Built;
    }
    if(C.TemplateAsset && C.TemplateAsset->Symmetry==EERTemplateSymmetry::Mirror &&
       C.TemplateAsset->Archetype!=EERMapArchetype::LegacyAssembly && C.TemplateAsset->Archetype!=EERMapArchetype::Rocky && C.TemplateAsset->Archetype!=EERMapArchetype::Ruins &&
       (C.TemplateAsset->Archetype!=EERMapArchetype::CentralBuilding || !C.TemplateAsset->CentralBuilding.CircularTerrain))
    {
        TStrongObjectPtr<UERMapTemplate> Canonical(DuplicateObject<UERMapTemplate>(C.TemplateAsset,GetTransientPackage()));
        Canonical->Symmetry=Canonical->Archetype==EERMapArchetype::MiddleEasternAlleys ? EERTemplateSymmetry::None:EERTemplateSymmetry::HalfTurn;
        Canonical->ReflectionBuild=true;
        Canonical->CompositionSeed=C.TemplateAsset->CompositionSeed;Canonical->SizingTeamSize=C.TemplateAsset->SizingTeamSize;Canonical->SizingArena=C.TemplateAsset->SizingArena;
        FERProceduralConfig Paired=C;Paired.TemplateAsset=Canonical.Get();FERProceduralLayout Next;
        if(!BuildGeometry(Paired,B,Next,Cells) || !FoldLayoutToMirror(Next,Cells))return false;
        if(Next.FeatureNames.Contains(TEXT("VillageRiverCorridor")))
        {
            PlanVillageGeography(Next,Canonical->CompositionSeed,1);
            if(Next.VillageWaterCrossings.Num()!=2 || Next.VillageFord.IsEmpty())return false;
        }
        else if(C.ExpectedTeamSize==0 && C.TemplateAsset->Archetype==EERMapArchetype::Village && C.TemplateAsset->Village.Watercourses)
            PlanVillageWatercourses(Next,C.Seed,true);
        Out=MoveTemp(Next);return true;
    }
    if(C.TemplateAsset && C.TemplateAsset->Archetype==EERMapArchetype::Ruins) return BuildRuins(C,Out,Cells);
    if(C.TemplateAsset && C.TemplateAsset->Archetype==EERMapArchetype::UrbanTown)
    {
        if(!BuildUrbanTown(C,B,Out,Cells))return false;
        if(!C.TemplateAsset->ReflectionBuild && PlanChoice(PlanSeed(C),2,0x53494445u))SwapLayoutSides(Out);
        return true;
    }
    if(C.TemplateAsset && C.TemplateAsset->Archetype==EERMapArchetype::Rocky) return BuildRocky(C,B,Out,Cells);
    if(C.TemplateAsset && C.TemplateAsset->Archetype==EERMapArchetype::Village)
    {
        FERProceduralLayout Next;
        if(!BuildVillage(C,B,Next,Cells))return false;
        if(!C.TemplateAsset->ReflectionBuild && Next.FeatureNames.Contains(TEXT("VillageRiverCorridor")))
        {
            PlanVillageGeography(Next,C.TemplateAsset->CompositionSeed,1);
            if(Next.VillageWaterCrossings.Num()!=2 || Next.VillageFord.IsEmpty())return false;
        }
        Out=MoveTemp(Next);return true;
    }
    if(C.TemplateAsset && C.TemplateAsset->Archetype==EERMapArchetype::FireTraining)
    {
        // Bounded deterministic retries; the final attempt is the verified
        // reference layout, so an accepted seed never leaves the arena empty.
        for(int32 Attempt=0;Attempt<ERProcedural::FireTrainingAttempts;++Attempt)
        {
            FERProceduralConfig Try=C;Try.LayoutAttempt=Attempt;
            if(BuildTemplate(Try,B,Out,Cells))return true;
            UE_LOG(LogTemp,Verbose,TEXT("ER_FIRE_TRAINING_RETRY seed=%d attempt=%d"),C.Seed,Attempt);
        }
        UE_LOG(LogTemp,Warning,TEXT("ER_FIRE_TRAINING_REJECT seed=%d"),C.Seed);
        return false;
    }
    if(C.TemplateAsset) return BuildTemplate(C,B,Out,Cells);
    if (C.Floors<1 || C.Floors>3 || (C.Floors>1 && C.BranchLength<250)) return false;
    FERProceduralLayout L;
    const float Stride=B.Height+20;
    for (int32 Level=0;Level<C.Floors;++Level)
    {
        FERProceduralConfig Single=C;Single.Floors=C.Floors;Single.Seed=int32(uint32(C.Seed)+uint32(Level)*7919u);
        FERProceduralLayout Part;if (!BuildLevel(Single,B,Part,Level<C.Floors-1,Level>0,Cells)) return false;
        const float Base=Level*Stride;const int32 WallOffset=L.Walls.Num(),RoomOffset=L.Rooms.Num();
        for (auto R:Part.Rooms){R.Z=Base;R.Level=Level;R.Room+=RoomOffset;L.Rooms.Add(R);}
        for (auto R:Part.Corridors){R.Z=Base;R.Level=Level;L.Corridors.Add(R);}
        for (auto W:Part.Walls){W.Start.Z+=Base;L.Walls.Add(W);}
        for (auto O:Part.Openings){O.Wall+=WallOffset;O.Sill+=Base;L.Openings.Add(O);}
        for (auto Route:Part.Routes){for(auto& P:Route)P.Z+=Base;L.Routes.Add(MoveTemp(Route));}
        // Upper walls rest on their static slab: bottom rows stay anchored.
        for (auto P:Part.Panels){P.Id+=WallOffset*8;P.Transform.AddToTranslation(FVector(0,0,Base));L.Panels.Add(MoveTemp(P));}
        if (Level==0)L.Spawn=Part.Spawn;
    }
    // A straight 20cm-rise stair with an adjacent return lane. Lower hall
    // ceilings are shared upper slabs; the tower opening provides headroom.
    const float LaneMin=C.CorridorWidth*.5+50,LaneMax=LaneMin+150,LaneY=(LaneMin+LaneMax)*.5;
    const int32 Count=FMath::CeilToInt(Stride/20);const float Rise=Stride/Count,End=-450-Count*30;
    for(int32 Level=0;Level<C.Floors-1;++Level)
    {
        const float Base=Level*Stride,Top=Base+Stride;
        TArray<FVector> Route{FVector(-400,0,Base+100)};
        for(int32 I=0;I<Count;++I)
        {
            const float Height=(I+1)*Rise;const float X=-450-I*30-15;
            L.Steps.Add(FTransform(FQuat::Identity,FVector(X,0,Base+Height-Rise*.5),FVector(30,150,Rise)/100));
            Route.Add(FVector(X,0,Base+Height+100));
        }
        const float Run=Count*30;
        L.StairSupports.Add(FTransform(FRotator(-FMath::RadiansToDegrees(FMath::Atan2(Stride,Run)),0,0),FVector(-450-Run*.5,0,Base+Stride*.5-12),FVector(FMath::Sqrt(Run*Run+Stride*Stride),150,12)/100));
        // Disjoint upper landing, return lane and near-hall connector.
        L.Corridors.Add({FVector2D(End-150,-75),FVector2D(End,LaneMax),INDEX_NONE,Top,Level+1});
        L.Corridors.Add({FVector2D(End,LaneMin),FVector2D(-350,LaneMax),INDEX_NONE,Top,Level+1});
        L.Corridors.Add({FVector2D(-450,C.CorridorWidth*.5),FVector2D(-350,LaneMin),INDEX_NONE,Top,Level+1});
        Route.Append({FVector(End-75,0,Top+100),FVector(End-75,LaneY,Top+100),FVector(-400,LaneY,Top+100),FVector(-400,0,Top+100)});
        L.StairRoutes.Add(MoveTemp(Route));
    }
    Out=MoveTemp(L);return true;
}
bool ERProcedural::Build(const FERProceduralConfig& C,const FERBlockRoomConfig& B,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    if(C.bAlleyGraphLayout)return ERAlleyGraphLayout::Build(C,Out,Cells);
    if(C.bAlleyStreetLayout)return ERAlleyStreetLayout::Build(C,Out,Cells);
    if(C.bAlleyReference)return ERAlleyReference::Build(C,Out,Cells);
    if(C.ExpectedTeamSize<0 || C.ExpectedTeamSize>16)return false;
    if(C.TemplateAsset && C.TemplateAsset->Archetype==EERMapArchetype::MiddleEasternAlleys && C.ExpectedTeamSize>0)
        return ERAlleyGraphLayout::BuildDistricts(C,Out,Cells);
    // Shared passes over an accepted layout. A gameplay layout that would lose its spawn screening
    // to the open-ground pass keeps the plain plan instead: the passes never cost a valid map.
    auto Finish=[&](FERProceduralLayout& Layout)
    {
        const double Start=FPlatformTime::Seconds();
        FERProceduralLayout Plain=Layout;
        EnrichOpenGround(C.Seed,Layout,Cells);
        const bool BlocksRockyTraversal=Layout.RockyCoverOnly && Layout.Boulders.Num()!=Plain.Boulders.Num() &&
            !AuditTraversal(Layout).Passed();
        if(BlocksRockyTraversal || !ERPlayability::AlleyViewsValid(Layout) || (C.ExpectedTeamSize>0 && !ERPlayability::InitialSpawnsOccluded(Layout)))
        {
            UE_LOG(LogTemp,Warning,TEXT("ER_OPEN_GROUND_REVERTED seed=%d team=%d"),C.Seed,C.ExpectedTeamSize);
            Layout=MoveTemp(Plain);Layout.GroundPanelStart=Layout.Panels.Num();Layout.GroundFixedStart=Layout.FixedPieces.Num();Layout.GroundLadderStart=Layout.Ladders.Num();
        }
        FurnishInteriors(C.Seed,Layout,Cells);
        FERCellWorld::ConfigureFracture(Layout.Panels,Cells);
        UE_LOG(LogTemp,Display,TEXT("ER_SHARED_PASSES seed=%d team=%d ms=%.1f"),C.Seed,C.ExpectedTeamSize,(FPlatformTime::Seconds()-Start)*1000);
    };
    if(C.TemplateAsset && C.ExpectedTeamSize>0)
    {
        TStrongObjectPtr<UERMapTemplate> Recipe(DuplicateObject<UERMapTemplate>(C.TemplateAsset,GetTransientPackage()));
        // Bounded deterministic composition retries, with unchanged requested
        // seed and cosmetic stream. Every peer selects the same accepted plan.
        const int32 Attempts=16;
        const uint32 Plan=C.MapCandidate ? HashCombine(uint32(C.Seed),uint32(C.MapCandidate)*0x2f0b4a87u):uint32(C.Seed);
        int32 GeometryRejected=0,SpawnRejected=0;
        FERProceduralLayout BestSpawnFit;int32 BestSpawnZones=0,ZoneTries=0,ZoneStalls=0;
        const int32 RequestedZones=1+uint32(C.Seed)%3;
        for(int32 Attempt=0;Attempt<Attempts;++Attempt)
        {
            FERProceduralConfig Sized=C;
            Sized.Seed=Attempt ? int32(HashCombine(Plan,uint32(Attempt)*0x9e3779b9u)):int32(Plan);
            if(!ConfigureTeamSize(*Recipe,C.ExpectedTeamSize,Sized.Seed,C.Seed,C.CrossingOverride))return false;
            Sized.TemplateAsset=Recipe.Get();FERProceduralLayout Next;
            if(!BuildGeometry(Sized,B,Next,Cells)){++GeometryRejected;continue;}
            if(IsUrbanDistrict(Recipe->Archetype) || Recipe->Archetype==EERMapArchetype::UrbanTown || Recipe->Archetype==EERMapArchetype::Rocky || Recipe->Archetype==EERMapArchetype::Ruins || Recipe->Archetype==EERMapArchetype::Twbb)
            {
                // Fit NET ground area after sampling closed lots and boundary
                // recesses, or closed rock. Physical door, street and cell widths stay fixed.
                const bool Rocky=Recipe->Archetype==EERMapArchetype::Rocky;
                const double Snap=Rocky ? 200.:50.;
                for(int32 Fit=0;Fit<12;++Fit)
                {
                    const double Actual=PlayableAreaM2(Next),Target=TargetAreaM2(C.ExpectedTeamSize,C.TemplateAsset->Archetype);
                    if(Actual<=0 || FMath::Abs(Actual-Target)<=Target*.05)break;
                    const double Growth=FMath::Sqrt(Target/Actual);
                    const FVector2D Before=Recipe->SizingArena;
                    Recipe->SizingArena.X=FMath::GridSnap(Recipe->SizingArena.X*Growth,Snap);
                    Recipe->SizingArena.Y=FMath::GridSnap(Recipe->SizingArena.Y*Growth,Snap);
                    if(IsUrbanDistrict(Recipe->Archetype))
                    {
                        // Only the envelope moves. Preserve the smallest usable
                        // street and keep a valid plan within budget near the clamp.
                        if (FMath::Abs(Actual-Target)<=Target*.099) break;
                    }
                    if(Recipe->Archetype==EERMapArchetype::Twbb)
                        Recipe->SizingArena.X=FMath::Max(3750.,Recipe->SizingArena.X);
                    if(Rocky)
                    {
                        const double Diameter=FMath::Max(4800.,Recipe->SizingArena.X);
                        Recipe->SizingArena={Diameter,Diameter};
                    }
                    // A coarse grid may hold the envelope where it is: the fit has nothing left to move.
                    if(Recipe->SizingArena==Before)break;
                    FERProceduralLayout Fitted;
                    if(!BuildGeometry(Sized,B,Fitted,Cells))
                    {
                        if(!Rocky)Next={};
                        break;
                    }
                    if(Rocky && FMath::Abs(PlayableAreaM2(Fitted)-Target)>=FMath::Abs(Actual-Target))break;
                    Next=MoveTemp(Fitted);
                }
            }
            const float Budget=TargetAreaM2(C.ExpectedTeamSize,*C.TemplateAsset,C.Seed,C.CrossingOverride);
            if(C.TemplateAsset->Archetype!=EERMapArchetype::LegacyAssembly && FMath::Abs(PlayableAreaM2(Next)-Budget)>Budget*.1+.01)continue;
            if(Next.RockyCoverOnly && RequestedZones>1)
            {
                FERProceduralLayout Zoned=Next;
                if(BuildSpawnZones(C.Seed,Zoned,Cells) &&
                    (Zoned.SpawnZones.Num()==2 || AuditTraversal(Zoned).Passed()))Next=MoveTemp(Zoned);
                else if(!BuildSpawnZones(0,Next,Cells)){++SpawnRejected;continue;}
            }
            else if(RequestedZones>1 && (!Next.TownStreetRoutes.IsEmpty() || Next.FeatureNames.Contains(TEXT("Killhouse")) || Next.FeatureNames.Contains(TEXT("Sugarcane"))))
            {
                // Retain the protected primary spawn bank while the
                // bounded retries look for more screened secondary pockets.
                FERProceduralLayout Zoned=Next;
                if(BuildSpawnZones(C.Seed,Zoned,Cells) && ERPlayability::InitialSpawnsOccluded(Zoned))Next=MoveTemp(Zoned);
                else if(!BuildSpawnZones(0,Next,Cells)){++SpawnRejected;continue;}
            }
            else if(!BuildSpawnZones(C.Seed,Next,Cells)){++SpawnRejected;continue;}
            if(!ERPlayability::InitialSpawnsOccluded(Next) || !ERPlayability::AlleyViewsValid(Next)){++SpawnRejected;continue;}
            if(Recipe->Archetype==EERMapArchetype::Village && Recipe->Village.Watercourses && VillageProfile(C.Seed)!=0)
            {
                if(!Next.VillageGeography)PlanVillageGeography(Next,C.Seed);
                if(!Next.VillageGeography){++GeometryRejected;continue;}
            }
            // Up to seven valid compositions look for the requested zones: a template that rejects
            // most attempts for its geometry still gets its seven tries at more pockets. Two valid
            // compositions in a row that hold no more zones than the best end the search, so a map
            // with no room for another pocket does not build seven in vain.
            constexpr int32 ZonePatience=2;
            const int32 Zones=Next.SpawnZones.Num()/2;
            ZoneStalls=Zones>BestSpawnZones ? 0:ZoneStalls+1;
            if(Zones<RequestedZones && ZoneTries++<7 && ZoneStalls<ZonePatience)
            {
                if(Zones>BestSpawnZones){BestSpawnFit=MoveTemp(Next);BestSpawnZones=Zones;}
                continue;
            }
            if(BestSpawnZones>Zones){Next=MoveTemp(BestSpawnFit);BestSpawnZones=0;}
            Finish(Next);
            if(!ApplyMapTheme(C,Next))return false;
            Out=MoveTemp(Next);return true;
        }
        if(BestSpawnZones>0)
        {
            Finish(BestSpawnFit);
            if(!ApplyMapTheme(C,BestSpawnFit))return false;
            Out=MoveTemp(BestSpawnFit);return true;
        }
        UE_LOG(LogTemp,Warning,TEXT("ER_MAP_BUILD_EXHAUSTED seed=%d team=%d geometry_rejected=%d spawn_rejected=%d"),C.Seed,C.ExpectedTeamSize,GeometryRejected,SpawnRejected);
        return false;
    }
    FERProceduralLayout Next;
    if(!BuildGeometry(C,B,Next,Cells))return false;
    Finish(Next);
    if(!ApplyMapTheme(C,Next))return false;
    Out=MoveTemp(Next);return true;
}

bool ERProcedural::ApplyMapTheme(const FERProceduralConfig& C,FERProceduralLayout& L)
{
    if(C.TemplateAsset && C.TemplateAsset->RequireSharedSurfaces &&
       (!C.TemplateAsset->ThemeLibrary || !C.TemplateAsset->ThemeLibrary->RequireSharedSurfaces))return false;
    if(!C.TemplateAsset || !C.TemplateAsset->ThemeLibrary)return true;
    const auto& Library=*C.TemplateAsset->ThemeLibrary;
    const auto* Shared=Library.SharedSurfaces.Get();
    if((Library.RequireSharedSurfaces && !Shared) || (Shared && !Shared->IsValidLibrary()))return false;
    auto Allowed=[&](UMaterialInterface* Surface){return Surface && (!Shared || Shared->Contains(Surface));};
    if(Library.Revision<1 || Library.Themes.IsEmpty() || Library.Themes.Num()>8)return false;
    TSet<FName> Names;
    for(const auto& P:Library.Themes)
    {
        if(P.Name.IsNone() || Names.Contains(P.Name) || P.Materials.Num()!=7 || !P.Wall || !P.Floor || !P.Ceiling || P.Grounds.IsEmpty() || P.Grounds.Num()>32)return false;
        for(const auto& M:P.Materials)if(!Allowed(M.Get()))return false;
        for(const auto& M:P.Grounds)if(!Allowed(M.Get()))return false;
        for(auto* Surface:{P.Wall.Get(),P.Floor.Get(),P.Ceiling.Get()})if(!Allowed(Surface))return false;
        if(Shared && (P.PreserveCargoPaint || !Allowed(P.CargoSteel.Get())))return false;
        const int32 SteelRoles=int32(P.ShellSteel!=nullptr)+int32(P.LadderSteel!=nullptr)+int32(P.DeckSteel!=nullptr);
        if(SteelRoles!=0 && SteelRoles!=3)return false;
        if(SteelRoles)for(auto* Surface:{P.ShellSteel.Get(),P.LadderSteel.Get(),P.DeckSteel.Get()})if(!Allowed(Surface))return false;
        Names.Add(P.Name);
    }
    // Each template owns its library; the cosmetic stream stays separate from geometry RNG.
    FRandomStream Cosmetic(int32(HashCombine(uint32(C.Seed),0x524f4f4du)));
    const bool Village=C.TemplateAsset->Archetype==EERMapArchetype::Village;
    const int32 Index=Cosmetic.RandRange(0,Library.Themes.Num()-1);
    const auto& P=Library.Themes[Index];
    L.ThemeIndex=Index;L.ThemeRevision=Library.Revision;L.ThemeName=P.Name;L.ThemeCeiling=P.Ceiling;
    L.ThemeMetalDetails=P.LadderSteel;
    L.ThemeMaterials.Reset();for(const auto& M:P.Materials)L.ThemeMaterials.Add(M.Get());
    TArray<UMaterialInterface*> TownBricks;
    if(Shared && C.TemplateAsset->Archetype==EERMapArchetype::UrbanTown)
        for(const auto& Finish:Shared->Surfaces)
            if(Finish && Finish->GetName().Contains(TEXT("Brick")))TownBricks.Add(Finish.Get());
    auto BrickFinish=[&](FVector Center)
    {
        const int32 Lot=L.TownBuildings.IndexOfByPredicate([&](const FBox& Box){return Box.ExpandBy(20).IsInsideXY(Center);});
        const uint32 Group=Lot==INDEX_NONE ? uint32(FMath::RoundToInt32(FMath::Abs(Center.X)/500.)):uint32(Lot/2);
        return TownBricks[(uint32(C.Seed)+Group)%uint32(TownBricks.Num())];
    };
    for(auto& Panel:L.Panels)
    {
        const bool Cargo=P.PreserveCargoPaint && Panel.Material==EERBlockMaterial::Metal && Panel.Strength>1 && Panel.Surface;
        // Jungle retains Village's original UV skins and gray cladding.
        const bool VillageSkin=!Shared && Village && P.Name==TEXT("Jungle") && Panel.Surface;
        if(!Cargo && !VillageSkin)Panel.Surface=P.Materials[uint8(Panel.Material)];
        if(!TownBricks.IsEmpty() && Panel.Material==EERBlockMaterial::Brick)Panel.Surface=BrickFinish(Panel.Transform.TransformPosition(Panel.Size*.5));
        if(Shared && Panel.Material==EERBlockMaterial::Metal && Panel.Strength>1)Panel.Surface=P.CargoSteel;
        // House walls show their physical material; slabs keep the screed finish.
        const FString Role=Panel.SkinName.ToString();
        if(Role.StartsWith(TEXT("AlleyModule_")) && (Role.EndsWith(TEXT("_Floor")) || Role.EndsWith(TEXT("_Roof"))))Panel.Surface=P.Floor;
        if(P.LadderSteel && Panel.Material==EERBlockMaterial::Metal && Panel.Strength==1)
        {
            const FVector Center=Panel.Transform.TransformPosition(Panel.Size*.5);
            // Ladder rails and rungs already have authoritative local frames;
            // select their finish without changing cell type or geometry.
            for(const auto& Ladder:L.Ladders)
            {
                const FVector Local=Ladder.Frame.InverseTransformPosition(Center);
                if(FMath::Abs(Local.X)<=5 && FMath::Abs(Local.Y)<=47 && Local.Z>=0 && Local.Z<=Ladder.DeckHeight+111)
                {Panel.Surface=P.LadderSteel;break;}
            }
        }
        if(!Panel.Skin.IsEmpty())Panel.InteriorSurface=VillageSkin ? P.Materials[uint8(Panel.Material)].Get():Panel.Surface;
    }
    L.GroundSurface=P.Grounds[Cosmetic.RandRange(0,P.Grounds.Num()-1)];
    // Boulders show bare rock from the shared catalog: cracked and dry on sand, mossy elsewhere.
    if(!L.Boulders.IsEmpty() || !L.Crags.IsEmpty())
    {
        L.BoulderSurface=P.Materials[uint8(EERBlockMaterial::Stone)].Get();
        const FString GroundName=L.GroundSurface ? L.GroundSurface->GetName():FString();
        const TCHAR* Rock=GroundName.Contains(TEXT("Sand")) || GroundName.Contains(TEXT("Cracked")) ? TEXT("GroundCracked01"):TEXT("RocksMossy01");
        if(Shared && !L.RockyCoverOnly)for(const auto& Surface:Shared->Surfaces)if(Surface && Surface->GetName().Contains(Rock)){L.BoulderSurface=Surface.Get();break;}
    }
    TArray<UMaterialInterface*> Facades;
    if(Shared && L.DistrictFootprintM2>0)
    {
        Facades.Add(P.Materials[uint8(EERBlockMaterial::Stone)].Get());
        for(const auto& Finish:Shared->Surfaces)
            if(Finish && (Finish->GetName().Contains(TEXT("PlasterCoating02")) ||
                          Finish->GetName().Contains(TEXT("PlasterCoating03")) ||
                          Finish->GetName().Contains(TEXT("StoneWall01"))))
                Facades.Add(Finish.Get());
    }
    for(auto& Piece:L.FixedPieces)
    {
        const bool VillageScenery=Village && Piece.VisualOnly && Piece.Mesh &&
            (Piece.Mesh==C.TemplateAsset->Village.SkyDomeMesh || C.TemplateAsset->Village.ExteriorTrees.Contains(Piece.Mesh));
        if(Village && Piece.VisualOnly && (!Shared || !Piece.Mesh || VillageScenery))
        {
            if(!Piece.Mesh)Piece.Surface=L.GroundSurface; // match the playable floor
            continue; // foliage retains its own material slots
        }
        if(Piece.CollisionOnly || (!Shared && ((Piece.VisualOnly && !Piece.Mesh) || (Piece.Mesh && Piece.Mesh->GetName().Contains(TEXT("Lamp"))))))continue;
        Piece.Surface=Piece.Roof ? P.Ceiling.Get():P.Materials[uint8(Piece.Material)].Get();
        if(!TownBricks.IsEmpty() && Piece.TownConstruction && Piece.Material==EERBlockMaterial::Brick)Piece.Surface=BrickFinish(Piece.Transform.GetLocation());
        const FVector FixedSize=Piece.Transform.GetScale3D()*100;
        // Match adjoining strips and their diagonal infill by cornice elevation.
        if(Piece.AlleyFacade && !Facades.IsEmpty())
        {
            const int32 Top=FMath::RoundToInt32(Piece.Transform.GetLocation().Z+FixedSize.Z*.5);
            Piece.Surface=Facades[((Top/40)+uint32(C.Seed))%uint32(Facades.Num())];
        }
        if(Piece.WetMasonry)Piece.Surface=P.Wall.Get();
        const bool ProceduralShell=C.TemplateAsset->Archetype==EERMapArchetype::FireTraining && !Piece.Mesh && !Piece.Roof && FixedSize.Z>=700 && (FixedSize.X>=L.WarehouseWidth-50 || FixedSize.Y>=L.WarehouseLength-1);
        // Fixed instanced ladder rails and rungs take the same finish as cell ladders.
        bool LadderPart=false;
        if(P.LadderSteel && !Piece.Mesh && Piece.Material==EERBlockMaterial::Metal)for(const auto& Ladder:L.Ladders)
        {
            const FVector Local=Ladder.Frame.InverseTransformPosition(Piece.Transform.GetLocation());
            if(FMath::Abs(Local.X)<=5 && FMath::Abs(Local.Y)<=47 && Local.Z>=0 && Local.Z<=Ladder.DeckHeight+111){LadderPart=true;break;}
        }
        if(ProceduralShell)Piece.Surface=Piece.Material==EERBlockMaterial::Concrete ? P.Wall.Get():P.ShellSteel ? P.ShellSteel.Get():Piece.Surface;
        else if(LadderPart)Piece.Surface=P.LadderSteel;
        else if(P.ShellSteel && Piece.Mesh && Piece.Mesh->GetName().StartsWith(TEXT("SM_ER_WH_")))
        {
            const FString Name=Piece.Mesh->GetName();
            Piece.Surface=Name.Contains(TEXT("Post")) || Name.Contains(TEXT("RoofArch")) ? P.Materials[uint8(EERBlockMaterial::Metal)].Get():Piece.Roof ? P.Ceiling.Get():P.ShellSteel.Get();
        }
        else if(P.LadderSteel && Piece.PawnBarrier)Piece.Surface=P.LadderSteel;
        else if(P.DeckSteel && !Piece.Mesh && !Piece.VisualOnly && !Piece.Roof)
        {
            const FVector Size=Piece.Transform.GetScale3D()*100;
            if(Size.Z<=30 && Size.X>=100 && Size.Y>=100 && Piece.Material==EERBlockMaterial::Metal)Piece.Surface=P.DeckSteel;
        }
    }
    for(auto& Face:L.RoomShell)
    {
        const FVector Normal=FVector::CrossProduct(Face.B-Face.A,Face.C-Face.A).GetSafeNormal();
        Face.Surface=Face.Roof ? P.Ceiling.Get():Normal.Z>.9 ? P.Floor.Get():P.Wall.Get();
    }
    return true;
}
void ERProcedural::AddPieceCells(int32 Id, EERBlockMaterial Material, const FBox& Box, bool bAnchoredBase, const FERCellSettings& Cells, TArray<FERCellPanelDesc>& Out)
{
    // Exact validated volume: each axis holds round(L/CellSize) equal cells, so stacked
    // pieces keep touching (Source-derived sizes are rarely whole 5cm multiples).
    const FBox& B=Box;
    const FVector Size=B.GetSize();
    if (Size.GetMin()<.1) return;
    const bool bGround=B.Min.Z<=.01, bThin=Material==EERBlockMaterial::Wood || Material==EERBlockMaterial::Drywall || Material==EERBlockMaterial::Metal || Material==EERBlockMaterial::Glass;
    const int32 First=Out.Num();
    if (!bThin || FMath::Min(Size.X,Size.Y)<=30)
    {
        // Slab or wall: X along the longer horizontal side.
        if (Size.X>=Size.Y) FERCellWorld::AddConstruction(Id,Material,FTransform(B.Min),Size,Cells,Out);
        else FERCellWorld::AddConstruction(Id,Material,FTransform(FRotator(0,90,0),FVector(B.Max.X,B.Min.Y,B.Min.Z)),FVector(Size.Y,Size.X,Size.Z),Cells,Out);
        for (int32 P=First;P<Out.Num();++P) Out[P].bAnchorBottom=bGround || bAnchoredBase;
        return;
    }
    // Hollow crate: boards of the construction thickness, never a solid block of wood.
    const float W=Material==EERBlockMaterial::Wood ? Cells.WoodDepth : Material==EERBlockMaterial::Drywall ? Cells.DrywallBoard : Material==EERBlockMaterial::Metal ? Cells.SheetThickness : Cells.GlassThickness;
    auto Board=[&](int32 Layer, const FBox& Part, int32 Thin, bool bBottom)
    {
        const FVector S=Part.GetSize();
        FERCellPanelDesc& P=Out.AddDefaulted_GetRef();
        P.Id=Id*8+Layer; P.Material=Material; P.bAnchorBottom=bBottom;
        // Local Y is the thin axis; frames are right-handed rotations.
        if (Thin==1) { P.Transform=FTransform(Part.Min); P.Size=S; }
        else if (Thin==0) { P.Transform=FTransform(FMatrix(FVector(0,1,0),FVector(-1,0,0),FVector(0,0,1),FVector(Part.Max.X,Part.Min.Y,Part.Min.Z))); P.Size=FVector(S.Y,S.X,S.Z); }
        else { P.Transform=FTransform(FMatrix(FVector(1,0,0),FVector(0,0,1),FVector(0,-1,0),FVector(Part.Min.X,Part.Max.Y,Part.Min.Z))); P.Size=FVector(S.X,S.Z,S.Y); }
        P.Transform.SetScale3D(FVector::OneVector);
        P.Cell=FVector(FERCellWorld::FitCell(P.Size.X,Cells.CellSize),P.Size.Y,FERCellWorld::FitCell(P.Size.Z,Cells.CellSize));
    };
    const bool bBottom=bGround || bAnchoredBase;
    // Side tops meet the roof underside. Overlapping thin shells have no
    // external face contact, leaving the roof unsupported in the cell graph.
    Board(0,FBox(B.Min,FVector(B.Max.X,B.Min.Y+W,B.Max.Z-W)),1,bBottom);
    Board(1,FBox(FVector(B.Min.X,B.Max.Y-W,B.Min.Z),FVector(B.Max.X,B.Max.Y,B.Max.Z-W)),1,bBottom);
    Board(2,FBox(B.Min,FVector(B.Min.X+W,B.Max.Y,B.Max.Z-W)),0,bBottom);
    Board(3,FBox(FVector(B.Max.X-W,B.Min.Y,B.Min.Z),FVector(B.Max.X,B.Max.Y,B.Max.Z-W)),0,bBottom);
    Board(4,FBox(FVector(B.Min.X,B.Min.Y,B.Max.Z-W),B.Max),2,false);
}
FERCellPanelDesc& ERProcedural::AddSolidPanel(int32 Id, EERBlockMaterial Material, const FTransform& Frame, FVector Size, const FERCellSettings& Cells, TArray<FERCellPanelDesc>& Out)
{
    FTransform Box(Frame.GetRotation(),Frame.GetLocation());
    if(Size.Y>Size.X)
    {
        Box=FTransform(FRotator(0,90,0))*Box;
        Swap(Size.X,Size.Y);
    }
    auto& P=Out.AddDefaulted_GetRef();
    P.Id=Id*8;P.Material=Material;P.Size=Size;
    P.Transform=FTransform(Box.GetRotation(),Box.TransformPosition(-Size*.5));
    P.Cell=FVector(FERCellWorld::FitCell(Size.X,Cells.CellSize),FERCellWorld::FitCell(Size.Y,Cells.CellSize),
                   FERCellWorld::FitCell(Size.Z,Cells.CellSize));
    P.bVerticalFractureEdges=Size.Z<Size.Y*.5;
    return P;
}
AERProceduralMap::AERProceduralMap()
{
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Water(
        TEXT("/Game/EclipseRecoil/Art/OutdoorBackdrop/M_PoolWater.M_PoolWater"));
    PoolWaterSurface=Water.Object;
    static ConstructorHelpers::FObjectFinder<USoundWave> WaterBlast(TEXT("/Game/EclipseRecoil/Audio/Water/S_ER_WaterExplosion"));
    WaterExplosionSound=WaterBlast.Object;
    static ConstructorHelpers::FObjectFinder<USoundWave> WaterHit(TEXT("/Game/EclipseRecoil/Audio/Water/S_ER_Wade_A"));
    WaterImpactSound=WaterHit.Object;
    static ConstructorHelpers::FObjectFinder<USoundAttenuation> WaterAttenuation(TEXT("/Game/EclipseRecoil/Audio/SA_ER_Footsteps"));
    WaterImpactAttenuation=WaterAttenuation.Object;
    static ConstructorHelpers::FObjectFinder<UNiagaraSystem> Splash(TEXT("/Game/EclipseRecoil/Effects/Shots/NS_ER_WaterSplash"));
    WaterSplashSystem=Splash.Object;
    static ConstructorHelpers::FObjectFinder<UNiagaraSystem> WaterBurst(TEXT("/Game/EclipseRecoil/Effects/Shots/NS_ER_WaterExplosion"));
    WaterExplosionSystem=WaterBurst.Object;
    auto Create=[&](const TCHAR* Name)
    {
        auto* Mesh=CreateDefaultSubobject<UInstancedStaticMeshComponent>(Name);
        Mesh->SetupAttachment(RootComponent); Mesh->SetCollisionProfileName(TEXT("BlockAll"));
        Mesh->SetCanEverAffectNavigation(false); return Mesh;
    };
    TileFloors=Create(TEXT("TileFloors")); WoodFloors=Create(TEXT("WoodFloors")); Ceilings=Create(TEXT("Ceilings")); Stairs=Create(TEXT("IndestructibleStairs"));
    FixedCollision=Create(TEXT("FixedTemplateCollision"));FixedCollision->SetHiddenInGame(true);FixedCollision->SetCastShadow(false);
    FenceCollision=Create(TEXT("FixedFenceCollision"));FenceCollision->SetHiddenInGame(true);FenceCollision->SetCastShadow(false);
    // This is a locomotion volume, not solid WorldStatic cover. Object-type
    // blast queries must see the perforated metal instead of this full box.
    FenceCollision->SetCollisionObjectType(ECC_Pawn);
    FenceCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
    FenceCollision->SetCollisionResponseToChannel(ECC_Pawn,ECR_Block);
    FenceCollision->SetCollisionResponseToChannel(ECC_WorldDynamic,ECR_Block);
}
// Convert the final cut pieces, after the shared pass has opened windows and ladder doors.
static void BuildTownConstruction(FERProceduralLayout& Layout,float CellSize)
{
    int32 NextId=0;
    for(const auto& Panel:Layout.Panels)NextId=FMath::Max(NextId,Panel.Id+1);
    int32 RemovedBeforeGround=0,RemovedBeforeInteriors=0;
    for(int32 Index=0;Index<Layout.FixedPieces.Num();++Index)
    {
        const auto& Piece=Layout.FixedPieces[Index];
        if(!Piece.TownConstruction)continue;
        if(Index<Layout.GroundFixedStart)++RemovedBeforeGround;
        if(Index<Layout.InteriorFixedStart)++RemovedBeforeInteriors;
        const FVector Size=Piece.Transform.GetScale3D()*100;
        auto Add=[&](FVector Min,FVector Extent)
        {
            auto& Panel=Layout.Panels.AddDefaulted_GetRef();
            const FTransform Frame(Piece.Transform.GetRotation(),Piece.Transform.GetLocation());
            Panel.Transform=FTransform(Frame.GetRotation(),Frame.TransformPosition(Min));
            Panel.Size=Extent;
            // Keep the shortest direction on the cell grid's depth axis.
            if(Extent.Z<Extent.Y && Extent.Z<=Extent.X)
            {
                Panel.Transform=FTransform(FRotator(0,0,-90),Min+FVector(0,Extent.Y,0))*Frame;
                Swap(Panel.Size.Y,Panel.Size.Z);
            }
            else if(Extent.X<Extent.Y)
            {
                Panel.Transform=FTransform(FRotator(0,90,0),Min+FVector(Extent.X,0,0))*Frame;
                Swap(Panel.Size.X,Panel.Size.Y);
            }
            Panel.Id=NextId++;Panel.Material=Piece.Material;
            Panel.Surface=Panel.InteriorSurface=Piece.Surface;
            Panel.bAnchorBottom=true;
            Panel.bPane=Piece.Material==EERBlockMaterial::Glass;
            Panel.Cell=Panel.bPane ? Panel.Size:FVector(FERCellWorld::FitCell(Panel.Size.X,CellSize),
                FERCellWorld::FitCell(Panel.Size.Y,CellSize),FERCellWorld::FitCell(Panel.Size.Z,CellSize));
            if(!Panel.bPane){ERMeshCells::BoxSkin(Panel);Panel.SkinName=Piece.Roof ? TEXT("TownRoof"):TEXT("TownConstruction");}
        };
        const FVector Min=-Size*.5;
        if(!Piece.TownClosedShell){Add(Min,Size);continue;}
        // Closed lots are buildings with four walls and a roof.
        Add(Min,{Size.X,5,Size.Z});Add(Min+FVector(0,Size.Y-5,0),{Size.X,5,Size.Z});
        Add(Min+FVector(0,5,0),{5,Size.Y-10,Size.Z});
        Add(Min+FVector(Size.X-5,5,0),{5,Size.Y-10,Size.Z});
        Add(Min+FVector(5,5,Size.Z-5),{Size.X-10,Size.Y-10,5});
    }
    Layout.GroundFixedStart-=RemovedBeforeGround;
    Layout.InteriorFixedStart-=RemovedBeforeInteriors;
    Layout.FixedPieces.RemoveAll([](const FERLayoutFixedPiece& Piece){return Piece.TownConstruction;});
}
bool AERProceduralMap::GenerateLogicalWorld()
{
    ResolveMapCandidate();
    FERProceduralLayout Next;
    if (!ERProcedural::Build(LayoutConfig,Config,Next,CellSettings)) return false;
    TArray<FERMapLamp> NextLamps;
    TArray<FERMapLightZone> NextLightZones;
    if (const auto* Recipe = LayoutConfig.TemplateAsset.Get())
        ERMapLighting::Build(Next, *Recipe, CellSettings.CellSize, MapLampSurface,
            EROutdoorBackdrop::IsNight(LayoutConfig.OutdoorLighting.SkyChoice), NextLamps, NextLightZones);
    if(LayoutConfig.TemplateAsset && LayoutConfig.TemplateAsset->Archetype==EERMapArchetype::UrbanTown)
        BuildTownConstruction(Next,CellSettings.CellSize);
    ERProcedural::ReleaseMasonry(Next, CellSettings);
    if (Next.RockyCoverOnly) ERProcedural::BuildRockDamagePanels(Next, CellSettings.CellSize);
    FERCellWorld::ConfigureFracture(Next.Panels, CellSettings);
    if (!BuildCellWorld(Next.Panels)) return false;
    MapLamps = MoveTemp(NextLamps);
    MapLightZones = MoveTemp(NextLightZones);
    PlayabilityDraft.Reset();
    if(HasAuthority() && ERPlayability::Mode()==EERPlayabilityMode::ReportOnly && LayoutConfig.TemplateAsset)
    {
        const auto Policy=ERPlayability::PolicyFor(LayoutConfig.TemplateAsset->Archetype,LayoutConfig.ExpectedTeamSize);
        PlayabilityDraft=MakeShared<FERPlayabilityReport>(ERPlayability::Analyze(Next,LayoutConfig,Policy));
        const double Clock=FPlatformTime::Seconds();
        PlayabilityDraft->Stress=ERPlayability::Stress(Next,*PlayabilityDraft,Policy);
        PlayabilityDraft->TimingsMs.Emplace(TEXT("stress"),(FPlatformTime::Seconds()-Clock)*1000);
    }
    // Live cell state belongs to the cell world; retain only layout metadata.
    Next.Panels.Empty();
    Layout=MoveTemp(Next); return true;
}
void AERProceduralMap::ResolveMapCandidate()
{
    if(!HasAuthority())return;
    if(!bSelectMapCandidates || !LayoutConfig.TemplateAsset){LayoutConfig.MapCandidate=0;return;}
    const FIntPoint Request(LayoutConfig.Seed,LayoutConfig.ExpectedTeamSize);
    if(SelectedFor.IsSet() && SelectedFor.GetValue()==Request)return;
    const auto Profile=ERMapSelection::ProfileFor(LayoutConfig.TemplateAsset->Archetype,LayoutConfig.ExpectedTeamSize);
    const auto Selection=ERMapSelection::Select(LayoutConfig,Config,CellSettings,Profile);
    LayoutConfig.MapCandidate=FMath::Max(0,Selection.Chosen);SelectedFor=Request;
    UE_LOG(LogTemp,Display,TEXT("ER_MAP_SELECTION seed=%d template=%s %s"),LayoutConfig.Seed,*LayoutConfig.TemplateAsset->TemplateId,*Selection.Line());
}
bool AERProceduralMap::ValidateGeneratedCollision() const
{
    if(!LayoutConfig.TemplateAsset || LayoutConfig.ExpectedTeamSize==0)return true;
    const bool Occluded=ERPlayability::InitialSpawnsOccludedInWorld(GetWorld(),GetActorTransform(),Layout);
    const bool Zones=ERProcedural::SpawnZonesClearInWorld(GetWorld(),GetActorTransform(),Layout);
    if(!Occluded || !Zones)UE_LOG(LogTemp,Warning,TEXT("ER_MAP_COLLISION_REJECT seed=%d team=%d occluded=%d zones=%d"),LayoutConfig.Seed,LayoutConfig.ExpectedTeamSize,Occluded ? 1:0,Zones ? 1:0);
    const bool Doors=ERPlayability::AlleyViewsValidInWorld(GetWorld(),GetActorTransform(),Layout);
    if(!Doors)UE_LOG(LogTemp,Warning,TEXT("ER_ALLEY_VIEW_REJECT seed=%d"),LayoutConfig.Seed);
    const bool Accepted=Occluded && Zones && Doors;
    if(Accepted && LayoutConfig.bAlleyGraphLayout && !ERAlleyGraphLayout::ExportObj(Layout))
        UE_LOG(LogTemp,Warning,TEXT("ER_ALLEY_GRAPH_OBJ_EXPORT_FAILED"));
    return Accepted;
}
void AERProceduralMap::OnGenerationFinished()
{
    ++LayoutRevision;
    if(!PlayabilityDraft.IsValid())return;
    const FString Directory=FPaths::ProjectSavedDir()/TEXT("Testing/MapPlayability");
    ERPlayability::Save(*PlayabilityDraft,Directory);
    ERPlayability::ConfirmInWorld(*PlayabilityDraft,GetWorld(),GetActorTransform(),Layout,ERPlayability::PolicyFor(LayoutConfig.TemplateAsset->Archetype,LayoutConfig.ExpectedTeamSize));
    ERPlayability::Save(*PlayabilityDraft,Directory);
    UE_LOG(LogTemp,Display,TEXT("ER_MAP_PLAYABILITY_LIVE %s"),*ERPlayability::Summary(*PlayabilityDraft));
    PlayabilityDraft.Reset();
}
static TAutoConsoleVariable<int32> CVarERInteriorLights(TEXT("er.InteriorLights"),1,TEXT("Closed interiors: enable low ambient fill alongside destructible lamps."));
static TAutoConsoleVariable<float> CVarERInteriorKeyLux(TEXT("er.InteriorKeyLux"),.06f,TEXT("Closed interiors: key directional light, lux."));
static TAutoConsoleVariable<float> CVarERInteriorFillLux(TEXT("er.InteriorFillLux"),.04f,TEXT("Closed interiors: opposite fill directional light, lux."));
static TAutoConsoleVariable<float> CVarERInteriorBounceLux(TEXT("er.InteriorBounceLux"),.05f,TEXT("Closed interiors: upward bounce light on ceilings and undersides, lux."));
void AERProceduralMap::ConfigureInteriorLighting()
{
    // The shadowless fill keeps surfaces readable after the local lamps go out.
    // Cap the authored skylight so that it does not compete with intact lamps.
    for (TActorIterator<ASkyLight> It(GetWorld()); It; ++It)
    {
        auto* Ambient = It->GetLightComponent();
        Ambient->SetIntensity(FMath::Min(Ambient->Intensity, .05f));
    }
    UDirectionalLightComponent* Key=nullptr;
    for(TActorIterator<ADirectionalLight> It(GetWorld());It;++It)
        if(auto* Light=Cast<UDirectionalLightComponent>(It->GetLightComponent()))
        {
            if(!Key)Key=Light;
            else Light->SetVisibility(false);
        }
    auto Configure=[](UDirectionalLightComponent* Light,const FRotator& Rotation,float Lux)
    {
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetCastShadows(false);Light->SetAffectTranslucentLighting(true);
        Light->SetIntensity(Lux);Light->SetLightColor(FLinearColor::White);
        Light->SetAtmosphereSunLight(false);
        Light->SetWorldRotation(Rotation);Light->SetVisibility(true);
    };
    if(!Key)
    {
        Key=NewObject<UDirectionalLightComponent>(this);AddInstanceComponent(Key);
        Key->SetupAttachment(RootComponent);Key->RegisterComponent();WarehouseLights.Add(Key);
    }
    Configure(Key,FRotator(-58,35,0),CVarERInteriorKeyLux.GetValueOnGameThread());
    Key->SetForwardShadingPriority(1);
    auto Add=[&](const FRotator& Rotation,float Lux)
    {
        auto* Light=NewObject<UDirectionalLightComponent>(this);AddInstanceComponent(Light);
        Light->SetupAttachment(RootComponent);Light->RegisterComponent();WarehouseLights.Add(Light);
        Configure(Light,Rotation,Lux);return Light;
    };
    const auto* Fill=Add(FRotator(-35,215,0),CVarERInteriorFillLux.GetValueOnGameThread());
    const auto* Bounce=Add(FRotator(60,125,0),CVarERInteriorBounceLux.GetValueOnGameThread());
    UE_LOG(LogTemp,Display,TEXT("ER_INTERIOR_LIGHTING key=%.2f fill=%.2f bounce=%.2f"),Key->Intensity,Fill->Intensity,Bounce->Intensity);
}
void AERProceduralMap::ConfigureFloors()
{
    for(auto Ladder:LadderActors)if(Ladder)Ladder->Destroy();
    LadderActors.Reset();
    for(auto& Light:WarehouseLights)if(Light){RemoveInstanceComponent(Light);Light->DestroyComponent();}
    WarehouseLights.Reset();
    if(RidgeBedrock)
    {
        RemoveInstanceComponent(RidgeBedrock);RidgeBedrock->DestroyComponent();
        RidgeBedrock->Rename(*MakeUniqueObjectName(this,UDynamicMeshComponent::StaticClass(),TEXT("DeadRidgeBedrock")).ToString(),nullptr,REN_DontCreateRedirectors|REN_NonTransactional);
        RidgeBedrock=nullptr;
    }
    if(RockField)
    {
        RemoveInstanceComponent(RockField);RockField->DestroyComponent();
        RockField->Rename(*MakeUniqueObjectName(this,UDynamicMeshComponent::StaticClass(),TEXT("DeadRockField")).ToString(),nullptr,REN_DontCreateRedirectors|REN_NonTransactional);
        RockField=nullptr;
    }
    if(AlleyTerrain)
    {
        RemoveInstanceComponent(AlleyTerrain);AlleyTerrain->DestroyComponent();
        AlleyTerrain->Rename(*MakeUniqueObjectName(this,UDynamicMeshComponent::StaticClass(),TEXT("DeadAlleyTerrain")).ToString(),nullptr,REN_DontCreateRedirectors|REN_NonTransactional);
        AlleyTerrain=nullptr;
    }
    for(auto& Mesh:FixedMeshes)
    {
        RemoveInstanceComponent(Mesh); Mesh->DestroyComponent();
        // Free the deterministic name before the replacement group claims it.
        Mesh->Rename(*MakeUniqueObjectName(this, UInstancedStaticMeshComponent::StaticClass(), TEXT("DeadTemplateFixed")).ToString(), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
    }
    FixedMeshes.Empty();FixedCollision->ClearInstances();FenceCollision->ClearInstances();Ceilings->SetHiddenInGame(false);
    for(auto& Metal:FenceMetal)
    {
        RemoveInstanceComponent(Metal);Metal->DestroyComponent();
        Metal->Rename(*MakeUniqueObjectName(this,UDynamicMeshComponent::StaticClass(),TEXT("DeadFenceMetal")).ToString(),nullptr,REN_DontCreateRedirectors|REN_NonTransactional);
    }
    FenceMetal.Empty();
    for(UMeshComponent* PoolSurface:PoolSurfaces)
    {
        RemoveInstanceComponent(PoolSurface);PoolSurface->DestroyComponent();
    }
    PoolSurfaces.Reset();
    if(LayoutConfig.TemplateAsset) {ConfigureTemplateFloors(); return;}
    // A foundation touches the underside of the 20cm interior floor slabs.
    // Its exposed asphalt apron is one walkable step down after an outer breach.
    FVector2D Min=Layout.Corridors[0].Min, Max=Layout.Corridors[0].Max;
    for (const auto& R:Layout.Rooms) { Min.X=FMath::Min(Min.X,R.Min.X);Min.Y=FMath::Min(Min.Y,R.Min.Y);Max.X=FMath::Max(Max.X,R.Max.X);Max.Y=FMath::Max(Max.Y,R.Max.Y); }
    Floor->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics); Floor->SetVisibility(true);
    Floor->SetRelativeLocation(FVector((Min.X+Max.X)*.5f,(Min.Y+Max.Y)*.5f,-30));
    Floor->SetRelativeScale3D(FVector(Max.X-Min.X+400,Max.Y-Min.Y+400,20)/100);
    if (ExteriorFloorSurface) Floor->SetMaterial(0,ExteriorFloorSurface);
    for (auto* Mesh : {TileFloors.Get(),WoodFloors.Get(),Ceilings.Get(),Stairs.Get()}) { Mesh->ClearInstances(); Mesh->SetStaticMesh(BlockMesh); }
    if (FloorSurface) TileFloors->SetMaterial(0,FloorSurface);
    if (WoodFloorSurface) WoodFloors->SetMaterial(0,WoodFloorSurface);
    if (CeilingSurface) Ceilings->SetMaterial(0,CeilingSurface);
    auto Add=[&](const FERLayoutRect& R, UInstancedStaticMeshComponent* Mesh)
    {
        const FVector Center((R.Min.X+R.Max.X)*.5f,(R.Min.Y+R.Max.Y)*.5f,R.Z-10);
        const FVector Scale(R.Max.X-R.Min.X,R.Max.Y-R.Min.Y,20);
        Mesh->AddInstance(FTransform(FQuat::Identity,Center,Scale/100));
        if (bCeilings && R.Level==LayoutConfig.Floors-1) Ceilings->AddInstance(FTransform(FQuat::Identity,FVector(Center.X,Center.Y,R.Z+Config.Height+5),FVector(Scale.X,Scale.Y,10)/100));
    };
    for (const auto& R:Layout.Rooms) Add(R,R.Room%2 ? WoodFloors.Get() : TileFloors.Get());
    for (const auto& R:Layout.Corridors) Add(R,TileFloors);
    if (FloorSurface) Stairs->SetMaterial(0,FloorSurface);
    for (const auto& T:Layout.Steps) Stairs->AddInstance(T);
    for (const auto& T:Layout.StairSupports) Stairs->AddInstance(T);
}
FString AERProceduralMap::GetLayoutStatistics() const
{
    if(LayoutConfig.TemplateAsset) return FString::Printf(TEXT("template=%s rev=%d seed=%d theme=%s arena_m=%.2fx%.2f rooms=%d modules=%d fixed=%d starts=%d/%d candidate=%d"),*LayoutConfig.TemplateAsset->TemplateId,LayoutConfig.TemplateAsset->Revision,LayoutConfig.Seed,*Layout.ThemeName.ToString(),Layout.ArenaSize.X/100,Layout.ArenaSize.Y/100,Layout.Rooms.Num(),Layout.ModuleKinds.Num()*2,Layout.FixedPieces.Num(),Layout.AlphaSpawns.Num(),Layout.OmegaSpawns.Num(),LayoutConfig.MapCandidate);
    return FString::Printf(TEXT("seed=%d rooms=%d corridors=%d openings=%d floors=%d steps=%d"),LayoutConfig.Seed,Layout.Rooms.Num(),Layout.Corridors.Num(),Layout.Openings.Num(),LayoutConfig.Floors,Layout.Steps.Num());
}

SIZE_T AERProceduralMap::GetLayoutBytes() const
{
    SIZE_T Bytes=Layout.FixedPieces.GetAllocatedSize()+Layout.AlphaSpawns.GetAllocatedSize()+Layout.OmegaSpawns.GetAllocatedSize()+Layout.Rooms.GetAllocatedSize()+Layout.Corridors.GetAllocatedSize()+Layout.Walls.GetAllocatedSize()+Layout.Openings.GetAllocatedSize()+Layout.Routes.GetAllocatedSize()+Layout.Panels.GetAllocatedSize()+Layout.Steps.GetAllocatedSize()+Layout.StairSupports.GetAllocatedSize()+Layout.StairRoutes.GetAllocatedSize();
    for(const auto& Route:Layout.StairRoutes) Bytes+=Route.GetAllocatedSize();
    Bytes+=Layout.VillageSideWalls.GetAllocatedSize()+Layout.VillageSideBypasses.GetAllocatedSize();
    for(const auto& Route:Layout.VillageSideBypasses)Bytes+=Route.GetAllocatedSize();
    Bytes+=Layout.VillageBlocks.GetAllocatedSize()+Layout.VillageFloorHoles.GetAllocatedSize()+Layout.VillageUpperLadders.GetAllocatedSize()+Layout.VillageAccessFlights.GetAllocatedSize();
    Bytes+=Layout.VillageClosedGround.GetAllocatedSize()+Layout.VillagePassages.GetAllocatedSize();
    for(const auto& Polygon:Layout.VillageClosedGround)Bytes+=Polygon.GetAllocatedSize();
    for(const auto& Route:Layout.VillagePassages)Bytes+=Route.GetAllocatedSize();
    Bytes+=Layout.FlatGroundQuads.GetAllocatedSize()+Layout.RoomNodes.GetAllocatedSize()+Layout.RoomLinks.GetAllocatedSize()+Layout.RoomShell.GetAllocatedSize()+Layout.RoomLightPoints.GetAllocatedSize();
    for(const auto& Node:Layout.RoomNodes)Bytes+=Node.Polygon.GetAllocatedSize();
    Bytes+=Layout.Bases.GetAllocatedSize()+Layout.ModuleKinds.GetAllocatedSize()+Layout.RoomAccessRoutes.GetAllocatedSize();
    for(const auto* Set:{&Layout.InaccessibleGroundPolygons,&Layout.TownFootprints})
    {Bytes+=Set->GetAllocatedSize();for(const auto& Polygon:*Set)Bytes+=Polygon.GetAllocatedSize();}
    Bytes+=Layout.InaccessibleGround.GetAllocatedSize()+Layout.TownBuildings.GetAllocatedSize()+Layout.TownCourts.GetAllocatedSize()+Layout.TownGates.GetAllocatedSize()+Layout.TownStreetNames.GetAllocatedSize()+Layout.UpperRoute.GetAllocatedSize()+Layout.LowerRoute.GetAllocatedSize();
    for(const auto& Gate:Layout.TownGates)Bytes+=Gate.Passage.GetAllocatedSize();
    for(const auto& Route:Layout.RoomAccessRoutes)Bytes+=Route.GetAllocatedSize();
    Bytes+=Layout.VillageStreams.GetAllocatedSize();
    for(const auto& Stream:Layout.VillageStreams)
        Bytes+=Stream.LowerBank.GetAllocatedSize()+Stream.UpperBank.GetAllocatedSize();
    Bytes+=Layout.VillageRingInner.GetAllocatedSize()+Layout.VillageRingOuter.GetAllocatedSize()+
        Layout.VillageWaterwayTerrainVertices.GetAllocatedSize()+Layout.VillageWaterwayTerrainFaces.GetAllocatedSize();
    Bytes+=Layout.Crags.GetAllocatedSize()+Layout.Boulders.GetAllocatedSize()+Layout.TerrainHeights.GetAllocatedSize()+Layout.TerrainRockBase.GetAllocatedSize();
    Bytes+=Layout.Houses.GetAllocatedSize()+Layout.TerrainPads.GetAllocatedSize()+Layout.PoolWater.GetAllocatedSize()+Layout.Ladders.GetAllocatedSize()+Layout.DistrictTowers.GetAllocatedSize()+Layout.DistrictTowerHeights.GetAllocatedSize();
    for(const auto& House:Layout.Houses)
    {
        Bytes+=House.Entrances.GetAllocatedSize()+House.EntranceFaces.GetAllocatedSize()+House.RoofMouths.GetAllocatedSize();
        for(const auto& Entry:House.Entrances)Bytes+=Entry.GetAllocatedSize();
    }
    for(const auto& Route:Layout.RoofTransfers)Bytes+=Route.GetAllocatedSize();
    Bytes+=Layout.UnderpassRamps.GetAllocatedSize()+Layout.UnderpassBreaches.GetAllocatedSize()+Layout.LowCovers.GetAllocatedSize()+Layout.UnderpassRoute.GetAllocatedSize()+Layout.UnderpassApproach.GetAllocatedSize();
    for(const auto* Routes:{&Layout.RooftopRoutes,&Layout.GroundRoutes,&Layout.DistrictRoutes,&Layout.RockScrambles})
    {Bytes+=Routes->GetAllocatedSize();for(const auto& Route:*Routes)Bytes+=Route.GetAllocatedSize();}
    Bytes+=Layout.CrossingRoutes.GetAllocatedSize()+Layout.ClimbPoints.GetAllocatedSize();
    Bytes+=Layout.CoverSites.GetAllocatedSize()+Layout.Containers.GetAllocatedSize()+Layout.SecondaryStructures.GetAllocatedSize()+Layout.CoverAngles.GetAllocatedSize()+Layout.WallAccessFlights.GetAllocatedSize()+Layout.WallBridges.GetAllocatedSize();
    for(const auto& Route:Layout.CrossingRoutes)Bytes+=Route.GetAllocatedSize();
    for (const auto& Route:Layout.Routes) Bytes+=Route.GetAllocatedSize();
    return Bytes;
}

void AERProceduralMap::ConfigureTemplateFloors()
{
    const auto* Template=LayoutConfig.TemplateAsset.Get();const FVector Size=Layout.ArenaSize;
    bool OutdoorSky=false;
    switch(Template->Archetype)
    {
    case EERMapArchetype::CentralBuilding:
    case EERMapArchetype::Village:
    case EERMapArchetype::UrbanTown:
    case EERMapArchetype::Wall:
    case EERMapArchetype::City:
    case EERMapArchetype::LittleTown:
    case EERMapArchetype::Ramelle:
    case EERMapArchetype::Turnpike:
    case EERMapArchetype::Twbb:
    case EERMapArchetype::Ruins:
    case EERMapArchetype::Rocky:
    case EERMapArchetype::MiddleEasternAlleys:
    case EERMapArchetype::FireTraining:
    {
        const FString GroundName=GetNameSafe(Layout.GroundSurface);
        FLinearColor Tint(.20f,.19f,.16f);
        UMaterialInterface* HorizonSurface=nullptr;
        if(GroundName.Contains(TEXT("Snow")))Tint=FLinearColor(.62f,.66f,.69f);
        else if((Template->Archetype==EERMapArchetype::Village || GroundName.Contains(TEXT("Grass"))) &&
            FApp::CanEverRender() && GetNetMode()!=NM_DedicatedServer)
        {
            Tint=FLinearColor(.17f,.21f,.11f);
            HorizonSurface=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/EclipseRecoil/Art/OutdoorBackdrop/M_OutdoorGrass.M_OutdoorGrass"));
        }
        else if(Template->Archetype==EERMapArchetype::MiddleEasternAlleys || GroundName.Contains(TEXT("Sand")))Tint=FLinearColor(.39f,.29f,.17f);
        OutdoorSky=EROutdoorBackdrop::Apply(*this,uint32(LayoutConfig.Seed),Tint,HorizonSurface,LayoutConfig.OutdoorLighting);
        break;
    }
    default: break;
    }
    const bool Reference=!Layout.ReferenceFinish.IsEmpty();
    const bool GeneratedGround=Reference || Layout.GradedTerrain || !Layout.FlatGroundQuads.IsEmpty();
    Floor->SetStaticMesh(GeneratedGround ? nullptr:BlockMesh.Get());Floor->SetRelativeLocation(FVector(0,0,-10));Floor->SetRelativeScale3D(FVector(Size.X+40,Size.Y+40,20)/100);
    Floor->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);Floor->SetVisibility(true);
    if(auto* Surface=Layout.GroundSurface ? Layout.GroundSurface:FloorSurface.Get())Floor->SetMaterial(0,Surface);
    if(GeneratedGround)
    {
        AlleyTerrain=NewObject<UERMapMeshComponent>(this,TEXT("AlleyTerrain"));AddInstanceComponent(AlleyTerrain);
        AlleyTerrain->SetMobility(EComponentMobility::Movable);AlleyTerrain->SetNetAddressable();AlleyTerrain->SetupAttachment(RootComponent);
        AlleyTerrain->SetCanEverAffectNavigation(false);AlleyTerrain->SetDeferredCollisionUpdatesEnabled(true,false);
        AlleyTerrain->SetComplexAsSimpleCollisionEnabled(true,false);AlleyTerrain->SetCollisionProfileName(TEXT("BlockAll"));
        AlleyTerrain->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
        AlleyTerrain->SetMaterial(0,Layout.GroundSurface);AlleyTerrain->RegisterComponent();
        if(Reference)ERAlleyReference::Realize(AlleyTerrain,Layout);
        else if(!Layout.FlatGroundQuads.IsEmpty())ERProcedural::BuildFlatGround(AlleyTerrain,Layout);
        else if(!Layout.TerrainHeights.IsEmpty())ERProcedural::BuildTerrainField(AlleyTerrain,Layout);else if(Layout.CircularArena)ERProcedural::BuildCentralTerrain(AlleyTerrain,Layout);else if(Template->Archetype==EERMapArchetype::Village)ERProcedural::BuildVillageTerrain(AlleyTerrain,Layout);else ERProcedural::BuildAlleyTerrain(AlleyTerrain,Layout);
    }
    if(!Layout.TerrainRockBase.IsEmpty())
    {
        RidgeBedrock=NewObject<UERMapMeshComponent>(this,TEXT("RidgeBedrock"));
        RidgeBedrock->SetMobility(EComponentMobility::Movable);RidgeBedrock->SetNetAddressable();
        AddInstanceComponent(RidgeBedrock);RidgeBedrock->SetupAttachment(RootComponent);
        RidgeBedrock->SetCanEverAffectNavigation(false);RidgeBedrock->SetDeferredCollisionUpdatesEnabled(true,false);
        RidgeBedrock->SetComplexAsSimpleCollisionEnabled(true,false);RidgeBedrock->SetCollisionProfileName(TEXT("BlockAll"));
        RidgeBedrock->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
        RidgeBedrock->RegisterComponent();ERProcedural::BuildTerrainField(RidgeBedrock,Layout,true);
    }
    if(!Layout.Boulders.IsEmpty() || !Layout.Crags.IsEmpty())
    {
        // One mesh for every boulder and crag: what is seen is what blocks, for pawns and rounds alike.
        RockField=NewObject<UERMapMeshComponent>(this,TEXT("RockField"));AddInstanceComponent(RockField);
        RockField->SetMobility(EComponentMobility::Movable);RockField->SetNetAddressable();RockField->SetupAttachment(RootComponent);
        RockField->SetCanEverAffectNavigation(false);RockField->SetDeferredCollisionUpdatesEnabled(true,false);
        RockField->SetComplexAsSimpleCollisionEnabled(true,false);RockField->SetCollisionProfileName(TEXT("BlockAll"));
        RockField->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
        if(Layout.BoulderSurface)RockField->SetMaterial(0,Layout.BoulderSurface);
        RockField->RegisterComponent();ERProcedural::BuildBoulders(RockField,Layout);
    }
    for(auto* Mesh:{TileFloors.Get(),WoodFloors.Get(),Ceilings.Get(),Stairs.Get()}){Mesh->ClearInstances();Mesh->SetStaticMesh(BlockMesh);}
    FixedCollision->SetStaticMesh(BlockMesh);
    FenceCollision->SetStaticMesh(BlockMesh);
    UInstancedStaticMeshComponent* FenceModules=nullptr;
    const bool FireTraining=Template->Archetype==EERMapArchetype::FireTraining;
    if(auto* Module=FireTraining ? nullptr:Template->CentralBuilding.FenceModule.Get())
    {
#if WITH_EDITOR
        // First editor load may still be building the imported collision mesh.
        // The barrier must be ready for queries as soon as the layout is ready.
        FStaticMeshCompilingManager::Get().FinishCompilation({Module});
#endif
        if(auto* Body=Module->GetBodySetup())Body->CreatePhysicsMeshes();
        FenceModules=NewObject<UInstancedStaticMeshComponent>(this,TEXT("IndustrialFenceModules"));
        AddInstanceComponent(FenceModules);FenceModules->SetMobility(EComponentMobility::Movable);
        FenceModules->SetNetAddressable();FenceModules->SetupAttachment(RootComponent);
        FenceModules->SetStaticMesh(Module);FenceModules->SetCanEverAffectNavigation(false);
        FenceModules->SetCollisionProfileName(TEXT("BlockAll"));
        FenceModules->SetCollisionResponseToChannel(ECC_Pawn,ECR_Ignore);
        FenceModules->SetCollisionResponseToChannel(ECC_WorldDynamic,ECR_Ignore);
        if(auto* Steel=(Layout.ThemeMetalDetails ? Layout.ThemeMetalDetails:Layout.ThemeIndex!=INDEX_NONE ? Layout.ThemeMaterials[uint8(EERBlockMaterial::Metal)]:FireTraining ? Template->FireTraining.SteelSurface.Get():Template->CentralBuilding.SteelSurface.Get()))FenceModules->SetMaterial(0,Steel);
        FenceModules->RegisterComponent();FixedMeshes.Add(FenceModules);
    }
    UE::Geometry::FDynamicMesh3 Metal;Metal.EnableAttributes();
    auto FlushMetal=[&]()
    {
        if(Metal.TriangleCount()==0)return;
        // Bound each cooked mesh well below Unreal's complex-collision limit.
        // Cooking is synchronous, so no client can open a gate on missing wire.
        auto* Part=NewObject<UERMapMeshComponent>(this,*FString::Printf(TEXT("IndustrialFenceMetal_%d"),FenceMetal.Num()));
        AddInstanceComponent(Part);Part->SetMobility(EComponentMobility::Movable);Part->SetNetAddressable();
        Part->SetupAttachment(RootComponent);Part->SetCanEverAffectNavigation(false);
        Part->SetDeferredCollisionUpdatesEnabled(true,false);Part->SetComplexAsSimpleCollisionEnabled(true,false);
        Part->SetCollisionProfileName(TEXT("BlockAll"));
        Part->SetCollisionResponseToChannel(ECC_Pawn,ECR_Ignore);Part->SetCollisionResponseToChannel(ECC_WorldDynamic,ECR_Ignore);
        Part->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
        Part->SetMaterial(0,Layout.ThemeMetalDetails ? Layout.ThemeMetalDetails:Layout.ThemeIndex!=INDEX_NONE ? Layout.ThemeMaterials[uint8(EERBlockMaterial::Metal)]:Template->CentralBuilding.SteelSurface ? Template->CentralBuilding.SteelSurface.Get():MaterialCatalog->Find(EERBlockMaterial::Metal)->Surface.Get());
        Part->RegisterComponent();Part->SetMesh(MoveTemp(Metal));Part->UpdateCollision(false);FenceMetal.Add(Part);
        Metal=UE::Geometry::FDynamicMesh3();Metal.EnableAttributes();
    };
    Ceilings->SetHiddenInGame(Template->RoofMesh!=nullptr || Template->Archetype==EERMapArchetype::FireTraining);
    if(auto* Finish=Layout.ThemeCeiling ? Layout.ThemeCeiling:CeilingSurface.Get())Ceilings->SetMaterial(0,Finish);
    if(bCeilings && !FireTraining && !Reference)Ceilings->AddInstance(FTransform(FQuat::Identity,FVector(0,0,Size.Z+10),FVector(Size.X+40,Size.Y+40,20)/100));
    TMap<UInstancedStaticMeshComponent*,UInstancedStaticMeshComponent*> BoxVisuals;
    for(const auto& Piece:Layout.FixedPieces)
    {
        if(OutdoorSky && Template->Archetype==EERMapArchetype::Village &&
            Piece.VisualOnly && Piece.Mesh==Template->Village.SkyDomeMesh)continue;
        if(Template->Archetype==EERMapArchetype::Village && Piece.VisualOnly && GetNetMode()==NM_DedicatedServer)continue;
        if(Piece.Roof && !bCeilings && !FireTraining && Template->Archetype!=EERMapArchetype::UrbanTown && Template->Archetype!=EERMapArchetype::Wall && Template->Archetype!=EERMapArchetype::Twbb && !IsUrbanDistrict(Template->Archetype))continue;
        if(Piece.CollisionOnly){(Piece.PawnBarrier ? FenceCollision:FixedCollision)->AddInstance(Piece.Transform);continue;}
        if(Piece.PawnBarrier)
        {
            FenceCollision->AddInstance(Piece.Transform);
            if(FenceModules)
            {
                TArray<FTransform> Instances;
                ERIndustrialFence::ModuleTransforms(Piece,FenceModules->GetStaticMesh()->GetBoundingBox(),Instances);
                for(const auto& Instance:Instances)FenceModules->AddInstance(Instance);
                continue;
            }
            ERIndustrialFence::Append(Piece,Metal);
            if(Metal.TriangleCount()>=50000)FlushMetal();
            continue;
        }
        UStaticMesh* Asset=Piece.Mesh ? Piece.Mesh:BlockMesh.Get();
        auto* Surface=Piece.Surface ? Piece.Surface:MaterialCatalog->Find(Piece.Material)->Surface.Get();
        auto* ExpectedSurface=Piece.Surface ? Piece.Surface:(Piece.Mesh ? Asset->GetMaterial(0):Surface);
        UInstancedStaticMeshComponent* Group=nullptr;
        const bool Visual=(!Piece.MeshCollision && Piece.Mesh) || Piece.VisualOnly || Piece.PawnBarrier;
        for(auto& Existing:FixedMeshes)if(Existing->GetStaticMesh()==Asset && Existing->ComponentHasTag(TEXT("ERTemplateRoof"))==Piece.Roof && Existing->ComponentHasTag(TEXT("ERTemplateVisual"))==Visual && Existing->GetMaterial(0)==ExpectedSurface){Group=Existing;break;}
        if(!Group)
        {
            // Groups are created in FixedPieces order, identical on host and clients:
            // pawns stand on them, so corrections carry them by name.
            Group=NewObject<UInstancedStaticMeshComponent>(this,*FString::Printf(TEXT("TemplateFixed_%d"),FixedMeshes.Num()));AddInstanceComponent(Group);Group->SetMobility(EComponentMobility::Movable);
            Group->SetNetAddressable();
            Group->SetupAttachment(RootComponent);Group->SetStaticMesh(Asset);Group->SetCollisionProfileName(Visual ? TEXT("NoCollision"):TEXT("BlockAll"));
            if(Visual)Group->ComponentTags.Add(TEXT("ERTemplateVisual"));
            if(Visual && Template->Archetype==EERMapArchetype::Village)
            {Group->SetCastShadow(false);if(Piece.Mesh && !Piece.Mesh->GetName().Contains(TEXT("SkyDome")))Group->SetCullDistances(7000,12000);}
            if(Piece.Roof)Group->ComponentTags.Add(TEXT("ERTemplateRoof"));
            Group->SetCanEverAffectNavigation(false);
            if(Piece.Surface)for(int32 Slot=0;Slot<FMath::Max(1,Asset->GetStaticMaterials().Num());++Slot)Group->SetMaterial(Slot,Surface);
            else if(!Piece.Mesh && Surface)Group->SetMaterial(0,Surface);
            Group->RegisterComponent();FixedMeshes.Add(Group);
        }
        FTransform T=Piece.Transform;
        if(Piece.Mesh)
        {
            const FBox Box=Asset->GetBoundingBox();const FQuat MeshRotation=Piece.MeshRotation.Quaternion(),Rotation=T.GetRotation()*MeshRotation;
            const FVector Scale=MeshRotation.UnrotateVector(T.GetScale3D()*100).GetAbs()/Box.GetSize();
            const FVector ReflectedScale=Piece.ReflectedGeometry ? Scale*FVector(1,-1,1):Scale;
            T.SetRotation(Rotation);T.SetScale3D(ReflectedScale);T.AddToTranslation(-Rotation.RotateVector(Box.GetCenter()*ReflectedScale));
            if(!Piece.VisualOnly && !Piece.PawnBarrier && !Piece.MeshCollision)FixedCollision->AddInstance(Piece.Transform);
        }
        if(!Piece.Mesh && FApp::CanEverRender() && GetNetMode()!=NM_DedicatedServer)
        {
            if(Visual)T=ERPanelRender::Box(T,Piece.Material);
            else
            {
                // Keep the original named movement base and every collision instance
                // exact. Append render groups only after all network names are assigned.
                auto*& Display=BoxVisuals.FindOrAdd(Group);
                if(!Display)
                {
                    Display=NewObject<UInstancedStaticMeshComponent>(this);
                    AddInstanceComponent(Display);
                    Display->SetupAttachment(RootComponent);
                    Display->SetMobility(EComponentMobility::Movable);
                    Display->SetStaticMesh(Asset);
                    Display->SetMaterial(0,Group->GetMaterial(0));
                    Display->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    Display->SetCanEverAffectNavigation(false);
                    if(Piece.Roof)Display->ComponentTags.Add(TEXT("ERTemplateRoof"));
                    Group->SetHiddenInGame(true);
                    Group->SetCastShadow(false);
                    Group->SetAffectDistanceFieldLighting(false);
                }
                Display->AddInstance(ERPanelRender::Box(T,Piece.Material));
            }
        }
        Group->AddInstance(T);
    }
    for(const auto& Pair:BoxVisuals)
    {
        Pair.Value->RegisterComponent();
        FixedMeshes.Add(Pair.Value);
    }
    FlushMetal();
    if(!Layout.PoolWater.IsEmpty() && PoolWaterSurface && GetNetMode()!=NM_DedicatedServer)
    {
        auto* Water=NewObject<UDynamicMeshComponent>(this);
        AddInstanceComponent(Water);Water->SetupAttachment(RootComponent);
        Water->SetCollisionProfileName(TEXT("NoCollision"));
        Water->SetCanEverAffectNavigation(false);Water->SetCastShadow(false);
        Water->SetMaterial(0,PoolWaterSurface);
        Water->ComponentTags.Add(TEXT("ERTemplateVisual"));
        if(Layout.FeatureNames.Contains(TEXT("VillaWaterfront")))ERProcedural::BuildWaterfrontSurface(Water,Layout);
        else ERProcedural::BuildWaterSurface(Water,Layout);
        Water->RegisterComponent();PoolSurfaces.Add(Water);
    }
    if (FireTraining && !OutdoorSky && GetNetMode() != NM_DedicatedServer &&
        GetWorld()->IsGameWorld() && CVarERInteriorLights.GetValueOnGameThread() != 0)
        ConfigureInteriorLighting();
    for(const auto& Desc:Layout.Ladders)
    {
        FActorSpawnParameters Params;Params.Owner=this;
        auto* Ladder=GetWorld()->SpawnActor<AERLadder>(AERLadder::StaticClass(),Desc.Frame*GetActorTransform(),Params);
        if(Ladder){Ladder->Height=Desc.Height;Ladder->DeckHeight=Desc.DeckHeight;LadderActors.Add(Ladder);}
    }
    if(HasAuthority() && Layout.Routes.Num()>1 && (Template->Archetype==EERMapArchetype::CentralBuilding || Template->Archetype==EERMapArchetype::MiddleEasternAlleys || Template->Archetype==EERMapArchetype::FireTraining || Template->Archetype==EERMapArchetype::Village || Template->Archetype==EERMapArchetype::UrbanTown || Template->Archetype==EERMapArchetype::Rocky || Template->Archetype==EERMapArchetype::Ruins || Template->Archetype==EERMapArchetype::Wall || Template->Archetype==EERMapArchetype::Twbb || IsUrbanDistrict(Template->Archetype)))
    {
        // Crossing rules have different route lengths. Never leave saved
        // placeholder points at the origin or feed bots obsolete waypoints.
        TSet<int32> Existing;
        for(TActorIterator<AERBotPatrolPoint> It(GetWorld());It;++It)
        {
            if(!Layout.Routes[1].IsValidIndex(It->RouteIndex) || Existing.Contains(It->RouteIndex)){It->Destroy();continue;}
            Existing.Add(It->RouteIndex);
            It->GetRootComponent()->SetMobility(EComponentMobility::Movable);
            It->SetActorLocation(GetActorTransform().TransformPosition(Layout.Routes[1][It->RouteIndex]));
            It->AcceptanceRadius=Layout.TownGates.IsEmpty() ? 20:10;
        }
        for(int32 I=0;I<Layout.Routes[1].Num();++I)if(!Existing.Contains(I))
        {
            auto* Point=GetWorld()->SpawnActor<AERBotPatrolPoint>(GetActorTransform().TransformPosition(Layout.Routes[1][I]),FRotator::ZeroRotator);
            Point->RouteIndex=I;Point->AcceptanceRadius=Layout.TownGates.IsEmpty() ? 20:10;
        }
    }
    else if(HasAuthority() && Layout.Routes.Num()>1)
        for(TActorIterator<AERBotPatrolPoint> It(GetWorld());It;++It)
            if(Layout.Routes[1].IsValidIndex(It->RouteIndex))
            {
                It->GetRootComponent()->SetMobility(EComponentMobility::Movable);
                It->SetActorLocation(GetActorTransform().TransformPosition(Layout.Routes[1][It->RouteIndex]));
                // Tight doglegs must be reached before turning; the ordinary
                // 90cm patrol radius would cut across a wooden leaf.
                if(!Layout.TownGates.IsEmpty())It->AcceptanceRadius=10;
            }
}
uint32 AERProceduralMap::GetTemplateGeometryDigest() const
{
    if(!LayoutConfig.TemplateAsset)return 0;
    uint32 H=GetTypeHash(LayoutConfig.TemplateAsset->Revision);
    H=HashCombine(H,GetTypeHash(LayoutConfig.ExpectedTeamSize));
    if(LayoutConfig.MapCandidate)H=HashCombine(H,GetTypeHash(LayoutConfig.MapCandidate));
    H=HashCombine(H,GetTypeHash(Layout.ThemeIndex));H=HashCombine(H,GetTypeHash(Layout.ThemeRevision));
    if(const auto* Themes=LayoutConfig.TemplateAsset->ThemeLibrary.Get())if(const auto* Shared=Themes->SharedSurfaces.Get())
    {H=HashCombine(H,GetTypeHash(Shared->Revision));H=HashCombine(H,FCrc::StrCrc32(*Shared->GetPathName()));}
    H=HashCombine(H,FCrc::StrCrc32(*Layout.ThemeName.ToString()));
    for(auto* M:Layout.ThemeMaterials)H=HashCombine(H,FCrc::StrCrc32(*M->GetPathName()));
    if(Layout.ThemeCeiling)H=HashCombine(H,FCrc::StrCrc32(*Layout.ThemeCeiling->GetPathName()));
    if(Layout.ThemeMetalDetails)H=HashCombine(H,FCrc::StrCrc32(*Layout.ThemeMetalDetails->GetPathName()));
    H=HashCombine(H,FCrc::StrCrc32(*LayoutConfig.TemplateAsset->TemplateId));
    H=HashCombine(H,GetTypeHash(uint8(LayoutConfig.TemplateAsset->Archetype)));
    const auto* Template=LayoutConfig.TemplateAsset.Get();
    if(auto* Module=Template->Archetype==EERMapArchetype::FireTraining ? nullptr:Template->CentralBuilding.FenceModule.Get())
    {
        H=HashCombine(H,FCrc::StrCrc32(*Module->GetPathName()));
        if(Module->GetBodySetup())H=HashCombine(H,GetTypeHash(Module->GetBodySetup()->BodySetupGuid));
    }
    if(Layout.GroundSurface)H=HashCombine(H,FCrc::StrCrc32(*Layout.GroundSurface->GetPathName()));
    auto MixVector=[&](FVector V){for(int32 I=0;I<3;++I)H=HashCombine(H,GetTypeHash(FMath::RoundToInt(V[I]*100)));};
    H=HashCombine(H,GetTypeHash(Layout.CircularArena));H=HashCombine(H,GetTypeHash(uint8(Layout.LayoutSymmetry)));
    H=HashCombine(H,GetTypeHash(Layout.CentralHill));MixVector(Layout.HillCenter);
    MixVector(FVector(Layout.HillHeight,Layout.HillPlateau,Layout.HillFalloff));
    H=HashCombine(H,GetTypeHash(Layout.CentralShape));H=HashCombine(H,GetTypeHash(uint8(Layout.CrossingRule)));
    for(const auto& Foot:Layout.CentralFootprints){MixVector(Foot.Min);MixVector(Foot.Max);}
    for(const auto& Foot:Layout.InaccessibleGround){MixVector(Foot.Min);MixVector(Foot.Max);}
    for(const auto* Set:{&Layout.InaccessibleGroundPolygons,&Layout.TownFootprints})
    {H=HashCombine(H,GetTypeHash(Set->Num()));for(const auto& Polygon:*Set){H=HashCombine(H,GetTypeHash(Polygon.Num()));for(const auto& Point:Polygon)MixVector(Point);}}
    for(const auto& Entrance:Layout.CentralEntrances){MixVector(Entrance.GetLocation());MixVector(Entrance.GetRotation().GetForwardVector());}
    for(const auto& Cover:Layout.CoverSites)if(Cover.FiringStair!=INDEX_NONE){H=HashCombine(H,GetTypeHash(Cover.FiringStair));MixVector(Cover.FiringPosition);}
    for(const FVector& Vertex:Layout.FlatGroundQuads)MixVector(Vertex);
    MixVector(Layout.ArenaSize);H=HashCombine(H,GetTypeHash(bCeilings));H=HashCombine(H,GetTypeHash(uint8(LayoutConfig.TemplateAsset->Symmetry)));
    for(const auto& P:Layout.FixedPieces)
    {
        H=HashCombine(H,GetTypeHash(P.PawnBarrier));
        H=HashCombine(H,GetTypeHash(P.MeshCollision));
        H=HashCombine(H,GetTypeHash(P.CollisionOnly));
        if(P.PawnBarrier)H=HashCombine(H,ERIndustrialFence::GeometryVersion);
        H=HashCombine(H,GetTypeHash(P.ReflectedGeometry));
        MixVector(P.Transform.GetLocation());MixVector(P.Transform.GetScale3D());MixVector(FVector(P.MeshRotation.Pitch,P.MeshRotation.Yaw,P.MeshRotation.Roll));H=HashCombine(H,GetTypeHash(P.Roof));H=HashCombine(H,GetTypeHash(P.VisualOnly));H=HashCombine(H,GetTypeHash(uint8(P.Material)));
        MixVector(P.Transform.GetRotation().GetForwardVector());
        if(P.Surface)H=HashCombine(H,FCrc::StrCrc32(*P.Surface->GetPathName()));
        H=HashCombine(H,FCrc::StrCrc32(P.Mesh ? *P.Mesh->GetPathName():TEXT("cube")));
        if(P.Mesh && P.Mesh->GetBodySetup())H=HashCombine(H,GetTypeHash(P.Mesh->GetBodySetup()->BodySetupGuid));
    }
    for(const auto& B:Layout.Boulders)
    {MixVector(B.Center);MixVector(B.Radii);H=HashCombine(H,GetTypeHash(B.Yaw));H=HashCombine(H,GetTypeHash(B.Shape));H=HashCombine(H,GetTypeHash(B.Reflected));}
    for(const auto& Crag:Layout.Crags)
    {
        MixVector(Crag.Center);MixVector(Crag.Half);MixVector(FVector(Crag.Yaw,Crag.Skin,0));
        H=HashCombine(H,GetTypeHash(Crag.Shape));H=HashCombine(H,GetTypeHash(Crag.Reflected));
        H=HashCombine(H,GetTypeHash(Crag.Arch));
    }
    if(!Layout.TerrainHeights.IsEmpty())
    {
        H=HashCombine(H,GetTypeHash(Layout.TerrainColumns));MixVector(FVector(Layout.TerrainOrigin,Layout.TerrainCell));
        H=HashCombine(H,FCrc::MemCrc32(Layout.TerrainHeights.GetData(),Layout.TerrainHeights.Num()*sizeof(int16)));
        if(!Layout.TerrainRockBase.IsEmpty())
            H=HashCombine(H,FCrc::MemCrc32(Layout.TerrainRockBase.GetData(),Layout.TerrainRockBase.Num()*sizeof(int16)));
        for(const auto* Paths:{&Layout.RoomAccessRoutes,&Layout.StairRoutes,&Layout.CrossingRoutes})for(const auto& Route:*Paths)for(const auto& P:Route)MixVector(P);
        if(Layout.RockyCoverOnly)
            for(const auto* Paths:{&Layout.RooftopRoutes,&Layout.RockScrambles})for(const auto& Route:*Paths)for(const auto& P:Route)MixVector(P);
        for(const auto& Ladder:Layout.Ladders){MixVector(Ladder.Frame.GetLocation());MixVector(Ladder.Frame.GetRotation().GetForwardVector());MixVector(FVector(Ladder.Height,Ladder.DeckHeight,0));}
        for(const auto& Deck:Layout.ElevatedDecks){MixVector(Deck.Min);MixVector(Deck.Max);}
    }
    if(Layout.BoulderSurface)H=HashCombine(H,FCrc::StrCrc32(*Layout.BoulderSurface->GetPathName()));
    for(const auto* Starts:{&Layout.AlphaSpawns,&Layout.OmegaSpawns})for(const auto& P:*Starts){MixVector(P.GetLocation());MixVector(P.GetRotation().GetForwardVector());}
    for(const auto& Zone:Layout.SpawnZones)
    {
        H=HashCombine(H,GetTypeHash(Zone.Team));H=HashCombine(H,GetTypeHash(Zone.FirstStart));H=HashCombine(H,GetTypeHash(Zone.StartCount));MixVector(Zone.Center);
        for(const auto& Point:Zone.ExitRoute)MixVector(Point);
    }
    for(const auto& Route:Layout.Routes)for(const auto& P:Route)MixVector(P);
    if(LayoutConfig.TemplateAsset->Archetype==EERMapArchetype::FireTraining)
    {
        H=HashCombine(H,GetTypeHash(Layout.WarehouseCatwalkVariant));MixVector(FVector(Layout.WarehouseWidth,Layout.WarehouseLength,Layout.IndoorCeiling));
        H=HashCombine(H,GetTypeHash(Layout.WarehouseBays));H=HashCombine(H,GetTypeHash(Layout.WarehouseBands));
        H=HashCombine(H,GetTypeHash(Layout.LayoutAttempt));H=HashCombine(H,GetTypeHash(Layout.WarehouseNaves));
        for(const auto& P:Layout.Plazas){MixVector(P.Min);MixVector(P.Max);}H=HashCombine(H,GetTypeHash(FMath::RoundToInt(Layout.WarehouseWidth)));
        for(const auto* Boxes:{&Layout.ElevatedDecks,&Layout.OverheadClosures})for(const auto& P:*Boxes){MixVector(P.Min);MixVector(P.Max);}
        for(const auto& Ladder:Layout.Ladders){MixVector(Ladder.Frame.GetLocation());MixVector(Ladder.Frame.GetRotation().GetForwardVector());MixVector(FVector(Ladder.Height,Ladder.DeckHeight,0));}
        for(const auto* Paths:{&Layout.RoomAccessRoutes,&Layout.StairRoutes,&Layout.CrossingRoutes})for(const auto& Route:*Paths)for(const auto& P:Route)MixVector(P);
    }
    if(Layout.CircularArena || IsUrbanDistrict(Template->Archetype))
    {
        for(const auto& Pad:Layout.TerrainPads){MixVector(Pad.Min);MixVector(Pad.Max);}
        for(const auto& Ladder:Layout.Ladders)
        {
            MixVector(Ladder.Frame.GetLocation());
            MixVector(Ladder.Frame.GetRotation().GetForwardVector());
            MixVector(FVector(Ladder.Height,Ladder.DeckHeight,0));
        }
    }
    for(const auto& Water:Layout.PoolWater){MixVector(Water.Min);MixVector(Water.Max);}
    for(const auto& Stream:Layout.VillageStreams)
        for(const auto* Bank:{&Stream.LowerBank,&Stream.UpperBank})
            for(const auto& Point:*Bank)MixVector(FVector(Point,Stream.Surface));
    for(const auto* Bank:{&Layout.VillageRingInner,&Layout.VillageRingOuter})
        for(const auto& Point:*Bank)MixVector(FVector(Point,0));
    for(const auto& Knot:Layout.VillageTerrainProfile)MixVector({Knot.X,Knot.Y,0});
    if(LayoutConfig.TemplateAsset->Town.Enabled)
    {
        H=HashCombine(H,GetTypeHash(Layout.GradedTerrain));
        H=HashCombine(H,GetTypeHash(Layout.SeededDistrict));
        H=HashCombine(H,GetTypeHash(Layout.DistrictAccesses));H=HashCombine(H,GetTypeHash(Layout.DistrictBends));
        H=HashCombine(H,GetTypeHash(Layout.DistrictWallCount));
        H=HashCombine(H,GetTypeHash(Layout.DistrictWallOffset));H=HashCombine(H,GetTypeHash(Layout.DistrictOpenHalfDepth));
        H=HashCombine(H,GetTypeHash(Layout.UnderpassAxis));H=HashCombine(H,GetTypeHash(Layout.CentralLowCovers));
        for(const auto& R:Layout.UnderpassRamps){MixVector(R.Bounds.Min);MixVector(R.Bounds.Max);MixVector(R.Entry);MixVector(R.Exit);}
        for(const auto* Bounds:{&Layout.UnderpassBreaches,&Layout.LowCovers})for(const auto& P:*Bounds){MixVector(P.Min);MixVector(P.Max);}
        for(const auto& P:Layout.UnderpassRoute)MixVector(P);
        for(const auto& Tower:Layout.DistrictTowers){MixVector(Tower.GetLocation());MixVector(Tower.GetRotation().GetForwardVector());}
        for(float Height:Layout.DistrictTowerHeights)H=HashCombine(H,GetTypeHash(Height));
        for(const auto& Route:Layout.DistrictRoutes)for(const auto& P:Route)MixVector(P);
        for(const auto& P:Layout.TerrainPads){MixVector(P.Min);MixVector(P.Max);}
        for(const auto* Routes:{&Layout.RooftopRoutes,&Layout.GroundRoutes})for(const auto& Route:*Routes)for(const auto& P:Route)MixVector(P);
        for(const auto& House:Layout.Houses)
        {
            H=HashCombine(H,FCrc::StrCrc32(*House.StructureName.ToString()));
            H=HashCombine(H,GetTypeHash(House.RimHeight));
            for(const auto& Mouth:House.RoofMouths)MixVector(Mouth);
            for(const auto& Route:House.Entrances)for(const auto& P:Route)MixVector(P);
        }
        for(const auto& Route:Layout.RoofTransfers)for(const auto& P:Route)MixVector(P);
        MixVector(Layout.TownCrossing);
        for(const auto* Paths:{&Layout.RoomAccessRoutes,&Layout.StairRoutes})for(const auto& Route:*Paths)for(const auto& P:Route)MixVector(P);
        for(const auto& P:Layout.UpperRoute)MixVector(P);
        for(const auto& G:Layout.TownGates){MixVector(G.Frame.GetLocation());MixVector(FVector(G.Gap,G.Width,G.Angle));for(const auto& P:G.Passage)MixVector(P);}
    }
    return H;
}

bool AERProceduralMap::IsClimbableRock(const UPrimitiveComponent* Surface,const FVector& WorldPoint) const
{
    if(!IsMapReady() || !Layout.RockyCoverOnly || !Surface || (Surface!=RockField && Surface!=RidgeBedrock && !Surface->ComponentHasTag(TEXT("ERRockyStone"))))
        return false;

    const FVector Local=GetActorTransform().InverseTransformPosition(WorldPoint);
    // Keep the entire irregular boundary wall outside the climbable area.
    const double InteriorRadius=Layout.ArenaSize.X*.5-550.;
    return Local.SizeSquared2D()<FMath::Square(InteriorRadius);
}

float AERProceduralMap::WaterDepthAt(const FVector& WorldFeet) const
{
    const FVector P=GetActorTransform().InverseTransformPosition(WorldFeet);
    if(Layout.FeatureNames.Contains(TEXT("VillaWaterfront")) &&
        FMath::Square(P.X/(Layout.ArenaSize.X*.5-20))+FMath::Square(P.Y/(Layout.ArenaSize.Y*.5-20))>1)
        return 0.f;
    if(Layout.VillageGeography)
    {
        const FVector2D XY(P);
        if(ERProcedural::VillageGeographyWaterDepth(Layout,XY)<=0)return 0.f;
        const double Depth=Layout.PoolWater[0].Max.Z-P.Z;
        return Depth>=0 && Depth<=105 ? float(Depth):0.f;
    }
    if(!Layout.VillageStreams.IsEmpty())
    {
        const auto* Stream=ERProcedural::VillageStreamAt(Layout,FVector2D(P));
        if(!Stream)return 0.f;
        const double Depth=Stream->Surface-P.Z;
        return Depth>=0 && Depth<=105 ? float(Depth):0.f;
    }
    if(!Layout.VillageRingInner.IsEmpty())
    {
        const float Depth=float(Layout.PoolWater[0].Max.Z-P.Z);
        return Depth>=0.f && Depth<=105.f && ERProcedural::VillageRingContains(Layout,FVector2D(P)) ? Depth:0.f;
    }
    const FVector WetPoint=Layout.WaterFrame.UnrotateVector(P);
    for(const FBox& Water:Layout.PoolWater)
        if(Water.IsInsideOrOnXY(WetPoint))
        {
            const float Depth=float(Water.Max.Z-P.Z);
            const double MaxDepth=(!Layout.FlatGroundQuads.IsEmpty() || Layout.FeatureNames.Contains(TEXT("VillaPoolSingle"))) ? Water.GetSize().Z+5:105;
            if(Depth>=0.f && Depth<=MaxDepth)return Depth;
        }
    return 0.f;
}

bool AERProceduralMap::PlayWaterImpactAt(const FVector& WorldPosition) const
{
    FVector Surface;
    if(GetNetMode()==NM_DedicatedServer || !WaterSurfaceAt(WorldPosition,Surface))return false;
    if(WaterImpactSound)UGameplayStatics::PlaySoundAtLocation(this,WaterImpactSound,Surface,
        .55f,1.f,0.f,WaterImpactAttenuation);
    UERShotEffects::SpawnWaterSplash(GetWorld(),WaterSplashSystem,Surface);
    return true;
}

bool AERProceduralMap::WaterSurfaceAt(const FVector& WorldPosition,FVector& OutSurface) const
{
    const FVector P=GetActorTransform().InverseTransformPosition(WorldPosition);
    if(Layout.FeatureNames.Contains(TEXT("VillaWaterfront")) &&
        FMath::Square(P.X/(Layout.ArenaSize.X*.5-20))+FMath::Square(P.Y/(Layout.ArenaSize.Y*.5-20))>1)
        return false;
    if(Layout.VillageGeography)
    {
        const FVector2D XY(P);
        const double Z=Layout.PoolWater[0].Max.Z;
        if(ERProcedural::VillageGeographyWaterDepth(Layout,XY)<=0 || P.Z>Z-1 || P.Z<Z-105)return false;
        OutSurface=GetActorTransform().TransformPosition(FVector(XY,Z));
        return true;
    }
    if(!Layout.VillageStreams.IsEmpty())
    {
        const auto* Stream=ERProcedural::VillageStreamAt(Layout,FVector2D(P));
        if(!Stream || P.Z>Stream->Surface-1 || P.Z<Stream->Surface-105)return false;
        OutSurface=GetActorTransform().TransformPosition(FVector(P.X,P.Y,Stream->Surface));
        return true;
    }
    if(!Layout.VillageRingInner.IsEmpty())
    {
        const double Z=Layout.PoolWater[0].Max.Z;
        if(P.Z>Z-1 || P.Z<Z-105 || !ERProcedural::VillageRingContains(Layout,FVector2D(P)))return false;
        OutSurface=GetActorTransform().TransformPosition(FVector(P.X,P.Y,Z));
        return true;
    }
    const FVector WetPoint=Layout.WaterFrame.UnrotateVector(P);
    for(const FBox& Water:Layout.PoolWater)
        if(Water.IsInsideOrOnXY(WetPoint) &&
           P.Z<=Water.Max.Z-1 && P.Z>=((!Layout.FlatGroundQuads.IsEmpty() || Layout.FeatureNames.Contains(TEXT("VillaPoolSingle"))) ? Water.Min.Z-5:Water.Max.Z-105))
        {OutSurface=GetActorTransform().TransformPosition(FVector(P.X,P.Y,Water.Max.Z));return true;}
    return false;
}
