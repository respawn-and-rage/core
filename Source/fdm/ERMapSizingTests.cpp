#include "ERMapPlayability.h"
#include "ERAlleyGraphLayout.h"
#include "ERMapTestTemplates.h"
#include "ERCharacter.h"
#include "ERMovement.h"
#include "ERLadder.h"
#include "EngineUtils.h"
#include "ERProceduralMap.h"
#include "ERServerSettings.h"
#include "ERMapMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonSerializer.h"
#include "Dom/JsonObject.h"

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERMapCollisionKeyTest,"EclipseRecoil.Maps.CollisionMeshKey",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERMapCollisionKeyTest::RunTest(const FString& Parameters)
{
    auto* Surface=NewObject<UERMapMeshComponent>();
    Surface->SetDeferredCollisionUpdatesEnabled(true,false);
    Surface->SetComplexAsSimpleCollisionEnabled(true,false);
    auto Key=[&](double Height,bool Flip)
    {
        UE::Geometry::FDynamicMesh3 Ground;
        Ground.AppendVertex(FVector(0,0,Height));
        Ground.AppendVertex(FVector(100,0,0));
        Ground.AppendVertex(FVector(0,100,0));
        Ground.AppendVertex(FVector(100,100,0));
        if(Flip){Ground.AppendTriangle(0,2,3);Ground.AppendTriangle(0,3,1);}
        else {Ground.AppendTriangle(0,2,1);Ground.AppendTriangle(1,2,3);}
        Surface->SetMesh(MoveTemp(Ground));
        FString Id;
        Surface->GetMeshId(Id);
        return Id;
    };
    const FString Original=Key(40,false);
    TestFalse(TEXT("triangle collision supplies a cache key"),Original.IsEmpty());
    TestNotEqual(TEXT("different elevation at equal vertex count"),Key(0,false),Original);
    TestNotEqual(TEXT("different diagonal at identical positions"),Key(40,true),Original);
    TestEqual(TEXT("regenerating the same surface reuses its key"),Key(40,false),Original);
    return true;
}
#endif

