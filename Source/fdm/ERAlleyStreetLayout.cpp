#include "ERAlleyStreetLayout.h"
#include "ERLayoutSolids.h"
#include "ERMapPlayability.h"

namespace
{
constexpr double HalfWidth = 5050;
constexpr double HalfLength = 5830;
constexpr double BridgeHeight = 320;
constexpr double WestLanding = -350;
constexpr double EastLanding = 2250;
constexpr int32 StepCount = 16;
constexpr double StreetStairTread = 36;
constexpr double StairWidth = 310;

struct FStreet
{
    TArray<FVector> Line;
    double Width;
};

FStreet Street(TArray<FVector2D> Corners, double Width)
{
    FStreet Result{{FVector(Corners[0],100)},Width};
    for (int32 I=1; I<Corners.Num(); ++I)
    {
        const FVector2D A=Corners[I-1], B=Corners[I];
        const FVector2D Before=Corners[FMath::Max(0,I-2)], After=Corners[FMath::Min(Corners.Num()-1,I+1)];
        const double Length=FVector2D::Distance(A,B);
        const FVector2D From=(B-Before).GetSafeNormal()*Length*.8;
        const FVector2D To=(After-A).GetSafeNormal()*Length*.8;
        const int32 Count=FMath::CeilToInt32(Length/260.);
        for (int32 J=1; J<=Count; ++J)
            Result.Line.Emplace(FMath::CubicInterp(A,From,B,To,double(J)/Count),100);
    }
    return Result;
}

void Box(FERProceduralLayout& L, FVector Center, FVector Size, EERBlockMaterial Material, double Yaw=0)
{
    FERLayoutFixedPiece Piece;
    Piece.Transform=FTransform(FRotator(0,Yaw,0),Center,Size/100.);
    Piece.Material=Material;
    L.FixedPieces.Add(Piece);
}

void SetTerrain(FERProceduralLayout& L)
{
    // Raised western street and a recessed eastern bend. The valley beneath
    // the bridge and both stair approaches sit at grade.
    L.GradedTerrain=true;
    L.TerrainCell=100;
    const int32 Columns=FMath::CeilToInt32((HalfWidth+30)/L.TerrainCell);
    const int32 Rows=FMath::CeilToInt32((HalfLength+30)/L.TerrainCell);
    L.TerrainColumns=Columns*2+1;
    L.TerrainOrigin=-FVector2D(Columns,Rows)*L.TerrainCell;
    L.TerrainHeights.SetNumUninitialized(L.TerrainColumns*(Rows*2+1));
    for (int32 I=0; I<L.TerrainHeights.Num(); ++I)
    {
        const FVector2D P=L.TerrainOrigin+FVector2D(I%L.TerrainColumns,I/L.TerrainColumns)*L.TerrainCell;
        const auto Shelf=[&](FVector2D Center, double Run, double Width)
        {
            return FMath::Clamp(FMath::Min((Run-FMath::Abs(P.Y-Center.Y))*.25,
                (Width-FMath::Abs(P.X-Center.X))*.33),0.,180.);
        };
        L.TerrainHeights[I]=int16(FMath::RoundToInt32(Shelf({-3900,1000},1550,1050)-
            FMath::Min(110.,Shelf({3800,-1900},1360,1120))));
    }
}

void Bridge(FERProceduralLayout& L)
{
    const double Center=(WestLanding+EastLanding)*.5;
    const double Span=EastLanding-WestLanding;
    Box(L,{Center,0,BridgeHeight-17},{Span,StairWidth,34},EERBlockMaterial::Concrete);
    for(const double Side : {-1.,1.})
        Box(L,{Center,Side*(StairWidth*.5-10),BridgeHeight+42},{Span,20,84},EERBlockMaterial::Brick);

    for(const bool West : {true,false})
    {
        const double Landing=West ? WestLanding:EastLanding;
        const double Inward=West ? 1.:-1.;
        const double Foot=Landing-Inward*StepCount*StreetStairTread;
        const double Rise=BridgeHeight/StepCount;
        TArray<FVector>& Flight=L.StairRoutes.AddDefaulted_GetRef();
        Flight.Emplace(Foot-Inward*120,0,100);
        for(int32 N=0;N<StepCount;++N)
        {
            const double Height=(N+1)*Rise;
            const double X=Foot+Inward*(N+.5)*StreetStairTread;
            Box(L,{X,0,Height*.5},{StreetStairTread,StairWidth,Height},EERBlockMaterial::Concrete);
            Flight.Emplace(X,0,Height+100);
        }
        Flight.Emplace(Landing+Inward*100,0,BridgeHeight+100);
    }
    L.UpperRoute={L.StairRoutes[0].Last(),L.StairRoutes[1].Last()};
    L.FeatureNames.Add(TEXT("Alleys.StreetBridge"));
}

void Lots(FERProceduralLayout& L, const TArray<FStreet>& Streets, const TArray<FBox2D>& Reserved, int32 Seed)
{
    FRandomStream Random(Seed);
    constexpr double AirGap=50;
    struct FParcel { FVector2D Center, HalfSize, Along, Across; };
    TArray<FParcel> Parcels;
    auto Lot=[&](FVector2D Center, FVector2D Extent, const FVector2D& Along, bool Separate=false)
    {
        const FVector2D Across(-Along.Y,Along.X);
        const FVector2D U=Along*Extent.X, V=Across*Extent.Y;
        const TArray<FVector2D> Corners{Center-U-V,Center+U-V,Center+U+V,Center-U+V};
        FBox2D Bounds(ForceInit);
        for(const auto& P : Corners)
        {
            if(FMath::Abs(P.X)>HalfWidth-15 || FMath::Abs(P.Y)>HalfLength-15)return false;
            Bounds+=P;
        }
        if(Reserved.ContainsByPredicate([&](const FBox2D& B){return Bounds.Intersect(B);}))return false;

        const FBox Local(FVector(-Extent,0)-FVector(0,0,1), FVector(Extent,1));
        auto LocalPoint=[&](const FVector& Point)
        {
            const FVector2D Offset=FVector2D(Point)-Center;
            return FVector(Offset|Along,Offset|Across,0);
        };
        for(const auto& Road : Streets)
        {
            const FBox Clear=Local.ExpandBy(Road.Width*.5+AirGap);
            for(int32 I=1;I<Road.Line.Num();++I)
            {
                const FVector A=LocalPoint(Road.Line[I-1]), B=LocalPoint(Road.Line[I]);
                if(!FMath::LineBoxIntersection(Clear,A,B,B-A))continue;
                // The broad phase uses a square margin. The street itself has a
                // rounded cross-section, so parcels may fit next to its corners.
                if(FMath::LineBoxIntersection(Local,A,B,B-A))return false;
                const double RadiusSq=FMath::Square(Road.Width*.5+AirGap);
                if(Local.ComputeSquaredDistanceToPoint(A)<RadiusSq || Local.ComputeSquaredDistanceToPoint(B)<RadiusSq)
                    return false;
                for(const double X : {-Extent.X,Extent.X})
                    for(const double Y : {-Extent.Y,Extent.Y})
                        if(FMath::PointDistToSegmentSquared(FVector(X,Y,0),A,B)<RadiusSq)return false;
            }
        }
        if(Separate)
        {
            for(const auto& Existing : Parcels)
            {
                const FVector2D Delta=Existing.Center-Center;
                const auto Radius=[](const FParcel& Parcel, const FVector2D& Axis)
                {
                    return FMath::Abs(Parcel.Along|Axis)*Parcel.HalfSize.X+
                        FMath::Abs(Parcel.Across|Axis)*Parcel.HalfSize.Y;
                };
                const FParcel Candidate{Center,Extent,Along,Across};
                bool Apart=false;
                for(const auto& Axis : {Along,Across,Existing.Along,Existing.Across})
                    Apart |= FMath::Abs(Delta|Axis)>=Radius(Existing,Axis)+Radius(Candidate,Axis);
                if(!Apart)return false;
            }
        }
        Parcels.Add({Center,Extent,Along,Across});
        const double Height=Random.RandRange(5,9)*100;
        // Continue the block down past the lowest terrain to keep its facade sealed.
        constexpr double Bottom=-135;
        Box(L,FVector(Center,(Bottom+Height)*.5),FVector(Extent*2,Height-Bottom),EERBlockMaterial::Brick,
            FMath::RadiansToDegrees(FMath::Atan2(Along.Y,Along.X)));
        auto& Footprint=L.InaccessibleGroundPolygons.AddDefaulted_GetRef();
        for(const auto& P : Corners)Footprint.Emplace(P,0);
        return true;
    };

    // Place oriented lots along the curve with additional depth behind the frontage.
    for(const auto& Road : Streets)
    {
        double Advance=0;
        for(int32 I=1;I<Road.Line.Num();++I)
        {
            const FVector2D A(Road.Line[I-1]), B(Road.Line[I]);
            Advance+=FVector2D::Distance(A,B);
            if(Advance<580)continue;
            Advance=0;
            const FVector2D Along=(B-A).GetSafeNormal(), Across(-Along.Y,Along.X);
            for(const double Side : {-1.,1.})
            {
                const double Depth=Random.FRandRange(500,850);
                const double Width=Random.FRandRange(350,550);
                const FVector2D Front=(A+B)*.5+Across*(Side*(Road.Width*.5+Depth+185));
                Lot(Front,{Width,Depth},Along);
            }
        }
    }

    // Deep buildings close the spaces between the streets and frame the open courtyards.
    const FVector2D Blocks[]={{-2940,-2260},{-2470,-660},{-2570,1830},{-2100,3020},
        {2210,-2420},{2320,-1310},{2330,1250},{2120,2475},{280,-3560},{-800,3300}};
    for(const FVector2D& Center : Blocks)
    {
        const double Yaw=FMath::DegreesToRadians(Random.FRandRange(-24,24));
        Lot(Center,{740,910},{FMath::Cos(Yaw),FMath::Sin(Yaw)});
    }

    // Back lots fill leftover land without setting street directions or touching the
    // reserved envelopes. Their footprints are disjoint, so each debit is exact.
    double RemainingArea=ERProcedural::PlayableAreaM2(L);
    for(int32 I=0;I<3500 && RemainingArea>8150;++I)
    {
        const FVector2D Center(Random.FRandRange(-HalfWidth,HalfWidth),Random.FRandRange(-HalfLength,HalfLength));
        const double Size=I<500 ? 1.:I<1400 ? .7:.48;
        const FVector2D Extent(Random.FRandRange(450,950)*Size,Random.FRandRange(430,1000)*Size);
        const double Yaw=FMath::DegreesToRadians(Random.FRandRange(-80,80));
        if(Lot(Center,Extent,{FMath::Cos(Yaw),FMath::Sin(Yaw)},true))
            RemainingArea-=Extent.X*Extent.Y/2500.;
    }
}
}

