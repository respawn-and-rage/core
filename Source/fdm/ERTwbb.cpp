#include "ERProceduralMap.h"

bool ERProcedural::BuildTwbb(const FERProceduralConfig& Config, FERProceduralLayout& Out, const FERCellSettings& Cells)
{
    const UERMapTemplate& Recipe = *Config.TemplateAsset;
    const FVector2D Size = Recipe.SizingTeamSize > 0 ? Recipe.SizingArena : FVector2D(Recipe.ArenaSize);
    if (Recipe.Symmetry != EERTemplateSymmetry::HalfTurn || Config.Floors != 1 ||
        Size.ContainsNaN() || Size.X < 3700 || Size.Y < 5000) return false;

    using Material = EERBlockMaterial;
    FERProceduralLayout Layout;
    Layout.LayoutSymmetry = EERTemplateSymmetry::HalfTurn;
    Layout.ArenaSize = FVector(Size, 950);
    Layout.FeatureNames = {TEXT("Twbb.SpawnGalleries"), TEXT("Twbb.LoadingCourts"), TEXT("Twbb.Underpasses"), TEXT("Twbb.RaisedCourt")};

    const auto Mate = [](FVector Point) { return FVector(-Point.X, -Point.Y, Point.Z); };
    const auto Block = [&](FVector Min, FVector Max, Material Finish, bool Roof = false)
    {
        auto& Piece = Layout.FixedPieces.Add_GetRef({
            FTransform(FQuat::Identity, (Min + Max) * .5, (Max - Min) / 100), Finish});
        Piece.Roof = Roof;
    };
    const auto Pair = [&](FVector Min, FVector Max, Material Finish, bool Roof = false)
    {
        Block(Min, Max, Finish, Roof);
        const FBox Rotated = FBox(ForceInit) + Mate(Min) + Mate(Max);
        Block(Rotated.Min, Rotated.Max, Finish, Roof);
    };
    const auto RoutePair = [&](TArray<TArray<FVector>>& Routes, TArray<FVector> Path)
    {
        Routes.Add(Path);
        for (FVector& Point : Path) Point = Mate(Point);
        Routes.Add(MoveTemp(Path));
    };

    const FQuat HalfTurn(FVector::UpVector, PI);
    const auto OrientedPair = [&](const FTransform& Frame, Material Finish, bool Roof = false)
    {
        Layout.FixedPieces.Add_GetRef({Frame, Finish}).Roof = Roof;
        const FTransform Opposite(HalfTurn * Frame.GetRotation(), Mate(Frame.GetLocation()), Frame.GetScale3D());
        Layout.FixedPieces.Add_GetRef({Opposite, Finish}).Roof = Roof;
    };
    const auto RampPair = [&](FVector Base, FVector Top, double Width, double Depth, Material Finish)
    {
        const FVector Rise = Top - Base;
        const FQuat Rotation = Rise.Rotation().Quaternion();
        const FVector Center = (Base + Top) * .5 - Rotation.GetUpVector() * (Depth * .5);
        OrientedPair(FTransform(Rotation, Center, FVector(Rise.Length(), Width, Depth) / 100), Finish);
    };
    const auto WallPair = [&](FVector A, FVector B, double Height, Material Finish)
    {
        const FVector Along = B - A;
        const FVector Scale = FVector(Along.Size2D() + 40, 40, Height) / 100;
        const FVector Center = (A + B) * .5 + FVector(0, 0, Height * .5);
        OrientedPair(FTransform(Along.Rotation(), Center, Scale), Finish);
    };

    const double HalfX = Size.X * .5, HalfY = Size.Y * .5;
    FRandomStream Random(Config.Seed);
    const double RearHalfWidth = HalfX * Random.FRandRange(.29f, .35f);
    const double Waist = FMath::GridSnap(double(Random.FRandRange(1120.f, 1240.f)), 20.);
    const double GateY = -FMath::Clamp(HalfY * .275, 1115., 2450.);
    const double ShoulderDepth = (HalfX - RearHalfWidth) * Random.FRandRange(.88f, .96f);
    const double ShoulderEnd = FMath::Max(ShoulderDepth + 220, HalfY * .53);
    if (-HalfY + ShoulderEnd >= GateY - 100) return false;
    const FVector Rim[] = {
        {RearHalfWidth, -HalfY, 0},
        {HalfX, -HalfY + ShoulderDepth, 0},
        {HalfX, -HalfY + ShoulderEnd, 0},
        {Waist, GateY, 0},
        {Waist, 0, 0},
    };
    const auto Left = [](FVector Point) { return FVector(-Point.X, Point.Y, Point.Z); };
    WallPair(Left(Rim[0]), Rim[0], 900, Material::Concrete);
    TArray<FVector> RightOutside;
    RightOutside.Append(Rim, UE_ARRAY_COUNT(Rim));
    RightOutside.Append({{HalfX, 0, 0}, {HalfX, -HalfY, 0}});
    TArray<FVector> LeftOutside, OppositeRight, OppositeLeft;
    for (const FVector& Point : RightOutside)
    {
        LeftOutside.Add(Left(Point));
        OppositeRight.Add(Mate(Point));
        OppositeLeft.Add(Mate(Left(Point)));
    }
    Layout.InaccessibleGroundPolygons = {MoveTemp(RightOutside), MoveTemp(LeftOutside),
        MoveTemp(OppositeRight), MoveTemp(OppositeLeft)};
    for (int32 Index = 1; Index < UE_ARRAY_COUNT(Rim); ++Index)
    {
        const FVector A = Rim[Index - 1], B = Rim[Index];
        const FVector C = Left(B), D = Left(A);
        WallPair(A, B, 900, Material::Concrete);
        WallPair(D, C, 900, Material::Concrete);
        Layout.FlatGroundQuads.Append({A, D, C, B, Mate(A), Mate(D), Mate(C), Mate(B)});
    }

    // Perpendicular gallery arms share a corner. Their open ends empty into
    // the same court, while the inner walls screen all the initial starts.
    const double Apex = -HalfY + 250;
    const double Arm = FMath::GridSnap(double(Random.FRandRange(710.f, 780.f)), 20.);
    constexpr double GalleryHalf = 220;
    const double ExitX = Arm + 125;
    const double CourtBack = Apex + Arm + 285;
    const double CourtSide = FMath::Min(FMath::Clamp(HalfY * .44, 1100., 1850.), GateY - CourtBack - 90);
    if (CourtSide < 480) return false;
    const double CourtFront = CourtBack + CourtSide;
    const double CourtCenter = (CourtBack + CourtFront) * .5, CrossY = CourtBack + 105;

    for (double Side : {-1., 1.})
    {
        WallPair({0, Apex - GalleryHalf, 0}, {Side * Arm, Apex + Arm - GalleryHalf, 0}, 310, Material::Brick);
        WallPair({0, Apex + GalleryHalf, 0}, {Side * Arm, Apex + Arm + GalleryHalf, 0}, 330, Material::Concrete);
        const FVector CanopyStart(Side * 125, Apex + 125, 326);
        const FVector CanopyEnd(Side * (Arm - 45), Apex + Arm - 45, 326);
        const FVector Span = CanopyEnd - CanopyStart;
        OrientedPair(FTransform(Span.Rotation(), (CanopyStart + CanopyEnd) * .5,
            FVector(Span.Size2D(), 345, 32) / 100), Material::Metal, true);
        RoutePair(Layout.SpawnExitRoutes, {{0, Apex, 100}, {Side * ExitX, Apex + ExitX, 100},
            {Side * ExitX, CrossY, 100}, {0, CrossY, 100}});
    }
    const FBox SpawnCourt(FVector(-ExitX - 100, -HalfY, 0), FVector(ExitX + 100, CourtBack, 400));
    Layout.OpenGroundExcluded = {SpawnCourt, FBox(ForceInit) + Mate(SpawnCourt.Min) + Mate(SpawnCourt.Max)};

    const double CourtHalf = CourtSide * .5;
    const FBox Plaza(FVector(-CourtHalf, CourtBack, 0), FVector(CourtHalf, CourtFront, 2));
    const FBox OppositePlaza = FBox(ForceInit) + Mate(Plaza.Min) + Mate(Plaza.Max);
    Pair(Plaza.Min, Plaza.Max, Material::Concrete);
    Layout.Plazas = {Plaza, OppositePlaza};
    for (const FBox& Court : Layout.Plazas)
        Layout.OpenGroundExcluded.Add(FBox(Court.Min, Court.Max + FVector(0, 0, 360)));
    // Every start belongs to a gallery arm. Keep generated spawn pockets
    // out of the courts and the three approaches.
    Layout.SpawnPocketExcluded.Add(FBox(FVector(-HalfX, -HalfY, 0), FVector(HalfX, HalfY, Layout.ArenaSize.Z)));

    const double CoverX = FMath::Min(390., CourtHalf - 95);
    const double StackOffset = Random.FRandRange(-25.f, 55.f);
    const FBox Stack(FVector(CoverX - 80, CourtCenter + StackOffset - 65, 2),
        FVector(CoverX + 80, CourtCenter + StackOffset + 65, 107));
    AddPieceCells(900, Material::Wood, Stack, true, Cells, Layout.Panels);
    AddPieceCells(901, Material::Wood, FBox(ForceInit) + Mate(Stack.Min) + Mate(Stack.Max), true, Cells, Layout.Panels);
    Pair({-CoverX - 95, CourtCenter + 105, 2}, {-CoverX + 95, CourtCenter + 160, 145}, Material::Concrete);

    constexpr double TunnelHalf = 625, WallThickness = 35, DeckHalf = TunnelHalf + WallThickness;
    constexpr double DeckEnd = 420, LightWellHalf = 90, Roof = 320, UnderRoof = 290;
    constexpr double DividerHeight = 655, WingHeight = 440, WingDepth = 60, PortalHeight = 270;
    constexpr double MiddleDoor = 195, FlankDoor = 140;
    constexpr double JunctionY = -303, JunctionHalf = 112;
    constexpr double LaneHalf = 515, LaneRun = 360;
    const double LaneHeight = FMath::GridSnap(double(Random.FRandRange(80.f, 92.f)), 2.);
    const double FlankX = (Waist + DeckHalf) * .5;
    const double LaneWidth = Waist - DeckHalf;

    // The court gates keep three distinct entrances. One doorway through
    // each divider leads down from its raised gallery into the undercroft.
    const auto GatePiece = [&](double LeftX, double RightX, double Base)
    {
        Pair({LeftX, GateY - WingDepth * .5, Base}, {RightX, GateY + WingDepth * .5, WingHeight}, Material::Concrete);
    };
    GatePiece(-Waist - 25, -FlankX - FlankDoor, 0);
    GatePiece(-FlankX + FlankDoor, -MiddleDoor, 0);
    GatePiece(MiddleDoor, FlankX - FlankDoor, 0);
    GatePiece(FlankX + FlankDoor, Waist + 25, 0);
    GatePiece(-MiddleDoor, MiddleDoor, PortalHeight);
    GatePiece(-FlankX - FlankDoor, -FlankX + FlankDoor, PortalHeight);
    GatePiece(FlankX - FlankDoor, FlankX + FlankDoor, PortalHeight);
    Pair({TunnelHalf, GateY + WingDepth * .25, 0},
        {DeckHalf, JunctionY - JunctionHalf, DividerHeight}, Material::Brick);
    Pair({TunnelHalf, JunctionY + JunctionHalf, 0},
        {DeckHalf, -GateY - WingDepth * .25, DividerHeight}, Material::Brick);
    Pair({TunnelHalf, JunctionY - JunctionHalf, UnderRoof},
        {DeckHalf, JunctionY + JunctionHalf, DividerHeight}, Material::Brick);

    Pair({DeckHalf, -LaneHalf, 0}, {Waist, LaneHalf, LaneHeight}, Material::Concrete);
    for (double Direction : {-1., 1.})
        RampPair({FlankX, Direction * (LaneHalf + LaneRun), 0},
            {FlankX, Direction * LaneHalf, LaneHeight}, LaneWidth, LaneHeight + 20, Material::Concrete);
    const double TurnX = FMath::GridSnap(double(Random.FRandRange(325.f, 365.f)), 10.);
    const double LandingX = TurnX + 28;
    RampPair({LandingX, JunctionY, 0}, {DeckHalf, JunctionY, LaneHeight},
        JunctionHalf * 2 - 30, LaneHeight + 20, Material::Concrete);
    const FBox GalleryBounds(FVector(DeckHalf, -LaneHalf - LaneRun - 30, 0),
        FVector(Waist, LaneHalf + LaneRun + 30, 300));
    Layout.OpenGroundExcluded.Add(GalleryBounds);
    Layout.OpenGroundExcluded.Add(FBox(ForceInit) + Mate(GalleryBounds.Min) + Mate(GalleryBounds.Max));

    // The offset service partitions block an end-to-end shot and route
    // foot traffic around opposite ends. They touch the terrace underside.
    constexpr double PartitionY = -172, PartitionEnd = 170;
    Pair({-TunnelHalf, PartitionY - 18, 0}, {PartitionEnd, PartitionY + 18, UnderRoof}, Material::Concrete);

    // A broad paved terrace spans the middle. The offset ramps leave the
    // ground crossing open, and a narrow light well punctuates its ceiling.
    const auto DeckPair = [&](FVector Min, FVector Max)
    {
        Pair(Min, Max, Material::Concrete, true);
        Layout.ElevatedDecks.Add(FBox(Min, Max));
        Layout.ElevatedDecks.Add(FBox(ForceInit) + Mate(Min) + Mate(Max));
    };
    DeckPair({-TunnelHalf, -DeckEnd, UnderRoof}, {TunnelHalf, -LightWellHalf, Roof});
    DeckPair({160, -LightWellHalf, UnderRoof}, {TunnelHalf, LightWellHalf, Roof});
    Pair({-160, -LightWellHalf - 20, Roof}, {160, -LightWellHalf, Roof + 90}, Material::Metal);

    constexpr double RampX = 440, RampHalf = 112, RampRun = 565, RampDepth = 28;
    const FVector RampBase(RampX, -DeckEnd - RampRun, 0);
    const FVector RampTop(RampX, -DeckEnd, Roof);
    RampPair(RampBase, RampTop, RampHalf * 2, RampDepth, Material::Concrete);
    Pair({-TunnelHalf, -DeckEnd, Roof}, {RampX - RampHalf, -DeckEnd + 20, Roof + 90}, Material::Metal);
    Pair({RampX + RampHalf, -DeckEnd, Roof}, {TunnelHalf, -DeckEnd + 20, Roof + 90}, Material::Metal);
    Pair({250, -270, Roof}, {345, -185, Roof + 105}, Material::Concrete);

    const FVector RampStart = RampBase - FVector(0, 55, 0) + FVector(0, 0, 100);
    const FVector RampLanding = RampTop + FVector(0, 85, 100);
    RoutePair(Layout.RooftopRoutes, {RampStart, RampBase + FVector(0, 0, 100),
        RampTop + FVector(0, 0, 100), RampLanding});
    RoutePair(Layout.RooftopRoutes, {RampLanding, {RampX, DeckEnd - 85, Roof + 100},
        {-RampX, DeckEnd - 85, Roof + 100}});

    const FVector Approach(0, -485, 100), TurnIn(TurnX, -360, 100), TurnOut(TurnX, -74, 100);
    Layout.UnderpassRoute = {{0, GateY - 125, 100}, Approach, TurnIn, TurnOut,
        {0, 0, 100}, Mate(TurnOut), Mate(TurnIn), Mate(Approach), {0, -GateY + 125, 100}};
    TArray<FVector> Middle{{0, CrossY, 100}};
    Middle.Append(Layout.UnderpassRoute);
    Middle.Add({0, -CrossY, 100});
    Layout.GroundRoutes.Add(MoveTemp(Middle));

    RoutePair(Layout.CrossingRoutes, {{0, CrossY, 100}, {FlankX, CrossY, 100}, {FlankX, GateY, 100},
        {FlankX, -LaneHalf - LaneRun, 100}, {FlankX, -LaneHalf, LaneHeight + 100},
        {FlankX, LaneHalf, LaneHeight + 100}, {FlankX, LaneHalf + LaneRun, 100},
        {FlankX, -GateY, 100}, {FlankX, -CrossY, 100}, {0, -CrossY, 100}});
    RoutePair(Layout.RoomAccessRoutes, {{FlankX, JunctionY, LaneHeight + 100},
        {DeckHalf, JunctionY, LaneHeight + 100}, {LandingX, JunctionY, 100}, {TurnX, JunctionY, 100}});
    RoutePair(Layout.GroundRoutes, {{0, RampStart.Y, 100}, RampStart});

    FERLayoutInterior Hall;
    Hall.Frame = FTransform(FVector(0, (-DeckEnd - LightWellHalf) * .5, 0));
    Hall.Half = {TunnelHalf, (DeckEnd - LightWellHalf) * .5};
    Hall.Height = UnderRoof;
    Hall.Kind = EERInteriorKind::Hall;
    Hall.Walls = 10;
    Hall.Doors = {{0, -DeckEnd, 0}, {TurnX, -LightWellHalf, 0}, {DeckHalf, JunctionY, LaneHeight}};
    AddInteriorPair(Layout, MoveTemp(Hall));
    Layout.Routes = Layout.GroundRoutes;
    Layout.Routes.Append(Layout.CrossingRoutes);
    Layout.Routes.Append(Layout.RoomAccessRoutes);
    Layout.Routes.Append(Layout.SpawnExitRoutes);

    // Interleave the arms so a small party still uses both exits.
    for (int32 Index = 0; Index < 10; ++Index)
    {
        const double Side = Index % 2 == 0 ? 1. : -1.;
        const double Along = 115 + (Index / 2) * 110;
        const FVector Start(Side * Along, Apex + Along, 100);
        const FVector Facing(Side, 1, 0);
        Layout.AlphaSpawns.Emplace(Facing.Rotation(), Start);
        Layout.OmegaSpawns.Emplace(Mate(Facing).Rotation(), Mate(Start));
    }
    Layout.Spawn = Layout.AlphaSpawns[0].GetLocation();
    Out = MoveTemp(Layout);
    return true;
}