namespace
{
// Ramelle emits the two sides together, before the shared open-ground
// pass and the independently furnished rooms. Check the actual shapes,
// including the pitches of paired roofs, rather than only the recipe flag.
bool RamelleHalfTurn(const FERProceduralLayout& L)
{
    const auto Opposite=[](FVector P){ return FVector(-P.X,-P.Y,P.Z); };
    if (L.LayoutSymmetry!=EERTemplateSymmetry::HalfTurn ||
        L.GroundFixedStart<=0 || L.GroundFixedStart%2!=0 ||
        L.GroundLadderStart<8 || L.GroundLadderStart%2!=0) return false;
    for (int32 I=0; I<L.GroundFixedStart; I+=2)
    {
        const auto& A=L.FixedPieces[I];
        const auto& B=L.FixedPieces[I+1];
        if (!Opposite(A.Transform.GetLocation()).Equals(B.Transform.GetLocation(),.01) ||
            !A.Transform.GetScale3D().Equals(B.Transform.GetScale3D(),.001) ||
            !Opposite(A.Transform.GetRotation().GetAxisZ()).Equals(B.Transform.GetRotation().GetAxisZ(),.001) ||
            A.Roof!=B.Roof || A.VisualOnly!=B.VisualOnly || (!A.VisualOnly && A.Material!=B.Material)) return false;
    }
    // Bridges, balconies and timber roofs are damage cells rather than fixed pieces.
    // A hollow crate emits several boards, so mates are not always consecutive.
    if (L.GroundPanelStart<=0 || L.GroundPanelStart%2!=0) return false;
    for (int32 I=0; I<L.GroundPanelStart; ++I)
    {
        const auto& A=L.Panels[I];
        const FVector Expected=Opposite(A.Transform.TransformPosition(A.Size*.5));
        bool Paired=false;
        for (int32 J=0; J<L.GroundPanelStart && !Paired; ++J)
        {
            const auto& B=L.Panels[J];
            Paired=Expected.Equals(B.Transform.TransformPosition(B.Size*.5),.01) && A.Size.Equals(B.Size,.01) && A.Material==B.Material;
        }
        if (!Paired) return false;
    }
    for (int32 I=0; I<L.GroundLadderStart; I+=2)
    {
        const auto& A=L.Ladders[I];
        const auto& B=L.Ladders[I+1];
        if (!Opposite(A.Frame.GetLocation()).Equals(B.Frame.GetLocation(),.01) ||
            !Opposite(A.Frame.GetRotation().GetAxisX()).Equals(B.Frame.GetRotation().GetAxisX(),.001) ||
            A.DeckHeight!=B.DeckHeight) return false;
    }
    for (const auto& Cut:L.InaccessibleGround)
        if (!L.InaccessibleGround.ContainsByPredicate([&](const FBox& Other)
            { return Opposite(Cut.GetCenter()).Equals(Other.GetCenter(),.01) && Cut.GetSize().Equals(Other.GetSize(),.01); }))
            return false;
    for (const auto& Path:L.Routes)
    {
        if (!L.Routes.ContainsByPredicate([&](const TArray<FVector>& Other)
        {
            if (Path.Num()!=Other.Num()) return false;
            // The canal itself is one route traversed in either direction.
            const bool Reverse = &Path == &Other;
            for (int32 I=0; I<Path.Num(); ++I)
                if (!Opposite(Path[I]).Equals(Other[Reverse ? Path.Num()-1-I : I],.01)) return false;
            return true;
        })) return false;
    }
    return true;
}

double RoomFloorAreaM2(const FERProceduralLayout& L)
{
    double Area=0;
    for(const auto& V:L.RoomNodes)
    {
        double Twice=0;for(int32 I=0;I<V.Polygon.Num();++I)Twice+=FVector2D::CrossProduct(V.Polygon[I],V.Polygon[(I+1)%V.Polygon.Num()]);
        Area+=FMath::Abs(Twice)*.5;
    }
    for(const auto& E:L.RoomLinks)Area+=FVector::Dist2D(E.Start,E.End)*(E.Width-2*E.Cut);
    return Area/10000;
}
bool IndependentRoomBaseAccess(const FERProceduralLayout& L)
{
    auto BaseFor=[&](FVector Start)
    {
        int32 Result=INDEX_NONE;double Best=TNumericLimits<double>::Max();
        for(int32 I=0;I<L.RoomNodes.Num();++I)if(L.RoomNodes[I].Base)
        {const double D=FVector::DistSquared(Start,L.RoomNodes[I].Center);if(D<Best){Best=D;Result=I;}}
        return Result;
    };
    if(L.AlphaSpawns.IsEmpty() || L.OmegaSpawns.IsEmpty())return false;
    const int32 A=BaseFor(L.AlphaSpawns[0].GetLocation()),B=BaseFor(L.OmegaSpawns[0].GetLocation());
    if(A==INDEX_NONE || B==INDEX_NONE || A==B)return false;
    if(L.Rooms.Num()==4)
    {
        const auto P=L.RoomNodes[A].Center,Q=L.RoomNodes[B].Center;
        if(P.X>=0 || P.Y>=0 || Q.X<=0 || Q.Y<=0 || L.RoomNodes.Num()!=4)return false;
        if(RoomFloorAreaM2(L)<L.ArenaSize.X*L.ArenaSize.Y/10000*.55-.01)return false;
        const bool Linked=L.RoomLinks.ContainsByPredicate([](const auto& E){return (E.A==2 && E.B==3) || (E.A==3 && E.B==2);});
        for(int32 I=0;I<L.RoomNodes.Num();++I)
        {
            int32 Degree=0;for(const auto& E:L.RoomLinks)Degree+=E.A==I || E.B==I;
            if(Degree!=(L.RoomNodes[I].Base ? 2:Linked ? 3:2))return false;
            if(!L.RoomNodes[I].Base && L.RoomNodes[I].Size.X*L.RoomNodes[I].Size.Y<2*L.RoomNodes[A].Size.X*L.RoomNodes[A].Size.Y)return false;
        }
    }
    for(int32 Base:{A,B})
    {
        TArray<FVector> Mouths;
        for(const auto& E:L.RoomLinks)if(E.A==Base || E.B==Base)Mouths.Add(E.A==Base ? E.Start:E.End);
        bool Separated=false;for(const auto& P:Mouths)for(const auto& Q:Mouths)Separated|=FVector::Dist(P,Q)>=500;
        if(!Separated)return false;
    }
    // No single corridor edge may disconnect the teams' bases.
    for(int32 Removed=0;Removed<L.RoomLinks.Num();++Removed)
    {
        TSet<int32> Reached{A};TArray<int32> Queue{A};
        for(int32 I=0;I<Queue.Num();++I)for(int32 J=0;J<L.RoomLinks.Num();++J)if(J!=Removed)
        {
            const auto& E=L.RoomLinks[J];const int32 Next=E.A==Queue[I] ? E.B:E.B==Queue[I] ? E.A:INDEX_NONE;
            if(Next!=INDEX_NONE && !Reached.Contains(Next)){Reached.Add(Next);Queue.Add(Next);}
        }
        if(!Reached.Contains(B))return false;
    }
    return true;
}
TSharedPtr<FJsonValue> Vector(FVector P)
{
    return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(P.X/100),MakeShared<FJsonValueNumber>(P.Y/100),MakeShared<FJsonValueNumber>(P.Z/100)});
}
TSharedPtr<FJsonValue> Points(const TArray<FVector>& Path)
{
    TArray<TSharedPtr<FJsonValue>> A;for(auto P:Path)A.Add(Vector(P));return MakeShared<FJsonValueArray>(A);
}
TSharedPtr<FJsonObject> Plan(const FERProceduralLayout& L,const FERProceduralConfig& C,const FString& Id,int32 TeamSize,int32 Seed,const TArray<TPair<FVector,FVector>>& Rays)
{
    auto O=MakeShared<FJsonObject>();O->SetStringField(TEXT("template"),Id);O->SetNumberField(TEXT("team_size"),TeamSize);O->SetNumberField(TEXT("seed"),Seed);
    if(Id==TEXT("Rocky"))
    {
        const TCHAR* Landform=L.FeatureNames.Contains(TEXT("RockDiagonalRidge")) ? TEXT("Dorsale diagonale"):
            L.FeatureNames.Contains(TEXT("RockCentralMassif")) ? TEXT("Massiccio con cavità"):
            L.FeatureNames.Contains(TEXT("RockBrokenPlateaus")) ? TEXT("Altopiani spezzati"):
            L.FeatureNames.Contains(TEXT("RockTerracedBasin")) ? TEXT("Conca a gradoni"):
            L.FeatureNames.Contains(TEXT("RockOffsetHills")) ? TEXT("Colline sfalsate"):
            L.FeatureNames.Contains(TEXT("RockGully")) ? TEXT("Gola a S"):TEXT("Cresta alta");
        O->SetStringField(TEXT("rocky_landform"),Landform);
    }
    const bool Urban=IsUrbanDistrict(C.TemplateAsset->Archetype);
    if(Urban)
    {
        TArray<FVector> Access;
        for(const auto& Ladder:L.Ladders)Access.Add(Ladder.Frame.GetLocation());
        O->SetField(TEXT("roof_ladders"),Points(Access));
    }
    if(Id==TEXT("Ruins") || Id==TEXT("Ramelle"))
    {
        if(Id==TEXT("Ruins"))O->SetStringField(TEXT("ruins_family"),L.FeatureNames.Contains(TEXT("TwinCauseway")) ? TEXT("Corte dei due ponti"):TEXT("Ponte del tempio"));
        TArray<TSharedPtr<FJsonValue>> Canal;
        for(const auto& B:L.PoolWater)
            Canal.Add(Points({L.WaterFrame.RotateVector(B.Min),L.WaterFrame.RotateVector({B.Max.X,B.Min.Y,B.Min.Z}),
                L.WaterFrame.RotateVector(B.Max),L.WaterFrame.RotateVector({B.Min.X,B.Max.Y,B.Min.Z})}));
        O->SetArrayField(TEXT("canal"),Canal);
        const bool Flank=L.FeatureNames.Contains(TEXT("FlankCanal"));
        const FVector River=Flank ? L.CrossingRoutes[0][2]-L.CrossingRoutes[0][1]:L.WaterFrame.RotateVector(FVector::XAxisVector);
        O->SetNumberField(TEXT("river_angle"),FMath::RadiansToDegrees(FMath::Atan2(River.Y*FMath::Sign(River.X),FMath::Abs(River.X))));
        if(Flank)O->SetStringField(TEXT("ruins_family"),TEXT("Canale laterale"));
        if(L.RuinsDryStreet.IsValid || Flank)
        {
            auto Outline=[&](const FBox& Box)
            {
                TArray<FVector> Corners{{Box.Min.X,Box.Min.Y,Box.Max.Z},{Box.Max.X,Box.Min.Y,Box.Max.Z},
                    {Box.Max.X,Box.Max.Y,Box.Max.Z},{Box.Min.X,Box.Max.Y,Box.Max.Z}};
                for(auto& Corner:Corners)Corner=L.WaterFrame.RotateVector(Corner);
                return Points(Corners);
            };
            if(!Flank)O->SetField(TEXT("dry_street"),Outline(L.RuinsDryStreet));
            O->SetField(TEXT("canal_tunnel"),Outline(L.RuinsPassageRoof));
            O->SetField(TEXT("canal_alley_route"),Points(L.CrossingRoutes[1]));
        }
    }
    if(Id==TEXT("Wall"))
    {
        TArray<FVector> Access;
        for(int32 I=0;I<L.GroundLadderStart;++I)Access.Add(L.Ladders[I].Frame.GetLocation());
        O->SetField(TEXT("wall_ladders"),Points(Access));
    }
    O->SetNumberField(TEXT("target_area_m2"),ERProcedural::TargetAreaM2(TeamSize,*C.TemplateAsset,Seed,C.CrossingOverride));O->SetNumberField(TEXT("area_m2"),ERProcedural::PlayableAreaM2(L));O->SetNumberField(TEXT("area_tolerance_percent"),10);
    O->SetBoolField(TEXT("circular"),L.CircularArena);O->SetBoolField(TEXT("central_hill"),L.CentralHill);
    O->SetField(TEXT("hill_center"),Vector(L.HillCenter));O->SetNumberField(TEXT("hill_height_m"),L.HillHeight/100);
    O->SetField(TEXT("building_center"),Vector(L.CentralBuildingCenter));
    O->SetField(TEXT("building_size_m"),Vector(L.CentralBuildingSize));
    if(Id==TEXT("CentralBuilding"))
    {
        for(const FName Family:{FName(TEXT("Lake")),FName(TEXT("Bank")),FName(TEXT("Safehouse"))})
            if(L.FeatureNames.Contains(Family))O->SetStringField(TEXT("central_family"),Family.ToString());
        TArray<FVector> RoofAccess;
        for(int32 I=0;I<L.GroundLadderStart;++I)RoofAccess.Add(L.Ladders[I].Frame.GetLocation());
        O->SetField(TEXT("roof_ladders"),Points(RoofAccess));
        if(L.FeatureNames.Contains(TEXT("VillaWaterfront")) && !L.PoolWater.IsEmpty())
        {
            const double Shore=L.PoolWater[0].Max.X,Tangent=FMath::Clamp(2*Shore/L.ArenaSize.X,-1.,1.);
            const double Fraction=(FMath::Acos(-Tangent)+Tangent*FMath::Sqrt(1.-Tangent*Tangent))/UE_DOUBLE_PI;
            O->SetNumberField(TEXT("shore_x_m"),Shore/100.);
            O->SetNumberField(TEXT("water_area_m2"),Fraction*ERProcedural::PlayableAreaM2(L));
        }
        O->SetBoolField(TEXT("screened_outer_flank"),L.FeatureNames.Contains(TEXT("ScreenedOuterFlank")));
        O->SetBoolField(TEXT("flank_through_house"),L.FeatureNames.Contains(TEXT("FlankThroughHouse")));
    }
    O->SetNumberField(TEXT("central_shape"),L.CentralShape);O->SetNumberField(TEXT("crossing_rule"),int32(L.CrossingRule));
    O->SetNumberField(TEXT("secondary_buildings"),L.SecondaryStructures.Num());
    TArray<TSharedPtr<FJsonValue>> TerrainProfile;
    for(const auto& Knot:L.VillageTerrainProfile)TerrainProfile.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(Knot.X/100),MakeShared<FJsonValueNumber>(Knot.Y/100)}));
    O->SetArrayField(TEXT("village_terrain_profile"),TerrainProfile);
    if(L.VillageGeography)
    {
        O->SetNumberField(TEXT("village_geography"),L.VillageGeography);
        TArray<TSharedPtr<FJsonValue>> Water;
        for(const auto& Box:L.PoolWater)Water.Add(Points({Box.Min,Box.Max}));
        O->SetArrayField(TEXT("village_water"),Water);
    }
    O->SetNumberField(TEXT("ground_rooms"),L.FeatureNames.FilterByPredicate([](FName Feature){return Feature==TEXT("GroundRoom");}).Num()*2);
    O->SetNumberField(TEXT("ground_covers"),L.CentralLowCovers*2);
    TArray<TSharedPtr<FJsonValue>> FiringPositions;
    for(const auto& Site:L.CoverSites)if(Site.FiringStair!=INDEX_NONE)
    {
        auto F=MakeShared<FJsonObject>();F->SetField(TEXT("point"),Vector(Site.FiringPosition));F->SetField(TEXT("path"),Points(L.StairRoutes[Site.FiringStair]));FiringPositions.Add(MakeShared<FJsonValueObject>(F));
    }
    O->SetArrayField(TEXT("firing_positions"),FiringPositions);
    O->SetField(TEXT("dimensions_m"),Vector(L.ArenaSize));O->SetStringField(TEXT("theme"),L.ThemeName.ToString());
    O->SetNumberField(TEXT("building_floors"),L.BuildingFloors);O->SetNumberField(TEXT("blocks"),L.VillageBlocks.Num());
    int32 Storeys=0;for(const auto& P:L.VillageBlocks)Storeys=FMath::Max(Storeys,P.Storeys);
    O->SetNumberField(TEXT("storeys"),Storeys);O->SetBoolField(TEXT("upper_crossing"),!L.RoomNodes.IsEmpty() && L.RoomNodes.ContainsByPredicate([](const auto& V){return V.Upper;}));
    O->SetNumberField(TEXT("ground_cover_pockets"),L.VillageBlocks.IsEmpty() ? 0:L.LowCovers.Num());
    if(L.Rooms.Num()==4 && L.RoomNodes.Num()==4)
    {
        O->SetNumberField(TEXT("ground_floor_area_m2"),RoomFloorAreaM2(L));
        O->SetBoolField(TEXT("hall_connection"),L.FeatureNames.Contains(TEXT("HallPassage")));
        O->SetStringField(TEXT("hall_shape"),L.FeatureNames.Contains(TEXT("IrregularHalls")) ? TEXT("irregular"):L.FeatureNames.Contains(TEXT("CompactHalls")) ? TEXT("compact"):TEXT("rectangular"));
        TArray<TSharedPtr<FJsonValue>> Details;
        for(const auto& V:L.RoomNodes)
        {
            auto D=MakeShared<FJsonObject>();D->SetBoolField(TEXT("base"),V.Base);D->SetField(TEXT("center"),Vector(V.Center));D->SetField(TEXT("size_m"),Vector(FVector(V.Size,0)));Details.Add(MakeShared<FJsonValueObject>(D));
        }
        O->SetArrayField(TEXT("room_details"),Details);
    }
    for(FName Family:{FName(TEXT("Killhouse")),FName(TEXT("Sugarcane"))})
        if(L.FeatureNames.Contains(Family))O->SetStringField(TEXT("fire_family"),Family.ToString());
    for(FName Family:{FName(TEXT("Chinatown")),FName(TEXT("Inferno"))})
        if(L.FeatureNames.Contains(Family))O->SetStringField(TEXT("town_family"),Family.ToString());
    O->SetNumberField(TEXT("catwalk_variant"),L.WarehouseCatwalkVariant);O->SetNumberField(TEXT("indoor_height_m"),L.IndoorCeiling/100);
    O->SetNumberField(TEXT("naves"),L.WarehouseNaves);O->SetNumberField(TEXT("bays"),L.WarehouseBays);O->SetNumberField(TEXT("rooms"),L.Rooms.Num());
    TArray<TSharedPtr<FJsonValue>> Solids,Floors,Routes,Spawns,Shell;
    auto Box=[&](const FTransform& Frame,FVector Min,FVector Max,int32 Material,bool IncludeThin=false)
    {
        const FBox Bounds=FBox(Min,Max).TransformBy(Frame);const bool PassageRoof=Id==TEXT("Ruins") && L.RuinsPassageRoof.IsValid &&
            FMath::IsNearlyEqual(Bounds.Min.Z,L.RuinsPassageRoof.Min.Z,.1) &&
            FMath::IsNearlyEqual(Bounds.Max.Z,L.RuinsPassageRoof.Max.Z,.1);
        if(Bounds.GetSize().Z<80 && !PassageRoof && !IncludeThin)return;
        TArray<FVector> Corners;for(int32 Z=0;Z<2;++Z)for(int32 Y=0;Y<2;++Y)for(int32 X=0;X<2;++X)
            Corners.Add(Frame.TransformPosition({X ? Max.X:Min.X,Y ? Max.Y:Min.Y,Z ? Max.Z:Min.Z}));
        auto S=MakeShared<FJsonObject>();S->SetField(TEXT("corners"),Points(Corners));S->SetNumberField(TEXT("material"),Material);
        const FVector2D XY(Bounds.GetCenter());
        const float Ground=ERProcedural::GroundHeight(L,XY);
        S->SetNumberField(TEXT("ground_z_m"),Ground/100);Solids.Add(MakeShared<FJsonValueObject>(S));
    };
    for(const auto& P:L.Panels)
    {
        // Rectangular holes split the solid in local X/Z, so doors really appear
        // open on the plan. Do not paint white holes over other constructions.
        TArray<double> X{0,P.Size.X},Z{0,P.Size.Z};
        for(const auto& H:P.Holes){X.AddUnique(FMath::Clamp(H.Min.X,0.,P.Size.X));X.AddUnique(FMath::Clamp(H.Max.X,0.,P.Size.X));Z.AddUnique(FMath::Clamp(H.Min.Y,0.,P.Size.Z));Z.AddUnique(FMath::Clamp(H.Max.Y,0.,P.Size.Z));}
        X.Sort();Z.Sort();
        for(int32 I=1;I<X.Num();++I)for(int32 J=1;J<Z.Num();++J)
        {
            const FVector2D Mid((X[I-1]+X[I])*.5,(Z[J-1]+Z[J])*.5);bool Hole=false;for(const auto& H:P.Holes)Hole|=H.IsInside(Mid);
            if(!Hole)Box(P.Transform,{X[I-1],0,Z[J-1]},{X[I],P.Size.Y,Z[J]},uint8(P.Material));
        }
    }
    for(const auto& B:L.Boulders)Box(FTransform(FRotator(0,B.Yaw,0),B.Center),-B.Radii,FVector(B.Radii.X,B.Radii.Y,B.Radii.Z*ERProcedural::BoulderTop),int32(EERBlockMaterial::Stone));
    for(const auto& Crag:L.Crags)
        Box(FTransform(FRotator(0,Crag.Yaw,0),Crag.Center),-Crag.Half,Crag.Half,int32(EERBlockMaterial::Stone));
    if(L.AlleyProfile!=EERAlleyProfile::Classic)
    {
        O->SetStringField(TEXT("alley_family"),L.AlleyProfile==EERAlleyProfile::Dust ? TEXT("Dust II"):L.AlleyProfile==EERAlleyProfile::Mirage ? TEXT("Mirage"):TEXT("Monastery"));
        if(L.AlleyCloister.IsValid)O->SetField(TEXT("cloister_bounds"),Points({L.AlleyCloister.Min,L.AlleyCloister.Max}));
        O->SetNumberField(TEXT("underpass_axis"),L.UnderpassAxis);
        TArray<TSharedPtr<FJsonValue>> Porticos;
        for(const auto& P:L.MonasteryPorticos)
        {
            auto D=MakeShared<FJsonObject>();D->SetField(TEXT("view"),Vector(P.View));D->SetField(TEXT("crossing"),Vector(P.Crossing));
            D->SetField(TEXT("covered"),Points(P.Covered));D->SetField(TEXT("court_exit"),Points(P.CourtExit));D->SetField(TEXT("flank_exit"),Points(P.FlankExit));
            D->SetField(TEXT("ascent"),Points(P.Ascent));D->SetField(TEXT("rear_exit"),Points(P.RearExit));
            TArray<TSharedPtr<FJsonValue>> Deck;
            const float Floor=P.View.Z-100;
            const FBox RoofBounds=FBox(P.RoofSamples).ExpandBy(120);
            for(const auto& Block:L.FixedPieces)
            {
                const auto Half=Block.Transform.GetScale3D()*50;
                const FTransform F(Block.Transform.GetRotation(),Block.Transform.GetLocation());
                if(!FMath::IsNearlyEqual(Half.Z,12.5) || !FMath::IsNearlyEqual(F.GetLocation().Z+Half.Z,double(Floor)) ||
                    !RoofBounds.IsInsideOrOn(F.GetLocation()+FVector(0,0,100)))continue;
                Deck.Add(Points({F.TransformPosition({-Half.X,-Half.Y,Half.Z}),F.TransformPosition({Half.X,-Half.Y,Half.Z}),
                    F.TransformPosition({Half.X,Half.Y,Half.Z}),F.TransformPosition({-Half.X,Half.Y,Half.Z})}));
            }
            D->SetArrayField(TEXT("deck"),Deck);
            D->SetNumberField(TEXT("roof_observers"),P.RoofSamples.Num());
            Porticos.Add(MakeShared<FJsonValueObject>(D));
        }
        O->SetArrayField(TEXT("monastery_porticos"),Porticos);
        TArray<TSharedPtr<FJsonValue>> Doors;
        for(const auto& Door:L.DustDoors)
        {
            auto D=MakeShared<FJsonObject>();
            D->SetStringField(TEXT("kind"),Door.Kind==EERDustDoor::Mid ? TEXT("mid"):Door.Kind==EERDustDoor::LongEntry ? TEXT("long_in"):TEXT("long_out"));
            D->SetField(TEXT("leaves"),Points({Door.Hinges[0],Door.Tips[0],Door.Hinges[1],Door.Tips[1]}));
            D->SetField(TEXT("path"),Points(Door.Passage));
            if(Door.Kind==EERDustDoor::Mid)D->SetField(TEXT("junction"),Vector(Door.Junction));
            Doors.Add(MakeShared<FJsonValueObject>(D));
        }
        O->SetArrayField(TEXT("dust_doors"),Doors);
        TArray<TSharedPtr<FJsonValue>> Windows;
        for(const auto& W:L.MirageWindows)
        {
            auto D=MakeShared<FJsonObject>();
            D->SetField(TEXT("window"),Vector(W.Window));D->SetField(TEXT("mid"),Vector(W.Mid));
            D->SetField(TEXT("approach"),Points(W.Approach));D->SetField(TEXT("connector"),Points(W.Connector));
            D->SetField(TEXT("flank"),Points(W.Flank));Windows.Add(MakeShared<FJsonValueObject>(D));
        }
        O->SetArrayField(TEXT("mirage_windows"),Windows);
        constexpr int32 Step=200;
        const FVector Origin=-L.ArenaSize*.5;
        const int32 NX=FMath::CeilToInt32(L.ArenaSize.X/Step)+1,NY=FMath::CeilToInt32(L.ArenaSize.Y/Step)+1;
        TArray<TSharedPtr<FJsonValue>> Heights;
        for(int32 Y=0;Y<NY;++Y)for(int32 X=0;X<NX;++X)
            Heights.Add(MakeShared<FJsonValueNumber>(ERProcedural::AlleyGroundHeight(L,{Origin.X+X*Step,Origin.Y+Y*Step})/100.));
        auto Terrain=MakeShared<FJsonObject>();Terrain->SetField(TEXT("origin"),Vector(Origin));
        Terrain->SetNumberField(TEXT("spacing"),Step/100.);Terrain->SetNumberField(TEXT("columns"),NX);
        Terrain->SetArrayField(TEXT("heights"),Heights);O->SetObjectField(TEXT("terrain_grid"),Terrain);
    }
    if(!L.TerrainHeights.IsEmpty())
    {
        TArray<TSharedPtr<FJsonValue>> Heights;
        for(const int32 Height:L.TerrainHeights)Heights.Add(MakeShared<FJsonValueNumber>(Height/100.));
        auto Terrain=MakeShared<FJsonObject>();
        Terrain->SetField(TEXT("origin"),Vector(FVector(L.TerrainOrigin,0)));
        Terrain->SetNumberField(TEXT("spacing"),L.TerrainCell/100.);
        Terrain->SetNumberField(TEXT("columns"),L.TerrainColumns);
        Terrain->SetArrayField(TEXT("heights"),Heights);
        O->SetObjectField(TEXT("terrain_grid"),Terrain);
    }
    for(const auto& P:L.FixedPieces)if(!P.VisualOnly && !P.CollisionOnly)
    {
        const bool Canopy=Id==TEXT("Twbb") && P.Roof && P.Transform.GetRotation().GetAngle()>.1;
        Box(FTransform(P.Transform.GetRotation(),P.Transform.GetLocation()),-P.Transform.GetScale3D()*50,
            P.Transform.GetScale3D()*50,uint8(P.Material),Canopy);
    }
    TArray<TSharedPtr<FJsonValue>> UpperDecks;
    const bool Classic=L.FeatureNames.Contains(TEXT("Alleys.LongAndShort"));
    if(Urban || Classic || Id==TEXT("FireTraining") || Id==TEXT("Twbb"))for(const auto& Deck:L.ElevatedDecks)
    {
        auto D=MakeShared<FJsonObject>();D->SetNumberField(TEXT("height_m"),Deck.Max.Z/100);
        D->SetField(TEXT("outline"),Points({{Deck.Min.X,Deck.Min.Y,Deck.Max.Z},{Deck.Max.X,Deck.Min.Y,Deck.Max.Z},{Deck.Max.X,Deck.Max.Y,Deck.Max.Z},{Deck.Min.X,Deck.Max.Y,Deck.Max.Z}}));UpperDecks.Add(MakeShared<FJsonValueObject>(D));
    }
    O->SetArrayField(TEXT("upper_decks"),UpperDecks);
    auto Floor=[&](const TArray<FVector>& P){Floors.Add(Points(P));};
    if(Classic)
    {
        O->SetBoolField(TEXT("alleys_classic"),true);
        for(int32 I=0;I+3<L.FlatGroundQuads.Num();I+=4)
        {
            const FVector* Q=L.FlatGroundQuads.GetData()+I;
            if(FMath::Min(Q[0].Z,Q[3].Z)<=0.)Floor({Q[0],Q[1],Q[2],Q[3]});
        }
    }
    if(Id==TEXT("Twbb"))for(const FBox& Court:L.Plazas)
        Floor({{Court.Min.X,Court.Min.Y,0},{Court.Max.X,Court.Min.Y,0},
            {Court.Max.X,Court.Max.Y,0},{Court.Min.X,Court.Max.Y,0}});
    for(const auto& R:L.RoomNodes)
    {TArray<FVector> P;for(auto V:R.Polygon)P.Add(R.Center+FVector(V,0));Floor(P);}
    for(const auto& E:L.RoomLinks)
    {
        const FVector Across=FVector::CrossProduct((E.End-E.Start).GetSafeNormal2D(),FVector::UpVector)*E.Width*.5;
        Floor({E.Start+Across,E.End+Across,E.End-Across,E.Start-Across});
    }
    for(const auto& B:L.CentralFootprints)Floor({{B.Min.X,B.Min.Y,B.Min.Z},{B.Max.X,B.Min.Y,B.Min.Z},{B.Max.X,B.Max.Y,B.Min.Z},{B.Min.X,B.Max.Y,B.Min.Z}});
    if(L.TownFootprints.IsEmpty())for(const auto& B:L.TownBuildings)Floor({{B.Min.X,B.Min.Y,B.Min.Z},{B.Max.X,B.Min.Y,B.Min.Z},{B.Max.X,B.Max.Y,B.Min.Z},{B.Min.X,B.Max.Y,B.Min.Z}});
    for(const auto& Polygon:L.TownFootprints)Floor(Polygon);
    TArray<TSharedPtr<FJsonValue>> Excluded;
    for(const auto& Polygon:L.InaccessibleGroundPolygons)Excluded.Add(Points(Polygon));
    for(const auto& B:L.InaccessibleGround)Excluded.Add(Points({{B.Min.X,B.Min.Y,0},{B.Max.X,B.Min.Y,0},{B.Max.X,B.Max.Y,0},{B.Min.X,B.Max.Y,0}}));
    O->SetArrayField(TEXT("inaccessible_ground"),Excluded);
    O->SetNumberField(TEXT("gross_area_m2"),L.ArenaSize.X*L.ArenaSize.Y*(L.CircularArena ? PI*.25:1.)/10000.);
    auto Paths=[&](const TArray<TArray<FVector>>& Set,const TCHAR* Kind)
    {for(const auto& Path:Set)if(Path.Num()>1){auto R=MakeShared<FJsonObject>();R->SetStringField(TEXT("kind"),Kind);R->SetField(TEXT("points"),Points(Path));Routes.Add(MakeShared<FJsonValueObject>(R));}};
    if(Urban || Id==TEXT("Ruins") || Id==TEXT("Town") || Id==TEXT("Rocky") || Id==TEXT("Wall") || Id==TEXT("Twbb") || L.FeatureNames.Contains(TEXT("FlankThroughHouse")) || L.FeatureNames.Contains(TEXT("VillaSpiralPatio")) || L.FeatureNames.Contains(TEXT("VillaTwinGallery")))Paths(L.RoomAccessRoutes,TEXT("passage"));
    if(Urban || Id==TEXT("Twbb"))
    {
        Paths(L.GroundRoutes,TEXT("flank"));
        Paths(L.SpawnExitRoutes,TEXT("passage"));
    }
    Paths(L.TownStreetRoutes,TEXT("town_street"));Paths(L.TownInteriorRoutes,TEXT("town_interior"));
    Paths(L.CrossingRoutes,Id==TEXT("Rocky") ? TEXT("tunnel"):TEXT("crossing"));
    if(Classic)
    {
        Paths(L.GroundRoutes,TEXT("ramp"));
        Paths({L.Routes[1]},TEXT("mid"));
        for(int32 I=0;I<L.DistrictRoutes.Num();++I)
            Paths({L.DistrictRoutes[I]},I%3==0 ? TEXT("long"):I%3==1 ? TEXT("upper"):TEXT("tunnel"));
    }
    else Paths(L.DistrictRoutes,TEXT("crossing"));
    Paths(L.VillagePassages,TEXT("passage"));Paths(L.VillageSideBypasses,TEXT("flank"));
    if(O->HasField(TEXT("fire_family")))
    {
        TArray<TSharedPtr<FJsonValue>> Classrooms;
        for(const auto& Side:L.KillhouseApproaches)
        {
            auto K=MakeShared<FJsonObject>();
            K->SetField(TEXT("fork"),Vector(Side.Fork));K->SetField(TEXT("entry"),Vector(Side.Entry));
            K->SetField(TEXT("doors"),Points({Side.OuterDoor,Side.InnerDoor}));
            K->SetField(TEXT("wall"),Vector(Side.WallStand));K->SetField(TEXT("mid"),Vector(Side.Mid));
            TArray<TSharedPtr<FJsonValue>> Roof;
            for(const auto& B:L.OverheadClosures)
                if(B.IsInsideXY(Side.Entry) || B.IsInsideXY(Side.Fork))
                    Roof.Add(Points({B.Min,{B.Max.X,B.Min.Y,B.Min.Z},B.Max,{B.Min.X,B.Max.Y,B.Min.Z}}));
            K->SetArrayField(TEXT("roof"),Roof);
            const int32 First=2*Classrooms.Num();
            if(Rays.IsValidIndex(First+1))
            {
                K->SetField(TEXT("outer_ray"),Points({Rays[First].Key,Rays[First].Value}));
                K->SetField(TEXT("inner_ray"),Points({Rays[First+1].Key,Rays[First+1].Value}));
            }
            K->SetField(TEXT("cargo"),Vector(Side.Cargo));Classrooms.Add(MakeShared<FJsonValueObject>(K));
        }
        if(!Classrooms.IsEmpty())O->SetArrayField(TEXT("classrooms"),Classrooms);
        if(!L.SugarcaneApproaches.IsEmpty())
        {
            auto Outline=[&](const FBox& B){return Points({B.Min,{B.Max.X,B.Min.Y,B.Min.Z},B.Max,{B.Min.X,B.Max.Y,B.Min.Z}});};
            TArray<TSharedPtr<FJsonValue>> Sides;
            for(const auto& Side:L.SugarcaneApproaches)
            {
                auto S=MakeShared<FJsonObject>();S->SetField(TEXT("yard"),Outline(Side.Yard));S->SetField(TEXT("press"),Outline(Side.Press));
                S->SetField(TEXT("entry"),Vector(Side.Entry));S->SetField(TEXT("fork"),Vector(Side.Fork));
                TArray<TSharedPtr<FJsonValue>> Branches;
                for(const auto& Path:L.RoomAccessRoutes)if(Path.Num()>1 && Path[0].Equals(Side.Fork))Branches.Add(Points(Path));
                S->SetArrayField(TEXT("branches"),Branches);
                for(const auto& Roof:L.OverheadClosures)if(Roof.IsInsideXY(Side.Fork))S->SetField(TEXT("canopy"),Outline(Roof));
                S->SetField(TEXT("conveyor"),Points(Side.Conveyor));S->SetField(TEXT("return"),Points(Side.LowReturn));
                const auto& Ray=Rays[Sides.Num()];S->SetField(TEXT("gap_ray"),Points({Ray.Key,Ray.Value}));Sides.Add(MakeShared<FJsonValueObject>(S));
            }
            O->SetArrayField(TEXT("sugar_sides"),Sides);O->SetField(TEXT("sugar_bridge"),Outline(L.SugarcaneBridge));
        }
        Paths(L.GroundRoutes,TEXT("hall_flank"));
        TArray<FVector> Access;
        for(const auto& Ladder:L.Ladders)
            if(FMath::IsNearlyEqual(Ladder.DeckHeight,float(L.WarehouseCatwalks[0].Max.Z)))
                Access.Add(Ladder.Frame.GetLocation()+FVector(0,0,Ladder.DeckHeight));
        O->SetField(TEXT("high_ladders"),Points(Access));
    }
    Paths(L.VillageWaterCrossings,TEXT("bridge"));
    if(!L.VillageFord.IsEmpty())Paths({L.VillageFord},TEXT("ford"));
    if(Id==TEXT("Twbb"))
    {
        for(const auto& Path:L.RooftopRoutes)
            Paths({Path},Path[0].Z<200 ? TEXT("ramp"):TEXT("upper"));
    }
    else Paths(L.RooftopRoutes,Id==TEXT("Ruins") ? TEXT("ramp"):TEXT("upper"));
    Paths(L.StairRoutes,TEXT("stairs"));Paths(L.RockScrambles,TEXT("rock_shelf"));
    if(L.FeatureNames.Contains(TEXT("RockCentralMassif")))
        for(int32 Index=L.CrossingRoutes.Num();Index<L.GroundRoutes.Num();++Index)
            Paths({L.GroundRoutes[Index]},TEXT("cave"));
    if(L.AlleyProfile!=EERAlleyProfile::Classic && L.RoomAccessRoutes.Num()>=2)Paths({L.RoomAccessRoutes[0],L.RoomAccessRoutes[1]},TEXT("cross_alley"));
    if(L.FeatureNames.Contains(TEXT("RockGully")))Paths({L.GroundRoutes.Last()},TEXT("ford"));
    if(L.Rooms.Num()==4 && L.FeatureNames.Contains(TEXT("HallPassage")))Paths({L.RoomAccessRoutes.Last()},TEXT("connector"));
    if(!L.UnderpassRoute.IsEmpty())Paths({L.UnderpassRoute},TEXT("lower"));
    for(int32 Team=0;Team<2;++Team)for(const auto& S:Team ? L.OmegaSpawns:L.AlphaSpawns)
    {auto P=MakeShared<FJsonObject>();P->SetNumberField(TEXT("team"),Team);P->SetField(TEXT("point"),Vector(S.GetLocation()));Spawns.Add(MakeShared<FJsonValueObject>(P));}
    TArray<TSharedPtr<FJsonValue>> Zones;
    for(const auto& Zone:L.SpawnZones)
    {
        auto Z=MakeShared<FJsonObject>();Z->SetNumberField(TEXT("team"),Zone.Team);Z->SetNumberField(TEXT("first_start"),Zone.FirstStart);Z->SetNumberField(TEXT("count"),Zone.StartCount);Z->SetField(TEXT("center"),Vector(Zone.Center));Z->SetField(TEXT("exit"),Points(Zone.ExitRoute));Zones.Add(MakeShared<FJsonValueObject>(Z));
    }
    O->SetArrayField(TEXT("spawn_zones"),Zones);
    for(const auto& F:L.RoomShell)
    {
        const FVector Normal=FVector::CrossProduct(F.B-F.A,F.C-F.A).GetSafeNormal();
        if(!F.Roof && FMath::Abs(Normal.Z)<.7)Shell.Add(Points({F.A,F.B,F.C,F.D}));
    }
    // Same layout-stage report as -ERMapPlayability, for preview-map-sizing.py --playability.
    const auto Report=ERPlayability::Analyze(L,C,ERPlayability::PolicyFor(C.TemplateAsset->Archetype,TeamSize));
    TArray<TSharedPtr<FJsonValue>> Edges,Chokes,Sight;
    for(const auto& E:Report.Graph.Edges)Edges.Add(Points({Report.Graph.Nodes[E.A].Position,Report.Graph.Nodes[E.B].Position}));
    for(const auto& V:Report.Find(TEXT("BASE_EXIT_PATHS"))->Violations)for(const auto& Q:V.Positions)Chokes.Add(Vector(Q));
    for(const auto& V:Report.Find(TEXT("INITIAL_SPAWN_LOS"))->Violations)Sight.Add(Points(V.Positions));
    auto Tactical=MakeShared<FJsonObject>();Tactical->SetArrayField(TEXT("edges"),Edges);Tactical->SetArrayField(TEXT("chokes"),Chokes);Tactical->SetArrayField(TEXT("sight"),Sight);
    O->SetObjectField(TEXT("tactical"),Tactical);
    O->SetArrayField(TEXT("shell"),Shell);
    O->SetArrayField(TEXT("solids"),Solids);O->SetArrayField(TEXT("floors"),Floors);O->SetArrayField(TEXT("routes"),Routes);O->SetArrayField(TEXT("spawns"),Spawns);
    return O;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERMapSizingTest,"EclipseRecoil.Maps.TeamSizing",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERMapSizingTest::RunTest(const FString&)
{
    int32 TeamSize=2,Count=32;FParse::Value(FCommandLine::Get(),TEXT("ERMapPlanTeamSize="),TeamSize);FParse::Value(FCommandLine::Get(),TEXT("ERMapPlanVerifySeeds="),Count);
    FString SeedsString=TEXT("42,73,7919");FParse::Value(FCommandLine::Get(),TEXT("ERMapPlanSeeds="),SeedsString,false);
    TArray<FString> SeedWords;SeedsString.ParseIntoArray(SeedWords,TEXT(","));TArray<int32> Seeds;for(const auto& S:SeedWords)Seeds.Add(FCString::Atoi(*S));
    if(!TestTrue(TEXT("supported design size"),TeamSize>=1 && TeamSize<=16) || !TestTrue(TEXT("bounded seed count"),Count>=0 && Count<=4096))return false;
    const auto Ids=ERMapTestTemplates();
    TArray<TSharedPtr<FJsonValue>> Plans;
    UWorld* PlanWorld=nullptr;
    AERProceduralMap* PlanMap=nullptr;
    ON_SCOPE_EXIT { if(PlanWorld){PlanWorld->DestroyWorld(false);GEngine->DestroyWorldContext(PlanWorld);} };

    for(const auto& Id:Ids)
    {
        auto* T=LoadObject<UERMapTemplate>(nullptr,*(TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_")+Id));if(!TestNotNull(*Id,T))return false;
        const auto OriginalCentral=T->CentralBuilding.ArenaMin,OriginalTown=T->Town.ArenaMin;const auto OriginalBlocks=T->Village.MaxCentralBlocks;
        FERProceduralConfig C;C.TemplateAsset=T;C.ExpectedTeamSize=TeamSize;FERBlockRoomConfig B;FERProceduralLayout L,Again;
        TArray<int32> Cases=Seeds;for(int32 I=0;I<Count;++I)Cases.AddUnique(I);Cases.Append({-17,INT32_MIN,INT32_MAX});
        TSet<int32> BlockCounts;TSet<FIntPoint> Bounds;
        TArray<TSet<EERAlleyProfile>> AlleyFamilies;
        TArray<uint8> FireFamilies,TownFamilies;
        if(Id==TEXT("Town") && TeamSize==3)TownFamilies.Init(0,Count/2);
        if(Id==TEXT("FireTraining") && TeamSize==3)FireFamilies.Init(0,Count/2);
        for(int32 Seed:Cases)
        {
            C.Seed=Seed;
            if(!TestTrue(*FString::Printf(TEXT("%s %dv%d seed%d builds valid geometry"),*Id,TeamSize,TeamSize,Seed),ERProcedural::Build(C,B,L)))return false;
            TestTrue(TEXT("actual arena dimensions in metres are positive and finite"),!L.ArenaSize.ContainsNaN() && L.ArenaSize.GetMin()>0);
            TestTrue(TEXT("template area budget for the expected team, within ten percent"),FMath::Abs(ERProcedural::PlayableAreaM2(L)-ERProcedural::TargetAreaM2(TeamSize,*C.TemplateAsset,Seed,C.CrossingOverride))<=ERProcedural::TargetAreaM2(TeamSize,*C.TemplateAsset,Seed,C.CrossingOverride)*.1+.01);
            BlockCounts.Add(L.VillageBlocks.Num());Bounds.Add({FMath::RoundToInt32(L.ArenaSize.X),FMath::RoundToInt32(L.ArenaSize.Y)});
            TestTrue(TEXT("starts remain independent of expected team size"),L.AlphaSpawns.Num()>=8 && L.OmegaSpawns.Num()==L.AlphaSpawns.Num());
            for(int32 I=0;I<L.AlphaSpawns.Num();++I)
            {auto P=L.AlphaSpawns[I].GetLocation();if(L.LayoutSymmetry!=EERTemplateSymmetry::Mirror)P.X=-P.X;P.Y=-P.Y;TestTrue(TEXT("equal paired spawn distances"),P.Equals(L.OmegaSpawns[I].GetLocation(),.02));}
            if (T->Archetype==EERMapArchetype::Ramelle)
                TestTrue(*FString::Printf(TEXT("Ramelle seed %d pairs streets, buildings, ladders and paths"),Seed),RamelleHalfTurn(L));
            for(const auto& Node:L.RoomNodes)
                TestTrue(TEXT("room footprints remain inside measured arena"),FMath::Abs(Node.Center.X)+Node.Size.X*.5+20<=L.ArenaSize.X*.5 && FMath::Abs(Node.Center.Y)+Node.Size.Y*.5+20<=L.ArenaSize.Y*.5);
            if(L.UnderpassAxis==1)for(int32 I=1;I<L.UnderpassRoute.Num();++I)
                TestTrue(TEXT("underground approach never folds back into ramp"),L.UnderpassRoute[I].Y>=L.UnderpassRoute[I-1].Y-.01);
            if(Id==TEXT("Town") && TeamSize==3)
            {
                const bool Market=L.FeatureNames.Contains(TEXT("Chinatown"));
                TestTrue(TEXT("one Town family per seed"),Market!=L.FeatureNames.Contains(TEXT("Inferno")));
                TestTrue(TEXT("both sides have an interior and outdoor alternative"),L.TownStreetRoutes.Num()>=2 && L.TownInteriorRoutes.Num()>=2);
                if(Seed>=0 && TownFamilies.IsValidIndex(Seed/2))TownFamilies[Seed/2]|=Market ? 1:2;
            }
            if(Id==TEXT("FireTraining") && TeamSize==3)
            {
                const bool Tower=L.FeatureNames.Contains(TEXT("Killhouse"));
                TestTrue(TEXT("each 3v3 hall has exactly one family"),Tower!=L.FeatureNames.Contains(TEXT("Sugarcane")));
                if(Seed>=0 && FireFamilies.IsValidIndex(Seed/2))FireFamilies[Seed/2]|=Tower ? 1:2;
            }
            const bool District=L.FeatureNames.Contains(TEXT("Alleys.DistrictGraph"));
            if(District)
            {
                TestTrue(TEXT("Classic pairs the long road, catwalk and tunnel"),L.LayoutSymmetry==EERTemplateSymmetry::HalfTurn &&
                    L.DistrictAccesses==3 && L.DistrictRoutes.Num()==6);
                TestEqual(TEXT("Two uphill ramps and two pits"),L.GroundRoutes.Num(),4);
                for(int32 I=0;I<3 && L.DistrictRoutes.IsValidIndex(I+3);++I)
                {
                    const auto& A=L.DistrictRoutes[I];
                    const auto& Mate=L.DistrictRoutes[I+3];
                    if(!TestEqual(TEXT("Matching route lengths"),A.Num(),Mate.Num()))continue;
                    for(int32 K=0;K<A.Num();++K)
                        TestTrue(TEXT("Half-turn preserves elevation"),FVector(-A[K].X,-A[K].Y,A[K].Z).Equals(Mate[K],.01));
                }
            }
            else if(Id==TEXT("MiddleEasternAlleys") && (TeamSize==3 || TeamSize==4))
            {
                if(AlleyFamilies.IsEmpty())AlleyFamilies.SetNum(Count/3);
                if(Seed>=0 && AlleyFamilies.IsValidIndex(Seed/3))AlleyFamilies[Seed/3].Add(L.AlleyProfile);
                const bool Monastery=L.AlleyProfile==EERAlleyProfile::Monastery;
                const bool Mirage=L.AlleyProfile==EERAlleyProfile::Mirage;
                TestTrue(TEXT("small teams get a district family"),L.AlleyProfile!=EERAlleyProfile::Classic);
                TestEqual(TEXT("district surface approaches match family"),L.DistrictRoutes.Num(),Mirage || Monastery ? 3:2);
                TestEqual(TEXT("underground rotation matches family"),L.UnderpassAxis,Monastery ? 0:Mirage ? 2:1);
                if(Monastery)
                {
                    TestTrue(TEXT("paired surface routes around a raised cloister"),L.AlleyCloister.IsValid && L.UnderpassRoute.IsEmpty());
                    const float Center=ERProcedural::AlleyGroundHeight(L,FVector2D::ZeroVector);
                    for(float Side:{-1.f,1.f})TestTrue(TEXT("court overlooks both lower streets"),
                        Center-ERProcedural::AlleyGroundHeight(L,{Side*L.ArenaSize.X*.31,0})>120);
                }
            }
            if(!District && Id==TEXT("MiddleEasternAlleys") && TeamSize==3)
            {
                TestTrue(TEXT("3v3 central cross alley has multiple elbows"),L.RoomAccessRoutes.Num()>=2 && L.RoomAccessRoutes[0].Num()>=4);
                if(!L.RoomAccessRoutes.IsEmpty())
                {
                    double MinY=0,MaxY=-10000;
                    for(const auto& Point:L.RoomAccessRoutes[0]){MinY=FMath::Min(MinY,Point.Y);MaxY=FMath::Max(MaxY,Point.Y);}
                    TestTrue(TEXT("3v3 central cross alley changes level in plan by at least3m"),MaxY-MinY>=300);
                }
                double CentralHouseArea=0;
                for(const auto& House:L.Houses)
                {
                    const auto Size=House.Frame.GetScale3D();
                    const FBox Footprint=FBox(-FVector(Size.X,Size.Y,0)*.5,FVector(Size.X,Size.Y,0)*.5+FVector(0,0,Size.Z)).TransformBy(FTransform(House.Frame.GetRotation(),House.Frame.GetLocation()));
                    const double Depth=FMath::Max(0.,FMath::Min(1000.,Footprint.Max.Y)-FMath::Max(-1000.,Footprint.Min.Y));
                    CentralHouseArea+=Footprint.GetSize().X*Depth/10000.;
                }
                TestTrue(TEXT("3v3 center contains at least80m2 of house footprints in its middle20m band"),CentralHouseArea>=80.);
                TestEqual(TEXT("3v3 center is a built district rather than a reserved square"),L.DistrictOpenHalfDepth,0.f);
            }
            if(Id==TEXT("CentralBuilding") && ERProcedural::CentralFamily(*T,TeamSize,Seed)==ERProcedural::ECentralFamily::None && L.CrossingRule!=EERCrossingRule::ClimbableWall)TestTrue(TEXT("undivided and railing arenas are near square"),FMath::Max(L.ArenaSize.X,L.ArenaSize.Y)<=FMath::Min(L.ArenaSize.X,L.ArenaSize.Y)*1.1f);
            if(Id==TEXT("FireTraining"))TestEqual(TEXT("procedural hall has no nave grid"),L.WarehouseNaves,0);
            if(Id==TEXT("FireTraining"))TestTrue(TEXT("training hall stays compact"),FMath::Max(L.ArenaSize.X,L.ArenaSize.Y)<=FMath::Min(L.ArenaSize.X,L.ArenaSize.Y)*1.5f);
            if(Id==TEXT("Village") && TeamSize>=2)
            {
                if(TeamSize>=3 && L.VillageGeography!=1)TestTrue(TEXT("village block count grows with ground area"),L.VillageBlocks.Num()>=FMath::Clamp((TeamSize+1)/2,2,5));
                TestTrue(TEXT("village has distributed paired ground shelters"),L.LowCovers.Num()>=2*FMath::CeilToInt(L.ArenaSize.X*L.ArenaSize.Y/15000000));
                for(int32 I=0;I<L.LowCovers.Num();I+=2)TestTrue(TEXT("ground shelter bounds are half-turn pairs"),L.LowCovers[I].TransformBy(FTransform(FRotator(0,180,0))).GetCenter().Equals(L.LowCovers[I+1].GetCenter(),.02));
            }
            if(TeamSize<=2)
            {
                TestTrue(TEXT("central villa has a playable upper level"),Id!=TEXT("CentralBuilding") || L.BuildingFloors==TeamSize+1);
                TestTrue(TEXT("compact alleys have two approaches"),Id!=TEXT("MiddleEasternAlleys") || District || L.DistrictAccesses==2);
                TestTrue(TEXT("compact training hall has no nave grid"),Id!=TEXT("FireTraining") || L.WarehouseNaves==0);
                TestTrue(TEXT("compact village has one or two central blocks"),Id!=TEXT("Village") || L.VillageGeography==1 || L.VillageBlocks.Num()==1 || (TeamSize==2 && L.VillageBlocks.Num()==2));
            }
            if(Id==TEXT("Village") && T->Village.Watercourses)
            {
                const FString Case=FString::Printf(TEXT("Village seed%d"),Seed);
                TestEqual(*(Case+TEXT(" selects its geography from the match seed")),L.VillageGeography,ERProcedural::VillageProfile(Seed));
                TestEqual(*(Case+TEXT(" water footprint matches profile")),!L.PoolWater.IsEmpty(),L.VillageGeography!=0);
                if(L.VillageGeography==1)
                {
                    TestEqual(*(Case+TEXT(" river has both bridges")),L.VillageWaterCrossings.Num(),2);
                    TestTrue(*(Case+TEXT(" river has a ford")),L.VillageFord.Num()>2);
                }
                TestTrue(*(Case+TEXT(" bridge count is paired")),L.VillageWaterCrossings.Num()==0 || L.VillageWaterCrossings.Num()==2);
                for(const auto* Starts:{&L.AlphaSpawns,&L.OmegaSpawns})for(const auto& Start:*Starts)
                    if(L.VillageGeography)TestTrue(*(Case+TEXT(" keeps spawn terrain dry")),ERProcedural::VillageGeographyWaterDepth(L,FVector2D(Start.GetLocation()))<=0);
            }
            if(Seeds.Contains(Seed))
            {
                TestTrue(TEXT("repeat seed accepted"),ERProcedural::Build(C,B,Again));
                TestEqual(TEXT("deterministic bounds"),L.ArenaSize,Again.ArenaSize);TestEqual(TEXT("deterministic panel count"),L.Panels.Num(),Again.Panels.Num());
                if(L.VillageGeography)
                {
                    TestTrue(TEXT("deterministic Village geography heights"),L.TerrainHeights==Again.TerrainHeights);
                    TestTrue(TEXT("deterministic Village bridges"),L.VillageWaterCrossings==Again.VillageWaterCrossings);
                }
                TArray<TPair<FVector,FVector>> Rays;
                if(!L.KillhouseApproaches.IsEmpty() || !L.SugarcaneApproaches.IsEmpty())
                {
                    // Export the tower positions from the live meshes and intact cell collision.
                    if(!PlanMap)
                    {
                        UWorld::InitializationValues V;V.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
                        PlanWorld=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&V);
                        if(!TestNotNull(TEXT("plan collision world"),PlanWorld))return false;
                        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(PlanWorld);
                        PlanMap=PlanWorld->SpawnActor<AERProceduralMap>();
                        if(!TestNotNull(TEXT("plan collision map"),PlanMap))return false;
                    }
                    PlanMap->LayoutConfig=C;
                    if(!TestTrue(TEXT("training plan has intact world collision"),PlanMap->Regenerate()))return false;
                    if(!TestTrue(TEXT("training views validated before export"),ERPlayability::InitialSpawnsOccludedInWorld(
                        PlanWorld,PlanMap->GetActorTransform(),PlanMap->GetLayout(),&Rays)) ||
                        !TestEqual(TEXT("physical sightlines for each training approach"),Rays.Num(),2*L.KillhouseApproaches.Num()+L.SugarcaneApproaches.Num()))return false;
                }
                Plans.Add(MakeShared<FJsonValueObject>(Plan(L,C,Id,TeamSize,Seed,Rays)));
                UE_LOG(LogTemp,Display,TEXT("ER_MAP_PLAN template=%s team=%d seed=%d dimensions_m=%.2fx%.2f spawn_zones=%d"),*Id,TeamSize,Seed,L.ArenaSize.X/100,L.ArenaSize.Y/100,L.SpawnZones.Num()/2);
            }
        }
        if(Count>=32 && TeamSize>=2 && TeamSize<=3)
        {
            if(Id==TEXT("Village"))TestTrue(TEXT("small Village samples multiple central block counts"),BlockCounts.Num()>=2);
            if(Id==TEXT("Village"))TestTrue(TEXT("small plans sample multiple arena proportions"),Bounds.Num()>=4);
        }
        TestEqual(TEXT("authored central recipe untouched"),T->CentralBuilding.ArenaMin,OriginalCentral);TestEqual(TEXT("authored town recipe untouched"),T->Town.ArenaMin,OriginalTown);TestEqual(TEXT("authored village recipe untouched"),T->Village.MaxCentralBlocks,OriginalBlocks);
        for(uint8 Pair:TownFamilies)TestEqual(TEXT("one Chinatown and one Inferno in each seed pair"),int32(Pair),3);
        for(uint8 Pair:FireFamilies)TestTrue(TEXT("each aligned pair of Fire Training seeds includes both families"),Pair==3);
        for(const auto& Triple:AlleyFamilies)TestEqual(TEXT("each group of three Alleys seeds includes all families"),Triple.Num(),3);
        UE_LOG(LogTemp,Display,TEXT("ER_MAP_SIZING_VERIFIED template=%s team=%d seeds=%d"),*Id,TeamSize,Cases.Num());
    }
    FString JSON;auto Writer=TJsonWriterFactory<>::Create(&JSON);FJsonSerializer::Serialize(Plans,Writer);
    FString Directory=FPaths::ProjectSavedDir()/TEXT("Testing/MapPlans");
    FString Filter;
    if(FParse::Value(FCommandLine::Get(),TEXT("ERMapPlanTemplates="),Filter,false))
    {
        TArray<FString> Sorted=Ids;
        Sorted.Sort();
        Directory/=FString::Join(Sorted,TEXT("-"));
    }
    IFileManager::Get().MakeDirectory(*Directory,true);
    return TestTrue(TEXT("native plan export saved"),FFileHelper::SaveStringToFile(JSON,*(Directory/FString::Printf(TEXT("plans-%dv%d.json"),TeamSize,TeamSize)),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERAlleyGalleriesTest,"EclipseRecoil.Maps.AlleyGalleries",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERAlleyGalleriesTest::RunTest(const FString&)
{
    FERProceduralConfig C;
    C.TemplateAsset=LoadObject<UERMapTemplate>(nullptr,TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_MiddleEasternAlleys"));
    if(!TestNotNull(TEXT("Alleys template"),C.TemplateAsset.Get()))return false;
    C.bAlleyGalleries=true;
    TSet<int32> Heights;
    bool bIndependentBases=false;
    for(int32 Team=2;Team<=8;++Team)for(int32 Seed:{1,42,615})
    {
        C.ExpectedTeamSize=Team;
        C.Seed=Seed;
        FERProceduralLayout L;
        const FString Label=FString::Printf(TEXT("Galleries team %d seed %d"),Team,Seed);
        if(!TestTrue(Label,ERAlleyGraphLayout::BuildDistricts(C,L,FERCellSettings{})))continue;
        const double Target=ERProcedural::TargetAreaM2(Team,C.TemplateAsset->Archetype);
        TestTrue(Label+TEXT(" footprint"),FMath::Abs(L.DistrictFootprintM2-Target)<=Target*.1);
        TestTrue(Label+TEXT(" paired starts"),L.AlphaSpawns.Num()>=Team && L.AlphaSpawns.Num()==L.OmegaSpawns.Num());
        if(L.SpawnZones.Num()==2)
            bIndependentBases|=(L.SpawnZones[0].Center+L.SpawnZones[1].Center).Size2D()>50.;
        for(const auto& Ramp:L.GroundRoutes)
            if(Ramp.Num()==2)Heights.Add(FMath::RoundToInt(Ramp.Last().Z-Ramp[0].Z));
    }
    TestTrue(TEXT("Galleries varies upper elevation"),Heights.Num()>1);
    TestTrue(TEXT("Bases can move independently"),bIndependentBases);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERMapSizingPhysicsTest,"EclipseRecoil.Maps.TeamSizingPhysics",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERMapSizingPhysicsTest::RunTest(const FString&)
{
    int32 TeamSize=2;FParse::Value(FCommandLine::Get(),TEXT("ERMapPlanTeamSize="),TeamSize);
    const auto Ids=ERMapTestTemplates();
    FString SeedString=TEXT("42,73,7919");FParse::Value(FCommandLine::Get(),TEXT("ERMapPhysicsSeeds="),SeedString,false);
    TArray<FString> SeedWords;SeedString.ParseIntoArray(SeedWords,TEXT(","));TArray<int32> Seeds;for(const auto& S:SeedWords)Seeds.Add(FCString::Atoi(*S));
    for(const auto& Id:Ids)
    {
        auto* T=LoadObject<UERMapTemplate>(nullptr,*(TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_")+Id));if(!TestNotNull(*Id,T))return false;
        UWorld::InitializationValues V;V.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true);
        auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&V);if(!World)return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        auto* Map=World->SpawnActor<AERProceduralMap>();Map->LayoutConfig.TemplateAsset=T;Map->LayoutConfig.ExpectedTeamSize=TeamSize;Map->bCeilings=false;
        Map->LayoutConfig.bAlleyGalleries=FParse::Param(FCommandLine::Get(),TEXT("ERAlleyGalleries"));
        for(int32 Seed:Seeds)
        {
        Map->LayoutConfig.Seed=Seed;
        if(TestTrue(*(Id+TEXT(" physical generation")),Map->Regenerate()))
        {
            const auto& L=Map->GetLayout();TestTrue(TEXT("valid calibrated cells"),Map->ValidateCells());
            if(!L.PoolWater.IsEmpty() && !L.VillageGeography && !L.FeatureNames.Contains(TEXT("VillaWaterfront")))
            {
                auto* Water=NewObject<UDynamicMeshComponent>(Map);
                ERProcedural::BuildWaterSurface(Water,L);
                const auto& SurfaceMesh=*Water->GetMesh();
                if(TestEqual(TEXT("one two-triangle plane per reach"),SurfaceMesh.TriangleCount(),2*L.PoolWater.Num()))
                    for(int32 I=0;I<L.PoolWater.Num();++I)
                    {
                        const FBox& Bounds=L.PoolWater[I];
                        for(int32 J=0;J<4;++J)
                            TestTrue(TEXT("rendered waterline matches volume top"),
                                FMath::IsNearlyEqual(SurfaceMesh.GetVertex(I*4+J).Z,Bounds.Max.Z,.01));
                        FVector Sample=L.WaterFrame.RotateVector(Bounds.GetCenter()),Splash;
                        Sample.Z=Bounds.Max.Z-2;
                        TestTrue(TEXT("water queries agree with surface"),Map->WaterSurfaceAt(Sample,Splash) &&
                            FMath::IsNearlyEqual(Splash.Z,Bounds.Max.Z,.01) && FMath::IsNearlyEqual(Map->WaterDepthAt(Sample),2.f,.01f));
                    }
            }
            TestTrue(TEXT("all spawn zones and their exits pass real collision"),ERProcedural::SpawnZonesClearInWorld(World,Map->GetActorTransform(),L));
            FCollisionQueryParams Q(SCENE_QUERY_STAT(ERMapSizingPhysics),false);FHitResult Hit;const auto Capsule=FCollisionShape::MakeCapsule(34,92.5);
            if(Id==TEXT("Ruins"))
            {
                const double Gross=L.ArenaSize.X*L.ArenaSize.Y/10000.;
                const int32 PolygonCounts[]={10,12,8};
                const uint32 CourtPlan=TeamSize<3 ? 0u:(uint32(Seed)/2+uint32(Seed)/10)%3;
                TestTrue(TEXT("Ruins excludes the recessed perimeter and seeded enclosed courtyards"),
                    L.InaccessibleGroundPolygons.Num()==PolygonCounts[CourtPlan]+(L.FeatureNames.Contains(TEXT("FlankCanal")) ? 2:0) && ERProcedural::PlayableAreaM2(L)<Gross*.72);
                for(const auto& Polygon:L.InaccessibleGroundPolygons)
                {
                    // Probe several points, including concave exclusions whose centroid may be outside.
                    const FBox Bounds(Polygon);
                    bool Probed=false;
                    for(double U:{.25,.5,.75})for(double FractionY:{.25,.5,.75})
                    {
                        const FVector P(FMath::Lerp(Bounds.Min.X,Bounds.Max.X,U),FMath::Lerp(Bounds.Min.Y,Bounds.Max.Y,FractionY),0);
                        if(ERProcedural::OnFlatGround(L,FVector2D(P)) ||
                            World->OverlapBlockingTestByChannel(P+FVector(0,0,115),FQuat::Identity,ECC_Pawn,Capsule,Q))continue;
                        TestFalse(TEXT("an excluded court has no hidden supporting floor"),World->LineTraceTestByChannel(P+FVector(0,0,5),P-FVector(0,0,45),ECC_WorldStatic,Q));
                        Probed=true;break;
                    }
                    TestTrue(TEXT("physical sample in each exclusion"),Probed);
                }
                TestTrue(TEXT("Ruins intact banks block opposing sight and shots"),ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L));
                const bool Flank=TeamSize>=3 && (uint32(Seed)&3u)==1u;
                TestEqual(TEXT("seed chooses one or two distinct bridge decks"),L.RooftopRoutes.Num(),!Flank && (uint32(Seed)&1u) ? 2:1);
                TestEqual(TEXT("dry central street selection"),bool(L.RuinsDryStreet.IsValid),!Flank && TeamSize>=3 && (uint32(Seed)&1u)!=0);
                if(L.RuinsDryStreet.IsValid)
                {
                    auto Ceiling=[&](double From,double To,double Expected)
                    {
                        return World->LineTraceSingleByChannel(Hit,{0,0,From},{0,0,To},ECC_Visibility,Q)
                            && FMath::IsNearlyEqual(Hit.ImpactPoint.Z,Expected,1.);
                    };
                    TestTrue(TEXT("former bed is dry at ground level"),
                        Map->WaterDepthAt({0,0,-170})==0 && Ceiling(90,-60,0));
                    TestTrue(TEXT("ground-level tunnel has a ceiling"),Ceiling(110,300,L.RuinsPassageRoof.Min.Z));
                    for(const auto& Box:L.PoolWater)
                        TestFalse(TEXT("water volume stays out of the reclaimed street"),
                            Box.Min.X<L.RuinsDryStreet.Max.X-.1 && Box.Max.X>L.RuinsDryStreet.Min.X+.1);
                }
                // Check every reach, including the narrow slices along a diagonal bank.
                for(const FBox& Reach:L.PoolWater)
                {
                    const FVector Top(Reach.GetCenter().X,Reach.GetCenter().Y,Reach.Max.Z);
                    for(const FVector& Corner:{FVector(Reach.Min.X,Reach.Min.Y,Reach.Max.Z),FVector(Reach.Max.X,Reach.Max.Y,Reach.Max.Z)})
                        TestTrue(TEXT("Ruins water stays 85 cm below dry ground"),
                            FMath::IsNearlyEqual(L.WaterFrame.RotateVector(Corner).Z,-85.,.01));
                    FVector Surface;
                    TestTrue(TEXT("Ruins water surface query matches the common level"),
                        Map->WaterSurfaceAt(L.WaterFrame.RotateVector(Top-FVector(0,0,1)),Surface) &&
                        FMath::IsNearlyEqual(Surface.Z,-85.,.01));
                }
                const auto& Channel=L.CrossingRoutes[0];
                if(TestEqual(TEXT("canal route stations"),Channel.Num(),Flank ? 4:L.RuinsDryStreet.IsValid ? 10:(TeamSize>=3 ? 4:6)))
                {
                    const FVector Axis=Flank ? Channel[2]-Channel[1]:L.WaterFrame.RotateVector(FVector::XAxisVector);
                    TestTrue(TEXT("seeded river angle is within 45 degrees"),FMath::Abs(Axis.Y)<=FMath::Abs(Axis.X)+.1);
                    for(int32 I=1;I<Channel.Num();++I)
                    {
                        const FVector A=Channel[I-1],B=Channel[I];
                        if(World->SweepSingleByChannel(Hit,A,B,FQuat::Identity,ECC_Pawn,Capsule,Q))
                            AddError(FString::Printf(TEXT("Ruins seed%d blocked canal segment %d at %s on %s, normal %s"),Seed,I,
                                *Hit.ImpactPoint.ToString(),*GetNameSafe(Hit.GetComponent()),*Hit.ImpactNormal.ToString()));
                        for(double Fraction:{0.,.25,.5,.75,1.})
                        {
                            const FVector Feet=FMath::Lerp(A,B,Fraction)-FVector(0,0,100);
                            if(!L.RuinsDryStreet.IsValid || FMath::Abs(L.WaterFrame.UnrotateVector(Feet).X)>L.RuinsDryStreet.Max.X+135)
                                TestTrue(TEXT("each wet reach contains water"),Map->WaterDepthAt(Feet)>=84);
                        }
                    }
                }
                for(const FVector& Mouth:{L.WaterFrame.UnrotateVector(Channel[0]),L.WaterFrame.UnrotateVector(Channel.Last())})
                {
                    if(Flank && Mouth.Equals(Channel[0]))continue; // Only the outer mouth meets the perimeter.
                    const auto* Reach=L.PoolWater.FindByPredicate([&](const FBox& Box)
                    {
                        return Box.IsInsideXY(Mouth);
                    });
                    if(!TestNotNull(TEXT("terminal canal reach"),Reach))continue;
                    const double Side=FMath::Sign(Mouth.X),EndX=Side<0 ? Reach->Min.X:Reach->Max.X;
                    auto TraceGrade=[&](double Y,double Expected)
                    {
                        const FVector Sample=L.WaterFrame.RotateVector({Mouth.X,Y,0});
                        if(TestTrue(TEXT("canal approach has physical ground"),World->LineTraceSingleByChannel(Hit,Sample+FVector(0,0,45),Sample-FVector(0,0,200),ECC_WorldStatic,Q)))
                            TestTrue(TEXT("physical bank and channel heights match the layout"),FMath::IsNearlyEqual(Hit.ImpactPoint.Z,Expected,1.));
                    };
                    for(double Edge:{-1.,1.})
                    {
                        const double Shore=Edge<0 ? Reach->Min.Y:Reach->Max.Y;
                        TraceGrade(Shore+Edge*140,0.);
                        TraceGrade(Shore,Reach->Max.Z);
                    }
                    TraceGrade(Mouth.Y,Reach->Min.Z);
                    FVector Surface;
                    TestTrue(TEXT("water surface is below the dry grass and above the bed"),
                        Map->WaterSurfaceAt(L.WaterFrame.RotateVector({Mouth.X,Mouth.Y,Reach->Min.Z}),Surface) && Surface.Z<0 && Surface.Z>Reach->Min.Z &&
                        FMath::IsNearlyEqual(Surface.Z,Reach->Max.Z,.1) && Map->WaterDepthAt(L.WaterFrame.RotateVector({Mouth.X,Mouth.Y,0}))==0.);

                    for(double Fraction:{.04,.5,.96})
                    {
                        const double AtY=FMath::Lerp(Reach->Min.Y,Reach->Max.Y,Fraction);
                        const FVector Start=L.WaterFrame.RotateVector({Mouth.X,AtY,Reach->Max.Z+25}),Beyond=L.WaterFrame.RotateVector({EndX+Side*40,AtY,Reach->Max.Z+25});
                        if(TestTrue(TEXT("wet reach ends against solid masonry"),World->LineTraceSingleByChannel(Hit,Start,Beyond,ECC_Visibility,Q)))
                        {
                            TestTrue(TEXT("water reaches the back wall across the full mouth"),
                                FMath::Abs(EndX-L.WaterFrame.UnrotateVector(Hit.ImpactPoint).X)<50 && Map->WaterDepthAt(L.WaterFrame.RotateVector({L.WaterFrame.UnrotateVector(Hit.ImpactPoint).X-Side*2,AtY,Reach->Min.Z}))>20);
                        }
                        const FVector Under=L.WaterFrame.RotateVector({EndX-Side*80,AtY,Reach->Max.Z+20});
                        TestTrue(TEXT("water extends under a physical stone ceiling"),World->LineTraceTestByChannel(Under,Under+FVector(0,0,200),ECC_WorldStatic,Q));
                    }
                }
                if(Flank)
                {
                    TestTrue(TEXT("all river reaches occupy one flank"),!L.PoolWater.ContainsByPredicate([&](const FBox& B){return B.Min.X*L.PoolWater[0].GetCenter().X<=0 || B.Max.X*L.PoolWater[0].GetCenter().X<=0;}));
                    const auto& Wet=L.PoolWater[0];
                    TestTrue(TEXT("water lies entirely on one flank"),Wet.Min.X*Wet.Max.X>0);
                    for(const auto& P:L.CrossingRoutes[1])
                        TestTrue(TEXT("court alley stays on the opposite dry flank"),
                            P.X*Wet.GetCenter().X<0 && Map->WaterDepthAt(P-FVector(0,0,270))==0);
                    const auto Center=L.RuinsPassageRoof.GetCenter();
                    TestTrue(TEXT("street passes under physical tunnel roof"),World->LineTraceTestByChannel(
                        FVector(Center.X,0,110),FVector(Center.X,0,310),ECC_Visibility,Q));
                }
                TestTrue(TEXT("no bridge stairs"),L.StairRoutes.IsEmpty());
                for(const auto& Deck:L.RooftopRoutes)
                {
                    TestTrue(TEXT("gatehouse interrupts the straight approach to each ramp"),
                        World->LineTraceTestByChannel(Deck[0]-L.WaterFrame.RotateVector({0,275,0}),Deck[0],ECC_Visibility,Q));
                    FVector Bed=(Deck[0]+Deck.Last())*.5;Bed.Z=L.PoolWater[0].Min.Z;
                    TestTrue(TEXT("water below the bridge only"),Map->WaterDepthAt(Bed)==85 && Map->WaterDepthAt(Bed+FVector(0,0,170))==0);
                    TestTrue(TEXT("low span has standing clearance"),World->LineTraceSingleByChannel(Hit,Bed+FVector(0,0,100),Bed+FVector(0,0,400),ECC_Visibility,Q)
                        && FMath::IsNearlyEqual(Hit.ImpactPoint.Z,40.,1.));
                }
            }
            if(Id==TEXT("Town") && TeamSize==3)
            {
                const bool Market=L.FeatureNames.Contains(TEXT("Chinatown"));
                TestTrue(TEXT("opposing Town spawn banks block sight and shots"),ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L));
                const FVector Mid(0,0,180);
                TestEqual(TEXT("market arcade is roofed, Inferno mid is open"),World->LineTraceTestByChannel(Mid,Mid+FVector(0,0,1800),ECC_Visibility,Q),Market);
                for(const auto& Path:L.TownInteriorRoutes)
                {
                    const FVector Inside=(Path[1]+Path[2])*.5;
                    TestTrue(TEXT("indoor alternative passes under a real ceiling"),World->LineTraceTestByChannel(Inside,Inside+FVector(0,0,400),ECC_Visibility,Q));
                }
                if(!Market)for(const auto& TownLane:L.TownStreetRoutes)
                    for(ECollisionChannel Channel:{ECC_Visibility,ECC_GameTraceChannel1})
                        TestTrue(TEXT("Banana bend interrupts the end-to-end line"),World->LineTraceTestByChannel(
                            TownLane[0]+FVector(0,0,65),TownLane.Last()+FVector(0,0,65),Channel,Q));
                UE_LOG(LogTemp,Display,TEXT("ER_TOWN_FAMILY seed=%d name=%s interiors=%d streets=%d starts=%d"),Seed,Market ? TEXT("Chinatown"):TEXT("Inferno"),L.TownInteriorRoutes.Num(),L.TownStreetRoutes.Num(),L.AlphaSpawns.Num()+L.OmegaSpawns.Num());
            }
            if(Id==TEXT("FireTraining") && TeamSize==3)
            {
                const bool Tower=L.FeatureNames.Contains(TEXT("Killhouse"));
                TestTrue(TEXT("one training family"),Tower!=L.FeatureNames.Contains(TEXT("Sugarcane")));
                TestTrue(TEXT("central tower or connected industrial walkways"),Tower ? L.WarehouseCatwalks.Num()==1:L.WarehouseCatwalks.Num()>=4);
                if(Tower)
                {
                    TestEqual(TEXT("both halves have the classroom and yard"),L.KillhouseApproaches.Num(),2);
                    TArray<TPair<FVector,FVector>> Rays;
                    TestTrue(TEXT("classroom fork, low wall, spawn screening and exclusive tower views"),
                        ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L,&Rays));
                    TestEqual(TEXT("one tower witness per usable exit and classroom"),Rays.Num(),4);
                    for(const auto& Ray:Rays)
                        TestFalse(TEXT("the tower sightline drawn in the plan is physically open"),
                            World->LineTraceTestByChannel(Map->GetActorTransform().TransformPosition(Ray.Key),Map->GetActorTransform().TransformPosition(Ray.Value),ECC_Visibility,Q));
                    UE_LOG(LogTemp,Display,TEXT("ER_KILLHOUSE_CLASSROOM seed=%d classrooms=%d door_rays=%d"),Seed,L.KillhouseApproaches.Num(),Rays.Num());
                }
                TestTrue(TEXT("two alternative ground routes"),L.GroundRoutes.Num()>=2);
                if(!Tower)
                {
                    TArray<TPair<FVector,FVector>> Rays;
                    TestTrue(TEXT("covered sugar forks, bridge sees the gap, returns and all spawns screened"),
                        ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L,&Rays));
                    TestEqual(TEXT("both yards have an independently visible gap"),Rays.Num(),2);
                    for(const auto& Side:L.SugarcaneApproaches)
                    {
                        const auto& Belt=Side.Conveyor;
                        auto* Walker=World->SpawnActor<AERCharacter>(Belt[0],FRotator::ZeroRotator);
                        if(!TestNotNull(TEXT("standing pawn at conveyor"),Walker))continue;
                        auto* Move=CastChecked<UERMovement>(Walker->GetCharacterMovement());
                        Move->bRunPhysicsWithNoController=true;Move->SetMovementMode(MOVE_Walking);
                        for(int32 Dir:{1,-1})
                        {
                            int32 Goal=Dir>0 ? 1:Belt.Num()-2;
                            for(int32 Tick=0;Tick<600 && Belt.IsValidIndex(Goal);++Tick)
                            {
                                const FVector To=Belt[Goal]-Walker->GetActorLocation();
                                if(To.Size2D()<15 && FMath::Abs(To.Z)<35){Goal+=Dir;continue;}
                                Move->MoveAutonomous(0,1.f/60,0,To.GetSafeNormal2D()*Move->GetMaxAcceleration());
                            }
                            if(Belt.IsValidIndex(Goal)){AddError(FString::Printf(TEXT("Sugarcane conveyor seed=%d dir=%d stopped=%s target=%s"),Seed,Dir,*Walker->GetActorLocation().ToString(),*Belt[Goal].ToString()));break;}
                            Move->StopMovementImmediately();
                        }
                        Walker->Destroy();
                    }
                    UE_LOG(LogTemp,Display,TEXT("ER_SUGARCANE_CHECK seed=%d yards=%d gap_views=%d starts=%d"),Seed,L.SugarcaneApproaches.Num(),Rays.Num(),L.AlphaSpawns.Num()+L.OmegaSpawns.Num());
                }
                for(const auto& Path:L.CrossingRoutes)for(int32 I=1;I<Path.Num();++I)
                {
                    const int32 Steps=FMath::Max(1,FMath::CeilToInt32(FVector::Dist(Path[I-1],Path[I])/60));
                    for(int32 J=0;J<=Steps;++J)
                    {
                        const auto P=FMath::Lerp(Path[I-1],Path[I],double(J)/Steps);
                        if(!World->LineTraceSingleByChannel(Hit,P,P-FVector(0,0,106),ECC_WorldStatic,Q) || FMath::Abs(P.Z-Hit.ImpactPoint.Z-100)>2)
                        {AddError(FString::Printf(TEXT("Fire Training seed %d missing upper floor at %s"),Seed,*P.ToString()));break;}
                    }
                }
                // Check both ground approaches across the central five metres.
                // Look along each high route, including between its turns.
                TArray<FVector> Eyes;
                for(const auto& Path:L.CrossingRoutes)for(int32 I=1;I<Path.Num();++I)
                {
                    const int32 Steps=FMath::Max(1,FMath::CeilToInt32(FVector::Dist2D(Path[I-1],Path[I])/100));
                    for(int32 J=0;J<=Steps;++J)Eyes.Add(FMath::Lerp(Path[I-1],Path[I],double(J)/Steps)+FVector(0,0,77.5));
                }
                for(int32 Flank=0;Flank<FMath::Min(2,L.GroundRoutes.Num());++Flank)
                {
                    const auto& Ground=L.GroundRoutes[Flank];
                    bool Seen=false;
                    for(int32 I=1;I<Ground.Num() && !Seen;++I)
                    {
                        const auto& A=Ground[I-1];const auto& B=Ground[I];
                        if(A.Y*B.Y>=0)continue;
                        for(double Y:{-250.,-125.,0.,125.,250.})
                        {
                            const FVector Target=FMath::Lerp(A,B,(Y-A.Y)/(B.Y-A.Y))+FVector(0,0,50);
                            Seen=Eyes.ContainsByPredicate([&](const FVector& Eye){return !World->LineTraceTestByChannel(Eye,Target,ECC_Visibility,Q);});
                            if(Seen)break;
                        }
                    }
                    TestTrue(*FString::Printf(TEXT("Fire Training seed %d: upper route sees flank %d at mid"),Seed,Flank),Seen);
                }
                UE_LOG(LogTemp,Display,TEXT("ER_FIRE_FAMILY seed=%d family=%s crossings=%d starts=%d"),Seed,Tower ? TEXT("Killhouse"):TEXT("Sugarcane"),L.CrossingRoutes.Num(),L.AlphaSpawns.Num()+L.OmegaSpawns.Num());
            }
            if(L.AlleyProfile==EERAlleyProfile::Mirage && TeamSize==3)
            {
                TestEqual(TEXT("two playable window rooms"),L.MirageWindows.Num(),2);
                TestTrue(TEXT("windows see mid, both approaches are screened, all spawn slots hidden"),ERPlayability::AlleyViewsValidInWorld(World,Map->GetActorTransform(),L));
                for(const auto& W:L.MirageWindows)for(const auto* Route:{&W.Connector,&W.Flank})
                {
                    for(int32 I=1;I<Route->Num();++I)
                    {
                        const auto A=(*Route)[I-1],B=(*Route)[I];
                        if(World->SweepSingleByChannel(Hit,A,B,FQuat::Identity,ECC_Pawn,Capsule,Q))
                            AddError(FString::Printf(TEXT("Mirage connector seed %d blocked %s -> %s by %s"),Seed,*A.ToString(),*B.ToString(),*GetNameSafe(Hit.GetComponent())));
                        const int32 N=FMath::Max(1,FMath::CeilToInt32(FVector::Dist(A,B)/35));
                        for(int32 J=0;J<=N;++J)
                        {
                            const FVector Foot=FMath::Lerp(A,B,double(J)/N);
                            TestTrue(TEXT("Mirage connector has continuous floor support"),World->LineTraceTestByChannel(Foot,Foot-FVector(0,0,145),ECC_Visibility,Q));
                        }
                    }
                }
                UE_LOG(LogTemp,Display,TEXT("ER_MIRAGE_PHYSICS seed=%d windows=%d starts=%d"),Seed,L.MirageWindows.Num(),L.AlphaSpawns.Num()+L.OmegaSpawns.Num());
            }
            if(L.AlleyProfile==EERAlleyProfile::Dust)
            {
                TestEqual(TEXT("paired Mid and staggered Long doors"),L.DustDoors.Num(),6);
                for(const auto& Door:L.DustDoors)for(int32 I=1;I<Door.Passage.Num();++I)
                    for(float Side:{-12.f,0.f,12.f})
                    {
                        const FVector Margin(Side,0,0),A=Door.Passage[I-1]+Margin,B=Door.Passage[I]+Margin;
                        TestFalse(TEXT("Dust door clears a standing capsule in both directions with lateral margin"),
                            World->SweepTestByChannel(A,B,FQuat::Identity,ECC_Pawn,Capsule,Q) ||
                            World->SweepTestByChannel(B,A,FQuat::Identity,ECC_Pawn,Capsule,Q));
                    }
            }
            if(L.AlleyProfile==EERAlleyProfile::Monastery)
            {
                TestEqual(TEXT("paired cloister porticos only for 3v3"),L.MonasteryPorticos.Num(),TeamSize==3 ? 2:0);
                if(TeamSize==3)
                {
                    TestTrue(TEXT("walkable porticos, two supported roof routes, sheltered forks, visible crossing and screened spawns"),
                        ERPlayability::AlleyViewsValidInWorld(World,Map->GetActorTransform(),L));
                    UE_LOG(LogTemp,Display,TEXT("ER_PORTICO_PHYSICS seed=%d roofs=%d starts=%d"),Seed,L.MonasteryPorticos.Num(),L.AlphaSpawns.Num()+L.OmegaSpawns.Num());
                }
                const auto Center=L.AlleyCloister.GetCenter();
                const FVector Eye=Center+FVector(0,0,160);
                TestTrue(TEXT("standing route through the cloister has a solid pavilion overhead"),
                    World->LineTraceSingleByChannel(Hit,Eye,Eye+FVector(0,0,240),ECC_Visibility,Q) &&
                    FMath::IsNearlyEqual(Hit.ImpactPoint.Z,Center.Z+310.,2.));
                for(float Side:{-1.f,1.f})
                {
                    const FVector Opening=Eye+FVector(0,Side*(L.AlleyCloister.GetExtent().Y-100),0);
                    TestFalse(TEXT("cloister entry and exit open to the sky above the pavilion"),
                        World->LineTraceTestByChannel(Opening,Opening+FVector(0,0,350),ECC_Visibility,Q));
                }
            }
            for(const auto* Starts:{&L.AlphaSpawns,&L.OmegaSpawns})for(const auto& P:*Starts)
            {
                TestFalse(*(Id+TEXT(" clear standing spawn")),World->OverlapBlockingTestByChannel(P.GetLocation(),FQuat::Identity,ECC_Pawn,Capsule,Q));
                TestTrue(*(Id+TEXT(" supported spawn")),World->SweepSingleByChannel(Hit,P.GetLocation(),P.GetLocation()-FVector(0,0,125),FQuat::Identity,ECC_Pawn,FCollisionShape::MakeSphere(20),Q));
            }
            if(Id==TEXT("CentralBuilding"))
            {
                const bool Paired=L.FeatureNames.Contains(TEXT("VillaSpiralPatio")) || L.FeatureNames.Contains(TEXT("VillaTwinGallery"));
                const int32 FlightCount=(L.BuildingFloors-1)*(Paired ? 2:1)+int32(L.FeatureNames.Contains(TEXT("RooftopPool")));
                for(int32 Flight=0;Flight<FlightCount;++Flight)
                {
                    const auto& Path=L.StairRoutes[Flight];
                    const FVector Landing=Path.Last();
                    if(Paired)
                    {
                        auto* Pawn=World->SpawnActor<AERCharacter>(Path[0],FRotator::ZeroRotator);
                        if(!TestNotNull(TEXT("standing pawn at villa stair"),Pawn))continue;
                        auto* Movement=CastChecked<UERMovement>(Pawn->GetCharacterMovement());
                        Movement->bRunPhysicsWithNoController=true;
                        Movement->SetMovementMode(MOVE_Walking);
                        for(int32 Direction:{1,-1})
                        {
                            int32 Target=Direction>0 ? 1:Path.Num()-2;
                            for(int32 Frame=0;Frame<600 && Path.IsValidIndex(Target);++Frame)
                            {
                                const FVector To=Path[Target]-Pawn->GetActorLocation();
                                if(To.Size2D()<15 && FMath::Abs(To.Z)<35){Target+=Direction;continue;}
                                Movement->MoveAutonomous(0,1.f/60,0,To.GetSafeNormal2D()*Movement->GetMaxAcceleration());
                            }
                            if(Path.IsValidIndex(Target))
                            {
                                AddError(FString::Printf(TEXT("villa stair seed=%d flight=%d direction=%d target=%d pawn=%s goal=%s"),
                                    Seed,Flight,Direction,Target,*Pawn->GetActorLocation().ToString(),*Path[Target].ToString()));
                                break;
                            }
                            Movement->StopMovementImmediately();
                        }
                        Pawn->Destroy();
                    }
                    TestFalse(TEXT("villa stair landing clears the standing capsule"),
                        World->OverlapBlockingTestByChannel(Landing,FQuat::Identity,ECC_Pawn,Capsule,Q));
                    for(float Across:{-30.f,0.f,30.f})
                    {
                        const FVector Point=Landing+FVector(Across,0,0);
                        TestTrue(TEXT("villa landing supports the pawn at the upper floor elevation"),
                            World->LineTraceSingleByChannel(Hit,Point,Point-FVector(0,0,105),ECC_WorldStatic,Q) &&
                            FMath::IsNearlyEqual(Hit.ImpactPoint.Z,Landing.Z-100.,1.));
                    }
                }
            }
            if(L.FeatureNames.Contains(TEXT("VillaSpiralPatio")))
            {
                const float Side=L.CentralShape==4 ? 1.f:-1.f;
                const int32 FlightCount=2*(L.BuildingFloors-1);
                const auto& CellPanels=Map->GetCellWorld().GetPanels();
                for(int32 Flight=0;Flight<FlightCount;++Flight)
                {
                    const auto& Path=L.StairRoutes[Flight];
                    const FVector Hub=(Path[0]+Path.Last())*.5-FVector(Side*275,0,0);
                    for(int32 Step=1;Step<Path.Num()-1;++Step)
                    {
                        FVector From=Path[Step]-FVector(0,0,50);
                        FVector Outward=(From-Hub).GetSafeNormal2D();
                        if(Step==1 || Step==Path.Num()-2)
                        {
                            From.X=Hub.X+Side*145;
                            Outward=FVector(0,FMath::Sign(From.Y-Hub.Y),0);
                        }
                        FERCellId GlassCell;
                        TestTrue(TEXT("each spiral tread has pawn-blocking glass on its outer edge"),
                            World->LineTraceSingleByChannel(Hit,From,From+Outward*70,ECC_Pawn,Q) &&
                            Map->ResolveCell(Hit,GlassCell) && CellPanels.IsValidIndex(GlassCell.Panel) &&
                            CellPanels[GlassCell.Panel].Material==EERBlockMaterial::Glass);
                    }
                }
                for(float Half:{-1.f,1.f})
                {
                    bool SeenFromBalcony=false;
                    for(float Fraction:{.35f,.45f,.55f,.65f})
                    {
                        const FVector Target=L.CentralBuildingCenter+FVector(Side*FMath::Lerp(450.f,225.f,Fraction),
                            Half*FMath::Lerp(425.f,145.f,Fraction),172);
                        // The sample must actually be in open air.
                        if(World->LineTraceSingleByChannel(Hit,Target,Target+FVector(0,0,500),ECC_Visibility,Q))continue;
                        for(const FVector2D& Local:{FVector2D(450,394),FVector2D(340,394),FVector2D(260,115),FVector2D(260,210)})
                        {
                            const FVector Eye=L.CentralBuildingCenter+FVector(Side*Local.X,Half*Local.Y,492);
                            const FVector Body=Eye-FVector(0,0,72);
                            if(!World->OverlapBlockingTestByChannel(Body,FQuat::Identity,ECC_Pawn,Capsule,Q) &&
                                World->LineTraceSingleByChannel(Hit,Body,Body-FVector(0,0,105),ECC_WorldStatic,Q) &&
                                !World->LineTraceSingleByChannel(Hit,Eye,Target,ECC_Visibility,Q))SeenFromBalcony=true;
                        }
                    }
                    TestTrue(TEXT("standing balcony observer sees the open patio shortcut"),SeenFromBalcony);
                }
            }
            if(L.FeatureNames.Contains(TEXT("Bank")))
            {
                // Scan the full seam at intervals smaller than a pawn diameter. Check both
                // a walking player and the upper mesh course above the reach of a ground jump.
                const double Radius=L.ArenaSize.X*.5;
                for(double X=-Radius+40;X<Radius-40;X+=50)
                {
                    const bool Villa=L.CentralFootprints.ContainsByPredicate([&](const FBox& Rect)
                        {return X>=Rect.Min.X && X<=Rect.Max.X && Rect.Min.Y<=0 && Rect.Max.Y>=0;});
                    const bool Annex=L.SecondaryStructures.ContainsByPredicate([&](const FERLayoutSecondary& S)
                        {return FMath::Abs(X-S.Frame.GetLocation().X)<=S.Size.X*.5;});
                    if(Villa || Annex)continue;
                    for(double Z:{95.,330.})
                        if(!World->SweepSingleByChannel(Hit,{X,-100,Z},{X,100,Z},FQuat::Identity,ECC_Pawn,Capsule,Q))
                        {AddError(FString::Printf(TEXT("Bank seed%d open fence at x=%.0f z=%.0f"),Seed,X,Z));break;}
                }
                for(const auto& Annex:L.SecondaryStructures)
                {
                    const double X=Annex.Frame.GetLocation().X;
                    TestTrue(TEXT("each Bank annex has a complete crossing through its own front and back doors"),
                        L.CrossingRoutes.ContainsByPredicate([&](const TArray<FVector>& Path)
                        {return !Path.IsEmpty() && Path[0].Y<-500 && Path.Last().Y>500 &&
                            Path.ContainsByPredicate([&](const FVector& P){return FMath::Abs(P.Y)<1 && FMath::Abs(P.X-X)<1;});}));
                }
            }
            if(L.FeatureNames.Contains(TEXT("Safehouse")))
            {
                const auto& Flight=L.StairRoutes.Last();
                TestTrue(TEXT("garden stair crosses the Safehouse wall"),Flight[0].Y<0 && Flight.Last().Y>0);
                for(const FVector& P:Flight)
                {
                    TestFalse(TEXT("wall stair has standing clearance"),World->OverlapBlockingTestByChannel(P,FQuat::Identity,ECC_Pawn,Capsule,Q));
                    TestTrue(TEXT("wall stair supports the player"),World->LineTraceSingleByChannel(Hit,P,P-FVector(0,0,155),ECC_WorldStatic,Q));
                }
                for(int32 I=0;I<2 && I<L.Ladders.Num();++I)
                {
                    const auto& Ladder=L.Ladders[I];
                    const FVector Land=Ladder.Frame.TransformPosition({-86,0,Ladder.DeckHeight+95.});
                    if(!TestTrue(TEXT("roof ladder leads to a same-side lookout"),L.RooftopRoutes.IsValidIndex(I)))continue;
                    const auto& RoofPath=L.RooftopRoutes[I];
                    for(int32 Step=1;Step<RoofPath.Num();++Step)
                    {
                        const FVector P=RoofPath[Step];
                        TestTrue(TEXT("lookout stays in the same half"),Land.Y*P.Y>0);
                        TestFalse(TEXT("roof walk is unobstructed"),World->SweepSingleByChannel(Hit,RoofPath[Step-1],P,FQuat::Identity,ECC_Pawn,Capsule,Q));
                        TestTrue(TEXT("roof walk has support"),World->LineTraceSingleByChannel(Hit,P,P-FVector(0,0,145),ECC_WorldStatic,Q));
                    }
                    const FVector Eye=RoofPath.Last()+FVector(0,0,72);
                    const double Opposite=Land.Y<0 ? 1.:-1.;
                    TestFalse(TEXT("own-side roof landing has standing clearance"),World->OverlapBlockingTestByChannel(Land,FQuat::Identity,ECC_Pawn,Capsule,Q));
                    TestTrue(TEXT("own-side roof landing is supported"),World->LineTraceSingleByChannel(Hit,Land,Land-FVector(0,0,101),ECC_WorldStatic,Q));
                    bool Visible=false;
                    FString LastBlock;
                    for(double Fraction:{.77,.82,.87})for(double Across:{-.45,-.30,0.,.30,.45})
                    {
                        const FVector2D XY(Across*L.ArenaSize.X*.5,Opposite*Fraction*L.ArenaSize.Y*.5);
                        const FVector Feet(XY,ERProcedural::CentralGroundHeight(L,XY));
                        const FVector Target=Feet+FVector(0,0,172);
                        if(World->OverlapBlockingTestByChannel(Feet+FVector(0,0,100),FQuat::Identity,ECC_Pawn,Capsule,Q))continue;
                        if(World->LineTraceSingleByChannel(Hit,Eye,Target,ECC_Visibility,Q) ||
                            World->LineTraceSingleByChannel(Hit,Eye,Target,ECC_GameTraceChannel1,Q))
                            LastBlock=FString::Printf(TEXT(" eye=%s hit=%s at=%s target=%s"),*Eye.ToString(),*GetNameSafe(Hit.GetComponent()),*Hit.ImpactPoint.ToString(),*Target.ToString());
                        else Visible=true;
                    }
                    if(!Visible)AddError(FString::Printf(TEXT("Safehouse seed%d side%d has no view of the opposite base approach.%s"),Seed,I,*LastBlock));
                }
            }
            if(L.FeatureNames.Contains(TEXT("ScreenedOuterFlank")))
            {
                // The lateral crossing should give a standing player a screened stretch in each half.
                const auto& Flank=L.CrossingRoutes.Last();
                const auto* Sample=Flank.FindByPredicate([](const FVector& P){return FMath::Abs(P.Y+770)<35;});
                if(TestNotNull(TEXT("outer crossing includes the sheltered approach"),Sample))
                {
                    for(float Side:{-1.f,1.f})
                    {
                        const FVector2D Walk(Sample->X,Side*770);
                        const FVector Standing(Walk,ERProcedural::CentralGroundHeight(L,Walk)+172.5f);
                        const FVector Across=Standing-FVector(450,0,0);
                        for(const auto Channel:{ECC_Visibility,ECC_GameTraceChannel1})
                            TestTrue(TEXT("the flank screen interrupts the standing cross-yard line"),
                                World->LineTraceSingleByChannel(Hit,Across,Standing,Channel,Q));

                        const float BayY=Side*910;
                        double RoofUnderside=0;
                        for(float Offset:{-360.f,0.f,360.f})
                        {
                            const FVector2D P(Sample->X,BayY+Offset);
                            const FVector Eye(P,ERProcedural::CentralGroundHeight(L,P)+172.5f);
                            const bool Overhead=World->LineTraceSingleByChannel(Hit,Eye,Eye+FVector(0,0,300),ECC_Visibility,Q);
                            if(Overhead && Offset==0)RoofUnderside=Hit.ImpactPoint.Z;
                            TestEqual(TEXT("only the middle of the flank has overhead cover"),Overhead,Offset==0);
                        }
                        const FVector Villa=L.CentralBuildingCenter;
                        const double TopFloor=(L.BuildingFloors-1)*320.;
                        for(double Level:{TopFloor,L.CentralBuildingSize.Z})
                        for(float AlongFacade:{-.48f,0.f,.48f})
                        for(float AlongBay:{-50.f,0.f,50.f})
                        for(float Lateral:{-28.f,28.f})
                        for(float Height:{45.f,115.f,178.f})
                        {
                            const FVector Lookout=Villa+FVector(L.CentralBuildingSize.X*.5,
                                L.CentralBuildingSize.Y*AlongFacade,Level+172.5);
                            const FVector2D P(Sample->X+Lateral,BayY+AlongBay);
                            const FVector Target(P,ERProcedural::CentralGroundHeight(L,P)+Height);
                            // Trace the final part of the actual lookout ray. Villa walls or other
                            // intervening objects must never earn the shelter a passing result.
                            const double EntryFraction=(Sample->X-170-Lookout.X)/(Target.X-Lookout.X);
                            const FVector Start=FMath::Lerp(Lookout,Target,EntryFraction);
                            for(const auto Channel:{ECC_Visibility,ECC_GameTraceChannel1})
                            {
                                const bool Blocked=World->LineTraceSingleByChannel(Hit,Start,Target,Channel,Q);
                                const bool InBay=Blocked && FMath::Abs(Hit.ImpactPoint.X-Sample->X)<=136 &&
                                    FMath::Abs(Hit.ImpactPoint.Y-BayY)<=301;
                                const bool AtWall=FMath::Abs(Hit.ImpactPoint.X-(Sample->X-120))<=16;
                                const bool AtRoof=Hit.ImpactPoint.Z>=RoofUnderside-1 && Hit.ImpactPoint.Z<=RoofUnderside+21;
                                if(!InBay || !(AtWall || AtRoof))AddError(FString::Printf(TEXT("flank shelter seed %d level %.1f ray %s -> %s channel %d"),
                                    Seed,Level,*Lookout.ToString(),*Target.ToString(),int32(Channel)));
                            }
                        }
                    }
                    UE_LOG(LogTemp,Display,TEXT("ER_FLANK_CANOPY_PROBE seed=%d halves=2 observer_levels=2 facade_positions=3"),Seed);
                }
            }
            if(Id==TEXT("Village"))for(const auto& Site:L.CoverSites)if(Site.HalfHeight>90)
            {
                if(World->SweepSingleByChannel(Hit,Site.Entry,Site.Hide,FQuat::Identity,ECC_Pawn,Capsule,Q))AddError(FString::Printf(TEXT("Village seed%d ground shelter entry %s -> %s blocked by %s at %s"),Seed,*Site.Entry.ToString(),*Site.Hide.ToString(),*GetNameSafe(Hit.GetComponent()),*Hit.ImpactPoint.ToString()));
                for(float Height:{164.f,220.f})
                {
                    const auto Raise=FVector(0,0,Height-164);
                    TestTrue(TEXT("ground shelter stops standing sight"),World->LineTraceSingleByChannel(Hit,Site.SightFrom+Raise,Site.SightTo+Raise,ECC_GameTraceChannel1,Q));
                }
            }
            TArray<TArray<FVector>> Paths=L.CrossingRoutes;Paths.Append(L.RoomAccessRoutes);Paths.Append(L.VillagePassages);Paths.Append(L.VillageSideBypasses);Paths.Append(L.VillageWaterCrossings);
            const auto WalkPath=[&](const TArray<FVector>& Route,const TCHAR* Label)
            {
                if(Route.Num()<2)return;
                auto* Walker=World->SpawnActor<AERCharacter>(Route[0],(Route[1]-Route[0]).Rotation());
                if(!TestNotNull(TEXT("standing pawn at the start of the route"),Walker))return;
                auto* Movement=CastChecked<UERMovement>(Walker->GetCharacterMovement());
                Movement->bRunPhysicsWithNoController=true;
                Movement->SetMovementMode(MOVE_Walking);
                for(int32 Index=1;Index<Route.Num();++Index)
                {
                    const FVector Start=Walker->GetActorLocation(),Finish=Route[Index];
                    const FVector Forward=(Finish-Start).GetSafeNormal2D();
                    Movement->StopMovementImmediately();
                    Walker->SetActorRotation(Forward.Rotation());
                    const double NominalSeconds=FVector::Dist2D(Start,Finish)/FMath::Max(90.f,Movement->GetMaxSpeed());
                    const int32 Ticks=FMath::CeilToInt32((NominalSeconds*2+3.)*60);
                    for(int32 Tick=0;Tick<Ticks && FVector::DotProduct(Walker->GetActorLocation()-Finish,Forward)<0;++Tick)
                        Movement->MoveAutonomous(0,1.f/60,0,Forward*Movement->GetMaxAcceleration());
                    const FVector Actual=Walker->GetActorLocation();
                    if(!TestTrue(FString::Printf(TEXT("%s (from %s to %s, ended at %s)"),Label,
                        *Start.ToString(),*Finish.ToString(),*Actual.ToString()),FVector::Dist(Actual,Finish)<45))break;
                }
                Walker->Destroy();
            };
            if(Id==TEXT("Ruins"))
            {
                Paths.Append(L.RooftopRoutes);
                for(const auto& Deck:L.RooftopRoutes)
                    WalkPath(Deck,TEXT("walk the low timber bridge and both ramps"));
            }
            const bool Urban=IsUrbanDistrict(T->Archetype);
            TestFalse(TEXT("all breakable map panels use displaced fracture except whole panes"),
                Map->GetCellWorld().GetPanels().ContainsByPredicate([](const auto& Panel)
                {return !Panel.bIndestructible && !Panel.bPane && !Panel.bIrregularFracture;}));
            if(Urban)
            {
                TestTrue(TEXT("urban starts are screened in both channels"),
                    ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L));
                TestTrue(TEXT("furnished buildings with hatches and two base exits"),
                    L.Interiors.Num()>=4 && L.InteriorPieces>0 && L.GroundLadderStart>=2 &&
                    L.SpawnExitRoutes.Num()==4 && L.RoomAccessRoutes.Num()>=6 && !L.RooftopRoutes.IsEmpty());
                TestTrue(TEXT("recessed streets with measured net area"),L.InaccessibleGround.Num()>=4 &&
                    ERProcedural::PlayableAreaM2(L)<.94*L.ArenaSize.X*L.ArenaSize.Y/10000);
                Paths.Append(L.SpawnExitRoutes);
                if(!L.RoomAccessRoutes.IsEmpty())
                    WalkPath(L.RoomAccessRoutes[0],TEXT("walk through both doors of the first building"));
                for(const auto& Flight:L.StairRoutes)
                    if(Id==TEXT("Ramelle"))WalkPath(Flight,TEXT("leave the river and turn onto the quay"));
                    else WalkPath({Flight[0],Flight.Last()},TEXT("walk up to the landing"));
                if(Id==TEXT("Ramelle"))
                {
                    TestTrue(TEXT("two bridges and three exits per bank"),L.CrossingRoutes.Num()==2 &&
                        L.StairRoutes.Num()==6 && L.UnderpassRoute.Num()==3);
                    FVector Surface;
                    TestTrue(TEXT("one metre of water beneath two metres of exposed quay"),
                        Map->WaterDepthAt({0,0,-300})==100 && Map->WaterSurfaceAt({0,0,-300},Surface) && Surface.Z==-200);
                    for(const auto& Bridge:L.CrossingRoutes)
                    {
                        const double BX=Bridge[0].X;
                        TestTrue(TEXT("bridge deck flush with the street"),World->LineTraceSingleByChannel(
                            Hit,{BX,0,100},{BX,0,-50},ECC_Pawn,Q) && FMath::IsNearlyZero(Hit.ImpactPoint.Z,1.));
                        WalkPath(Bridge,TEXT("walk across the covered bridge at street level"));
                    }
                    WalkPath(L.UnderpassRoute,TEXT("wade beneath both covered bridges"));
                    const auto Tops=L.Ladders.FilterByPredicate([](const auto& Entry){return Entry.Frame.GetLocation().Z==960;});
                    TestEqual(TEXT("one bell chamber on each bank"),Tops.Num(),2);
                    for (const auto& Top:Tops)
                    {
                        const FVector P=Top.Frame.GetLocation();
                        const double Hand=L.FeatureNames.Contains(TEXT("SidesSwapped")) ? -1.:1.;
                        TestTrue(TEXT("belfries occupy diagonally opposite corners"),Hand*P.X*P.Y>0 && FMath::Abs(P.X)>L.ArenaSize.X*.5-500);
                        for (int32 Level=0; Level<4; ++Level)
                        {
                            const FVector Foot=Top.Frame.TransformPosition({0,Level%2==0 ? Hand*290. : 0.,(Level-3)*320.});
                            TestTrue(TEXT("each alternating hatch has a ladder"),L.Ladders.ContainsByPredicate([&](const auto& Entry)
                                {return Entry.Frame.GetLocation().Equals(Foot,.01) && Entry.DeckHeight==320;}));
                            const FVector Landing=Foot+Top.Frame.TransformVector({-100,0,420});
                            const auto* Run=L.RooftopRoutes.FindByPredicate([&](const auto& Route)
                                {return !Route.IsEmpty() && Route[0].Equals(Landing,.01);});
                            if (TestNotNull(TEXT("continuation from the ladder"),Run))
                                WalkPath(*Run,TEXT("walk the church landing to the next ladder or viewing bay"));
                        }
                    }
                }
                if(Id==TEXT("Turnpike"))
                    TestTrue(TEXT("freight steps and two fire escapes reach the viaduct"),
                        L.StairRoutes.Num()>=4 && World->LineTraceTestByChannel({0,0,180},{0,0,330},ECC_Pawn,Q));
                if(Id==TEXT("LittleTown"))
                    TestTrue(TEXT("garden and shop share the market"),
                        L.Interiors.ContainsByPredicate([](const auto& Room){return Room.Kind==EERInteriorKind::Court;}) &&
                        L.Interiors.ContainsByPredicate([](const auto& Room){return Room.Kind==EERInteriorKind::Shop;}));
                if(Id==TEXT("City"))
                    TestTrue(TEXT("side buildings flank the length of the boulevard"),
                        L.ArenaSize.Y>L.ArenaSize.X*1.25 && L.GroundLadderStart>=4);
                if(Id==TEXT("City") || Id==TEXT("LittleTown"))
                {
                    bool West=false,East=false,High=false,Cross=false;
                    for(const auto& Run:L.RooftopRoutes)
                    {
                        const FVector A=Run[0],B=Run.Last();
                        if(FMath::Abs(A.Y-B.Y)>L.ArenaSize.Y-2100)
                        {
                            West|=A.X<0;
                            East|=A.X>0;
                            High|=A.Z>=740;
                        }
                        Cross|=A.X*B.X<0;
                    }
                    TestTrue(TEXT("both banks, cross street and high roofs have continuous walks"),West && East && High && Cross);
                    if(Id==TEXT("City"))
                        TestTrue(TEXT("loading bays interrupt a straight sprint along the avenue"),
                            World->LineTraceTestByChannel({0,700-L.ArenaSize.Y*.5,100},{0,L.ArenaSize.Y*.5-700,100},ECC_Pawn,Q));
                }
                if(Id!=TEXT("Ramelle"))
                {
                    double Furthest=0;
                    for(const auto& Run:L.RooftopRoutes)
                    {
                        const double Distance=FVector::Dist2D(Run[0],Run.Last());
                        Furthest=FMath::Max(Furthest,Distance);
                        if(Distance>900)WalkPath(Run,TEXT("follow the upper route across multiple lots"));
                    }
                    TestTrue(TEXT("long continuous high route"),Furthest>L.ArenaSize.Y*(Id==TEXT("Turnpike") ? .3 : .5));
                }
            }
            if(Id==TEXT("Twbb"))
            {
                TestTrue(TEXT("Twbb's opposing starts stop visibility and projectile traces"),
                    ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L));
                TestEqual(TEXT("Twbb has eight shaped ground strips"),L.FlatGroundQuads.Num(),32);
                TestTrue(TEXT("Twbb has a neck and chamfered courts"),
                    ERProcedural::PlayableAreaM2(L)<L.ArenaSize.X*L.ArenaSize.Y*.92/10000.);
                const double SideSample=L.ArenaSize.X*.5-80;
                for(double Side:{-1.,1.})
                {
                    const FVector Outside(Side*SideSample,0,100);
                    TestFalse(TEXT("outside of the neck has no playable floor"),
                        World->LineTraceTestByChannel(Outside,Outside-FVector(0,0,135),ECC_Pawn,Q));
                }
                bool Grounded=true;
                for(const auto& Path:L.GroundRoutes)for(int32 Index=1;Index<Path.Num();++Index)
                {
                    const FVector A=Path[Index-1],B=Path[Index];
                    const int32 Steps=FMath::Max(1,FMath::CeilToInt32(FVector::Dist2D(A,B)/100.));
                    for(int32 Step=0;Step<=Steps;++Step)
                    {
                        const FVector Point=FMath::Lerp(A,B,double(Step)/Steps);
                        Grounded&=World->LineTraceTestByChannel(Point,Point-FVector(0,0,135),ECC_Pawn,Q);
                    }
                }
                TestTrue(TEXT("every ground route stays within the shaped floor"),Grounded);
                int32 Ramps=0;
                for(const auto& Path:L.RooftopRoutes)
                {
                    if(Path.Num()<2)continue;
                    if(Path[0].Z>200)
                    {
                        Paths.Add(Path);
                        continue;
                    }
                    ++Ramps;
                    WalkPath({Path[0],Path.Last()},TEXT("walking pawn reaches the raised court by ramp"));
                }
                TestEqual(TEXT("two opposed ramps reach the raised court"),Ramps,2);
                TestTrue(TEXT("both halves of the raised court have full-width decking"),
                    L.ElevatedDecks.Num()==4 && L.ElevatedDecks[0].GetSize().X>1100 &&
                    L.ElevatedDecks[1].GetSize().X>1100);
                TestEqual(TEXT("all initial starts stay in the two galleries"),L.SpawnZones.Num(),2);
                TestEqual(TEXT("the L galleries each have two exits"),L.SpawnExitRoutes.Num(),4);
                if(L.SpawnExitRoutes.Num()==4)
                {
                    const FVector ArmA=(L.SpawnExitRoutes[0][1]-L.SpawnExitRoutes[0][0]).GetSafeNormal2D();
                    const FVector ArmB=(L.SpawnExitRoutes[2][1]-L.SpawnExitRoutes[2][0]).GetSafeNormal2D();
                    TestTrue(TEXT("perpendicular spawn gallery arms at 45 degrees to the central axis"),
                        FMath::IsNearlyZero(FVector::DotProduct(ArmA,ArmB)) &&
                        FMath::IsNearlyEqual(FMath::Abs(ArmA.X),FMath::Abs(ArmA.Y)));
                    for(const auto& Path:L.SpawnExitRoutes)
                        WalkPath({Path[0],Path[1]},TEXT("a walking pawn can exit the gallery arm"));
                }
                TestEqual(TEXT("one square court in front of each gallery"),L.Plazas.Num(),2);
                for(const FBox& Court:L.Plazas)
                    TestTrue(TEXT("equal lengths of both loading court sides"),
                        FMath::IsNearlyEqual(Court.GetSize().X,Court.GetSize().Y));
                TestEqual(TEXT("two graded lanes outside the decks"),L.CrossingRoutes.Num(),2);
                if(L.CrossingRoutes.Num()==2)
                {
                    bool DividersContinuous=true;
                    for(const auto& Crossing:L.CrossingRoutes)
                    {
                        const FVector Gate=Crossing[2];
                        const double Inward=Gate.Y<0 ? 1.:-1.;
                        int32 Openings=0;
                        bool PreviousOpen=false;
                        for(double X=-L.ArenaSize.X*.5;X<=L.ArenaSize.X*.5;X+=20)
                        {
                            const FVector In(X,Gate.Y+Inward*85,100),Out(X,Gate.Y-Inward*85,100);
                            const bool Open=ERProcedural::OnFlatGround(L,FVector2D(In)) &&
                                !World->SweepTestByChannel(Out,In,FQuat::Identity,ECC_Pawn,Capsule,Q);
                            if(Open && !PreviousOpen)++Openings;
                            PreviousOpen=Open;
                        }
                        TestEqual(TEXT("only three standing passages through each gate wall"),Openings,3);

                        TestTrue(TEXT("the flank climbs above both court entrances"),
                            Crossing.Num()==10 && Crossing[4].Z>=170 && Crossing[5].Z>=170);
                        if(Crossing.Num()==10)
                            WalkPath({Crossing[2],Crossing[7]},TEXT("walking pawn traverses both flank slopes"));

                        const double Limit=FMath::Abs(Gate.Y)-85;
                        for(double Y=-Limit;Y<=Limit;Y+=80)
                            DividersContinuous&=World->LineTraceTestByChannel({Gate.X,Y,500},{0,Y,500},ECC_Pawn,Q);
                    }
                    TestTrue(TEXT("upper dividers keep the roof away from the flanks"),DividersContinuous);
                }
                if(TestTrue(TEXT("there is a staggered passage below both decks"),L.UnderpassRoute.Num()==9))
                {
                    const double TurnX=FMath::Abs(L.UnderpassRoute[2].X);
                    int32 Descents=0;
                    for(const auto& Path:L.RoomAccessRoutes)
                    {
                        if(Path.Num()!=4 || !FMath::IsNearlyEqual(FMath::Abs(Path.Last().X),TurnX) ||
                           !FMath::IsNearlyEqual(Path[0].Y,Path.Last().Y) || Path[0].Z-Path.Last().Z<70)continue;
                        ++Descents;
                        WalkPath({Path[0],Path.Last()},TEXT("walking pawn descends from the flank into the undercroft"));
                    }
                    TestEqual(TEXT("one descent to the undercroft from each raised flank"),Descents,2);
                    for(int32 Index:{2,6})
                    {
                        const FVector Point=L.UnderpassRoute[Index];
                        TestTrue(TEXT("an underpass has a solid ceiling"),World->LineTraceTestByChannel(
                            Point,Point+FVector(0,0,350),ECC_Visibility,Q));
                    }
                    const FVector LightWell=L.UnderpassRoute[4];
                    TestFalse(TEXT("the light well is open to the sky"),World->LineTraceTestByChannel(
                        LightWell,LightWell+FVector(0,0,420),ECC_Visibility,Q));
                    const double EndY=L.UnderpassRoute.Last().Y;
                    bool Occluded=true;
                    for(double SouthX:{-160.,-80.,0.,80.,160.})for(double NorthX:{-160.,-80.,0.,80.,160.})
                        Occluded&=World->LineTraceTestByChannel({SouthX,-EndY,160},{NorthX,EndY,160},ECC_Visibility,Q) &&
                            World->LineTraceTestByChannel({SouthX,-EndY,160},{NorthX,EndY,160},ECC_GameTraceChannel1,Q);
                    TestTrue(TEXT("staggered partitions block straight shots between the middle entrances"),Occluded);
                    WalkPath(L.UnderpassRoute,TEXT("walking pawn rounds both partitions below the decks"));
                }
                Paths.Append(L.SpawnExitRoutes);
                Paths.Append(L.GroundRoutes);

                const auto& Cells=Map->GetCellWorld();
                TestEqual(TEXT("a regenerated yard starts intact"),Cells.GetRemovedCount(),int64(0));
                if(TestTrue(TEXT("a timber stack has damage cells"),!Cells.GetPanels().IsEmpty()))
                {
                    const FERCellId Cell{0,0,0,0};
                    TestTrue(TEXT("the first stack is timber"),Cells.GetPanels()[0].Material==EERBlockMaterial::Wood);
                    TMap<FERCellId,float> Damage;
                    Damage.Add(Cell,Cells.GetHealth(Cell)+1);
                    Map->ApplyCellBatch(Damage);
                    TestTrue(TEXT("the hit removes a cell from the stack"),!Cells.IsAlive(Cell));
                }
            }
            if(Id==TEXT("Wall"))
            {
                TestTrue(TEXT("the court is wider than it is long"), L.ArenaSize.X>L.ArenaSize.Y);
                TestTrue(TEXT("paired courts use a half-turn"), L.LayoutSymmetry==EERTemplateSymmetry::HalfTurn);
                TestEqual(TEXT("two independent elevated flank routes"), L.CrossingRoutes.Num(), 2);
                TestEqual(TEXT("clean forecourts need no generated cover"), L.GroundFeatures, 0);
                TestTrue(TEXT("both covered wings contain pairs of furnished rooms"),
                    L.Interiors.Num()>=6 && L.Interiors.Num()%2==0 && L.InteriorPieces>0);
                for(const auto& Room:L.Interiors)
                {
                    if(!TestEqual(TEXT("wing room has an aisle door and a court opening"),Room.Doors.Num(),2))continue;
                    const FVector Sight(0,55,0);
                    const FVector Opening=Room.Doors[1]+FVector(0,0,165);
                    TestFalse(TEXT("each wing room has an open line onto the court"),
                        World->LineTraceTestByChannel(Opening-Sight,Opening+Sight,ECC_Visibility,Q));
                }
                TestTrue(TEXT("opposing Wall spawns block sight and shots"),
                    ERPlayability::InitialSpawnsOccludedInWorld(World,Map->GetActorTransform(),L));
                for(const auto& Path:L.CrossingRoutes)
                    for(int32 I=1;I<Path.Num();++I)
                    {
                        const int32 Samples=FMath::Max(1,FMath::CeilToInt32(FVector::Dist2D(Path[I-1],Path[I])/175.));
                        for(int32 J=0;J<=Samples;++J)
                        {
                            const FVector Point=FMath::Lerp(Path[I-1],Path[I],double(J)/Samples);
                            TestTrue(TEXT("each part of the corridor has a physical floor"),
                                World->LineTraceSingleByChannel(Hit,Point,Point-FVector(0,0,120),ECC_Pawn,Q) &&
                                FMath::IsNearlyEqual(Hit.ImpactPoint.Z,420.,1.));
                        }
                    }
                TestTrue(TEXT("the divider is solid above the slits"),
                    World->LineTraceTestByChannel({0,-190,400},{0,190,400},ECC_Pawn,Q));
                const double Outer=L.ArenaSize.X*.5;
                const double HalfLength=L.ArenaSize.Y*.5;
                // The base stands on its starts, and the crest route follows the divider.
                const double Hand=L.FeatureNames.Contains(TEXT("SidesSwapped")) ? -1.:1.;
                double BaseX=0;
                for(const auto& Start:L.AlphaSpawns)BaseX+=Start.GetLocation().X/L.AlphaSpawns.Num();
                const auto* Crest=L.RooftopRoutes.FindByPredicate([](const auto& Path){return Path[0].Z>800;});
                if(!TestNotNull(TEXT("the divider has a crest route"),Crest))return false;
                const auto DividerY=[&](double X){return X*(*Crest)[0].X>0 ? (*Crest)[0].Y:Crest->Last().Y;};
                const double Step=FMath::Abs((*Crest)[0].Y);
                for(double Side:{-1.,1.})
                {
                    const double Connector=Side*(Hand*700-BaseX);
                    const double Rear=Side*(HalfLength-5);
                    const double Court=Side*600;
                    const double WingX=-Hand*Side*(Outer-170);
                    for(double XSide:{-1.,1.})
                        TestTrue(TEXT("both flank corridors have a solid footing in this court"),
                            World->LineTraceTestByChannel({XSide*(Outer-500),Court,110},
                                {XSide*(Outer-100),Court,110},ECC_Pawn,Q));
                    TestTrue(TEXT("tower connector meets the raised flank at the rear perimeter"),
                        World->LineTraceSingleByChannel(Hit,{Connector,Rear,515},{Connector,Rear,400},ECC_Pawn,Q) &&
                        FMath::IsNearlyEqual(Hit.ImpactPoint.Z,420.,1.));
                    TestFalse(TEXT("tower connector has an open edge facing the court"),
                        World->LineTraceTestByChannel({Connector,Rear-Side*100,480},
                            {Connector,Rear-Side*360,480},ECC_Pawn,Q));
                    TestTrue(TEXT("covered wing reaches nearly to the opposite wall"),
                        World->LineTraceSingleByChannel(Hit,{WingX,Rear,395},{WingX,Rear,280},ECC_Pawn,Q) &&
                        FMath::IsNearlyEqual(Hit.ImpactPoint.Z,300.,1.));
                    const double Gap=Side*(HalfLength-715);
                    TestTrue(TEXT("the short corridor spans the gap to the roof steps"),
                        World->LineTraceSingleByChannel(Hit,{WingX,Gap,515},{WingX,Gap,400},ECC_Pawn,Q) &&
                        FMath::IsNearlyEqual(Hit.ImpactPoint.Z,420.,1.));
                }
                TestTrue(TEXT("the central crest is 7.2 metres high"),
                    World->LineTraceSingleByChannel(Hit,{0,0,870},{0,0,620},ECC_Pawn,Q) &&
                    FMath::IsNearlyEqual(Hit.ImpactPoint.Z,720.,1.));
                for(double X:{-.55*(L.ArenaSize.X*.5-340),.55*(L.ArenaSize.X*.5-340)})
                {
                    for(ECollisionChannel Channel:{ECC_Visibility,ECC_GameTraceChannel1})
                    {
                        TestFalse(TEXT("slit passes sight and projectiles at ground eye height"), World->LineTraceTestByChannel(
                            {X,DividerY(X)-200,172},{X,DividerY(X)+200,172},Channel,Q));
                        TestTrue(TEXT("the stone below the slit stays closed"), World->LineTraceTestByChannel(
                            {X,DividerY(X)-200,100},{X,DividerY(X)+200,100},Channel,Q));
                    }
                }
                for(double Side:{-1.,1.})
                {
                    const double Front=Side*(HalfLength-400);
                    const FVector Eye(-Side*BaseX,Front+Side*65,932);
                    const FVector Stance(Eye.X,Eye.Y,855);
                    TestFalse(TEXT("the tower viewpoint fits a standing player"),
                        World->OverlapBlockingTestByChannel(Stance,FQuat::Identity,ECC_Pawn,Capsule,Q));
                    TestTrue(TEXT("the tower platform supports the viewpoint"),
                        World->LineTraceSingleByChannel(Hit,Stance,Stance-FVector(0,0,110),ECC_Pawn,Q) &&
                        FMath::IsNearlyEqual(Hit.ImpactPoint.Z,760.,1.));
                    for(ECollisionChannel Channel:{ECC_Visibility,ECC_GameTraceChannel1})
                    {
                        TestTrue(TEXT("low parapet still provides cover at floor level"),
                            World->LineTraceTestByChannel({Eye.X,Front+Side*75,810},{Eye.X,Front-Side*75,810},Channel,Q));
                        for(double Depth:{HalfLength-1080,Step+280.})
                            for(double Across:{-.28,0.,.28})
                            {
                                const FVector Target(Across*Outer,Side*Depth,165);
                                TestFalse(TEXT("a standing player on the tower has a clear line into their own court"),
                                    World->LineTraceTestByChannel(Eye,Target,Channel,Q));
                            }
                    }
                }
            }
            if(Id==TEXT("Wall") || Urban)
            {
                int32 Ladders=0;
                for(TActorIterator<AERLadder> It(World);It;++It)
                {
                    AERLadder& Ladder=**It;
                    if(Ladder.IsActorBeingDestroyed())continue;
                    ++Ladders;
                    const FTransform Frame=Ladder.GetActorTransform();
                    const FVector Inward=-Frame.GetRotation().GetForwardVector();
                    const FVector Foot=Frame.TransformPosition({85,0,100});
                    const FVector Landing=Ladder.Landing(92.5f);
                    if(FMath::IsNearlyEqual(Ladder.DeckHeight+float(Frame.GetLocation().Z),760.f))
                    {
                        TestFalse(TEXT("tower platform is open to the sky"),
                            World->LineTraceTestByChannel(Landing,Landing+FVector(0,0,360),ECC_Visibility,Q));
                    }
                    TestTrue(TEXT("physical rungs at the foot and top"),Ladder.HasRung(0) && Ladder.HasRung(Ladder.DeckHeight-20));
                    TestTrue(TEXT("ladder landing has a floor"),World->LineTraceTestByChannel(
                        Landing,Landing-FVector(0,0,115),ECC_Pawn,Q));
                    TestFalse(TEXT("ladder landing has standing clearance"),World->OverlapBlockingTestByChannel(
                        Landing,FQuat::Identity,ECC_Pawn,Capsule,Q));
                    auto* Walker=World->SpawnActor<AERCharacter>(Foot,Inward.Rotation());
                    if(!TestNotNull(TEXT("standing pawn at ladder"),Walker))continue;
                    auto* Movement=CastChecked<UERMovement>(Walker->GetCharacterMovement());
                    Movement->bRunPhysicsWithNoController=true;
                    Movement->SetMovementMode(MOVE_Walking);
                    bool Climbed=false;
                    for(int32 Tick=0;Tick<600;++Tick)
                    {
                        Movement->MoveAutonomous(0,1.f/60,0,Inward*Movement->GetMaxAcceleration());
                        Climbed|=Movement->IsOnLadder();
                        if(Climbed && !Movement->IsTraversing() && FVector::Dist(Walker->GetActorLocation(),Landing)<35)break;
                    }
                    if(!Climbed || FVector::Dist(Walker->GetActorLocation(),Landing)>=35)AddError(FString::Printf(
                        TEXT("%s seed=%d ladder foot %s stops at %s before landing %s"),*Id,Seed,
                        *Foot.ToString(),*Walker->GetActorLocation().ToString(),*Landing.ToString()));
                    Walker->Destroy();
                }
                if(Urban)TestEqual(TEXT("all built ladders instantiated"),Ladders,L.Ladders.Num());
                else TestEqual(TEXT("crest ladders, four flank ladders and two climbs per tower"),Ladders,12);
                Paths.Append(L.GroundRoutes);
                Paths.Append(L.RooftopRoutes);
                Paths.Append(L.StairRoutes);
            }
            if(!L.VillageFord.IsEmpty())Paths.Add(L.VillageFord);
            if(L.FeatureNames.Contains(TEXT("Alleys.DistrictGraph")) && L.Routes.IsValidIndex(1))
            {
                Paths.Add(L.Routes[1]);
                Paths.Append(L.DistrictRoutes);
                Paths.Append(L.GroundRoutes);
            }
            // A straight capsule sweep cuts through the next riser. On authored
            // district stair paths check support and a bounded walking step at
            // short intervals, including the turn and both thresholds.
            const auto CanStep=[&](const FVector& A,const FVector& B)
            {
                constexpr double MaxRise=30.;
                FVector Previous=FVector::ZeroVector;
                const int32 Count=FMath::Max(1,FMath::CeilToInt32(FVector::Dist2D(A,B)/10.));
                for(int32 J=0;J<=Count;++J)
                {
                    const FVector P=FMath::Lerp(A,B,double(J)/Count);
                    FHitResult Floor;
                    // Measure the tread under the feet. The capsule touches a
                    // riser edge before its centre reaches the next tread.
                    if(!World->LineTraceSingleByChannel(Floor,P,P-FVector(0,0,140),ECC_Pawn,Q)
                        || Floor.ImpactNormal.Z<.7)return false;
                    const double TreadZ=Floor.ImpactPoint.Z;
                    if(FMath::Abs(TreadZ+100.-P.Z)>MaxRise)return false;
                    FHitResult Contact;
                    if(!World->SweepSingleByChannel(Contact,P+FVector(0,0,45),P-FVector(0,0,45),
                        FQuat::Identity,ECC_Pawn,Capsule,Q) || Contact.bStartPenetrating)return false;
                    const FVector Here=Contact.Location+FVector(0,0,2);
                    if(Here.Z-Capsule.GetCapsuleHalfHeight()-TreadZ>MaxRise)return false;
                    if(J)
                    {
                        if(FMath::Abs(Here.Z-Previous.Z)>MaxRise)return false;
                        const double Top=FMath::Min(Previous.Z,Here.Z)+MaxRise;
                        const FVector U(Previous.X,Previous.Y,Top),V(Here.X,Here.Y,Top);
                        for(const auto& Segment:{TPair<FVector,FVector>(Previous,U),TPair<FVector,FVector>(U,V),TPair<FVector,FVector>(V,Here)})
                            if(World->SweepTestByChannel(Segment.Key,Segment.Value,FQuat::Identity,ECC_Pawn,Capsule,Q))return false;
                    }
                    Previous=Here;
                }
                return true;
            };
            for(const auto& Path:Paths)for(int32 I=1;I<Path.Num();++I)
            {
                const FVector A=Path[I-1],B=Path[I];
                if(Id==TEXT("Ruins"))
                {
                    const int32 Samples=FMath::Max(1,FMath::CeilToInt32(FVector::Dist2D(A,B)/100.));
                    for(int32 J=0;J<=Samples;++J)
                    {
                        const FVector P=FMath::Lerp(A,B,double(J)/Samples);
                        if(!World->LineTraceTestByChannel(P-FVector(0,0,80),P-FVector(0,0,112),ECC_WorldStatic,Q))
                        {
                            AddError(FString::Printf(TEXT("Ruins seed%d missing floor along route at %s"),Seed,*P.ToString()));
                            break;
                        }
                    }
                }
                const bool Blocked=World->SweepSingleByChannel(Hit,A,B,FQuat::Identity,ECC_Pawn,Capsule,Q);
                // Walking is allowed to contact a walkable terrain slope. A
                // vertical wall, ceiling or steep face must still fail.
                const bool TwbbSlope=Id==TEXT("Twbb") && FMath::Abs(A.Z-B.Z)>1;
                const bool WalkableFloor=Blocked && Hit.GetComponent() && (TwbbSlope ||
                    Hit.GetComponent()->GetFName()==TEXT("AlleyTerrain") || Hit.GetComponent()->GetFName()==TEXT("RidgeBedrock")) && Hit.ImpactNormal.Z>=.72;
                if(((Id==TEXT("Wall") || Urban) && L.StairRoutes.Contains(Path)) ||
                    (L.FeatureNames.Contains(TEXT("Alleys.DistrictGraph")) && L.StairRoutes.Contains(Path)))
                {
                    TestTrue(FString::Printf(TEXT("Supported stair traversal %s to %s"),*A.ToString(),*B.ToString()),CanStep(A,B));
                    continue;
                }
                if(Blocked && !WalkableFloor)AddError(FString::Printf(TEXT("%s seed%d standing route %s -> %s component=%s normal=%s point=%s"),*Id,Seed,*A.ToString(),*B.ToString(),*GetNameSafe(Hit.GetComponent()),*Hit.ImpactNormal.ToString(),*Hit.ImpactPoint.ToString()));
            }
            if(Urban)
            {
                const auto& Cells=Map->GetCellWorld();
                TestEqual(TEXT("regeneration restores intact urban cells"),Cells.GetRemovedCount(),int64(0));
                const int32 Pane=Cells.GetPanels().IndexOfByPredicate([](const auto& Panel){return Panel.Material==EERBlockMaterial::Glass;});
                if(TestTrue(TEXT("breakable upper window"),Pane!=INDEX_NONE))
                {
                    const FERCellId Cell{Pane,0,0,0};
                    TMap<FERCellId,float> Damage;
                    Damage.Add(Cell,Cells.GetHealth(Cell)+1);
                    Map->ApplyCellBatch(Damage);
                    TestFalse(TEXT("window cell removed"),Cells.IsAlive(Cell));
                }
            }
            if(Id==TEXT("Wall"))
            {
                const auto& Cells=Map->GetCellWorld();
                TestEqual(TEXT("generation starts with intact masonry"),Cells.GetRemovedCount(),int64(0));
                TMap<FERCellId,float> Damage;
                TArray<FERCellId> Parapets;
                for(int32 Index=0;Index<Cells.GetPanels().Num();++Index)
                {
                    const auto& Panel=Cells.GetPanels()[Index];
                    if(Panel.Material!=EERBlockMaterial::Brick)continue;
                    const FVector Position=Panel.Transform.GetLocation();
                    if(FMath::IsNearlyEqual(Position.Z,760.,.1))
                        Parapets.Add({Index,Panel.Dims.X/2,Panel.Dims.Y/2,Panel.Dims.Z/2});
                    if(!Panel.bAnchorBottom || Position.Y>0 || !FMath::IsNearlyEqual(Position.Z,300.,.1))continue;
                    for(int32 X=0;X<Panel.Dims.X;++X)for(int32 Y=0;Y<Panel.Dims.Y;++Y)
                    {
                        const FERCellId Cell{Index,X,Y,0};
                        if(Cells.IsAlive(Cell))Damage.Add(Cell,Cells.GetHealth(Cell)+1);
                    }
                }
                Map->ApplyCellBatch(Damage);
                for(int32 Step=0;Step<1000 && Map->IsSupportPending();++Step)Map->StepSupport();
                TestFalse(TEXT("tower support evaluation finishes"),Map->IsSupportPending());
                TestTrue(TEXT("severing the brick footings collapses the attached masonry"),
                    !Damage.IsEmpty() && Cells.GetRemovedCount()>Damage.Num() && Map->ValidateCells());
                int32 Collapsed=0, Intact=0;
                for(const FERCellId& Cell:Parapets)
                {
                    if(Cells.IsAlive(Cell))++Intact;
                    else ++Collapsed;
                }
                TestTrue(TEXT("only the unsupported tower loses its parapet"),Collapsed>0 && Intact>0);
            }
            UE_LOG(LogTemp,Display,TEXT("ER_MAP_SIZING_PHYSICS template=%s team=%d seed=%d routes=%d"),*Id,TeamSize,Seed,Paths.Num());
        }
        }
        World->DestroyWorld(false);GEngine->DestroyWorldContext(World);
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERMapDensityBudgetTest,"EclipseRecoil.Maps.DensityBudgets",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERMapDensityBudgetTest::RunTest(const FString&)
{
    const auto Ids=ERMapTestTemplates();
    for(const auto& Id:Ids)
    {
        auto* T=LoadObject<UERMapTemplate>(nullptr,*(TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_")+Id));if(!TestNotNull(*Id,T))return false;
        for(int32 N=1;N<=16;++N)for(int32 Seed:{0,1,2,3,7,42,73,7919,-17,INT32_MIN,INT32_MAX})
        {
            FERProceduralConfig C;C.TemplateAsset=T;C.ExpectedTeamSize=N;C.Seed=Seed;FERBlockRoomConfig B;FERProceduralLayout L;
            if(!TestTrue(*FString::Printf(TEXT("%s %dv%d seed%d builds inside density budget"),*Id,N,N,Seed),ERProcedural::Build(C,B,L)))return false;
            TestTrue(TEXT("actual area within ten percent of the template budget"),FMath::Abs(ERProcedural::PlayableAreaM2(L)-ERProcedural::TargetAreaM2(N,*T,Seed,C.CrossingOverride))<=ERProcedural::TargetAreaM2(N,*T,Seed,C.CrossingOverride)*.1+.01);
            if(Id==TEXT("FireTraining"))TestTrue(TEXT("every training-hall size stays compact"),FMath::Max(L.ArenaSize.X,L.ArenaSize.Y)<=FMath::Min(L.ArenaSize.X,L.ArenaSize.Y)*1.5f);
            if(N>1)for(const auto& Hole:L.UnderpassBreaches)
            {
                const FVector2D Gap=(FVector2D(Hole.GetCenter())-FVector2D(L.TownCrossing)).GetAbs(),Extent=FVector2D(Hole.GetExtent())+FVector2D(1300,200);
                TestFalse(TEXT("breachable road stays clear of the bridge"),Gap.X<Extent.X && Gap.Y<Extent.Y);
            }
        }
        UE_LOG(LogTemp,Display,TEXT("ER_MAP_DENSITY_VERIFIED template=%s sizes=1..16 seeds=11"),*Id);
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERRoomsFloorBudgetTest,"EclipseRecoil.Maps.RoomsFloorBudget",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERRoomsFloorBudgetTest::RunTest(const FString&)
{
    FERProceduralLayout L;L.ArenaSize={10000,10000,1700};
    for(int32 I=0;I<2;++I)
    {
        auto& V=L.RoomNodes.AddDefaulted_GetRef();V.Center={I*2000.,0,0};
        V.Polygon={{-500,-500},{500,-500},{500,500},{-500,500}};
    }
    L.RoomLinks.Add({0,1,{500,0,0},{1500,0,0},360,560,40});
    TestEqual(TEXT("room polygons plus narrow corridor floor, excluding empty perimeter"),ERProcedural::PlayableAreaM2(L),228.);
    L.RoomLinks.Add({0,1,{500,0,620},{1500,0,620},360,560,40});
    L.ElevatedDecks.Add(FBox(FVector(-500,-500,600),FVector(500,500,620)));
    TestEqual(TEXT("upper crossing and decks add no primary floor"),ERProcedural::PlayableAreaM2(L),228.);
    TestEqual(TEXT("1000 square metres for each player on open ground"),ERProcedural::TargetAreaM2(2,EERMapArchetype::CentralBuilding),4000.f);
    TestEqual(TEXT("no template shrinks below the 1v1 budget"),ERProcedural::TargetAreaM2(1,EERMapArchetype::UrbanTown),2000.f);
    return true;
}
#endif