bool ERAlleyStreetLayout::Build(const FERProceduralConfig& Config, FERProceduralLayout& Out, const FERCellSettings& Cells)
{
    if(!Config.TemplateAsset || Config.TemplateAsset->Archetype!=EERMapArchetype::MiddleEasternAlleys ||
        Config.ExpectedTeamSize!=4)return false;

    const FVector2D South(-950,-3990), North(1150,4050);
    const FVector2D WestBottom(WestLanding-StepCount*StreetStairTread-120,0), EastBottom(EastLanding+StepCount*StreetStairTread+120,0);
    const FVector2D WestJunction(-4090,-350), EastJunction(4140,720);
    const FVector2D SouthJunction(-430,-1950), NorthJunction(920,2300);
    TArray<FStreet> Streets{
        Street({South,{-840,-2930},SouthJunction,{720,-850},{1110,0},{800,1230},NorthJunction,North},920),
        Street({South,{-2560,-4180},{-3790,-3240},{-4290,-1780},WestJunction,{-3680,1440},{-4090,2460},{-3020,3680},{-1360,4260},North},810),
        Street({South,{700,-4510},{2220,-4160},{3560,-3340},{4260,-2220},{4420,-830},EastJunction,{3620,2050},{2890,3360},North},740),
        Street({WestJunction,{-3010,-420},{-2160,140},WestBottom},590),
        Street({EastBottom,{3410,260},EastJunction},560),
        Street({SouthJunction,{-1570,-1530},{-2500,-1950},{-3360,-1620},{-4290,-1780}},550),
        Street({NorthJunction,{1850,1900},{2780,1730},{3620,2050}},620)
    };

    FERProceduralLayout L;
    L.ArenaSize={HalfWidth*2,HalfLength*2,1400};
    L.Corridors.Add({{-HalfWidth,-HalfLength},{HalfWidth,HalfLength}});
    L.FeatureNames.Add(TEXT("Alleys.StreetLayout"));
    SetTerrain(L);
    Bridge(L);
    const FBox2D SouthCourt(South+FVector2D(-1250,-1660),South+FVector2D(1250,580));
    const FBox2D NorthCourt(North+FVector2D(-1250,-580),North+FVector2D(1250,1660));
    const TArray<FBox2D> Reserved{SouthCourt,NorthCourt,FBox2D({WestBottom.X-90,-270},{EastBottom.X+90,270})};
    Lots(L,Streets,Reserved,Config.Seed);
    for(const double Side : {-1.,1.})
    {
        Box(L,{Side*(HalfWidth+20),0,470},{40,HalfLength*2+80,1140},EERBlockMaterial::Brick);
        Box(L,{0,Side*(HalfLength+20),470},{HalfWidth*2,40,1140},EERBlockMaterial::Brick);
    }

    // Protected spawn courts with a dogleg around the detached masonry screen.
    for(int32 Team=0;Team<2;++Team)
    {
        const FVector2D Court=Team==0 ? South:North;
        const double Toward=Team==0 ? 1.:-1.;
        const FVector2D Start=Court+FVector2D(0,-Toward*1280);
        auto& Bank=Team==0 ? L.AlphaSpawns:L.OmegaSpawns;
        for(int32 I=0;I<10;++I)
            Bank.Emplace(FRotator(0,Toward*90,0),FVector(Start+FVector2D((I%5-2)*115,(I/5)*115),100));
        // Screens extend past the outer slots and are taller than standing eye height.
        const FVector2D Screen=Court+FVector2D(0,-Toward*730);
        Box(L,FVector(Screen,205),{1580,44,410},EERBlockMaterial::Brick);
        FERLayoutSpawnZone& Zone=L.SpawnZones.AddDefaulted_GetRef();
        Zone.Team=Team;
        Zone.StartCount=Bank.Num();
        Zone.Center=FVector(Start,100);
        const double Side=Team==0 ? -1.:1.;
        Zone.ExitRoute={Zone.Center,FVector(Start+FVector2D(Side*990,0),100),
            FVector(Court+FVector2D(Side*990,-Toward*380),100),FVector(Court,100)};
        L.SpawnExitRoutes.Add(Zone.ExitRoute);
        L.RoomAccessRoutes.Add(Zone.ExitRoute);
    }
    L.Spawn=L.AlphaSpawns[0].GetLocation();

    // Put destructible timber in the open junctions, clear of the main walking lines.
    int32 Id=0;
    for(const FVector2D P : {FVector2D(-1500,-470),FVector2D(1730,1180),FVector2D(-2980,670),FVector2D(3120,-470)})
    {
        const double Z=ERProcedural::GroundHeight(L,P);
        ERProcedural::AddPieceCells(Id,EERBlockMaterial::Wood,FBox(FVector(P-FVector2D(52),Z),FVector(P+FVector2D(52),Z+110)),true,Cells,L.Panels);
        Id=L.Panels.Num();
    }
    for(auto& Road : Streets)
    {
        ERProcedural::DrapeRoute(L,Road.Line,100);
        L.TownStreetRoutes.Add(Road.Line);
        L.RoomAccessRoutes.Add(Road.Line);
    }
    TArray<FVector> Patrol=Streets[0].Line;
    for(int32 I=Streets[2].Line.Num()-2;I>0;--I)Patrol.Add(Streets[2].Line[I]);
    L.Routes={L.SpawnExitRoutes[0],MoveTemp(Patrol),L.SpawnExitRoutes[1]};
    if(!ERPlayability::InitialSpawnsOccluded(L) || !ERProcedural::ApplyMapTheme(Config,L))return false;
    const double Area=ERProcedural::PlayableAreaM2(L);
    UE_LOG(LogTemp,Display,TEXT("ER_ALLEYS_STREET_LAYOUT routes=%d stairs=%d area_m2=%.0f"),Streets.Num(),L.StairRoutes.Num(),Area);
    Out=MoveTemp(L);
    return true;
}
