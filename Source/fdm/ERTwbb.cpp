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
    // The match seed shapes the two shoulders of a court separately: a long chamfer, a square
    // yard or a narrow one. The neck, the gates and the terrace follow their own draws.
    enum class EShoulder : uint8 { Chamfer, Yard, Narrow };
    using Shoulder = EShoulder;
    const Shoulder Shoulders[][2] = {
        {Shoulder::Chamfer, Shoulder::Chamfer}, {Shoulder::Yard, Shoulder::Narrow}, {Shoulder::Yard, Shoulder::Yard},
        {Shoulder::Chamfer, Shoulder::Narrow}, {Shoulder::Yard, Shoulder::Chamfer}};
    const int32 Match = PlanSeed(Config);
    const auto& Shape = Shoulders[PlanChoice(Match, UE_ARRAY_COUNT(Shoulders), 0x54574242u)];
    const bool WideNeck = PlanChoice(Match, 2, 0x4e45434bu) == 1;
    const double WaistLimit = FMath::Clamp(HalfX * .68, 1120., 1600.);
    const double Waist = FMath::GridSnap(FMath::Lerp(1120., WaistLimit,
        WideNeck ? Random.FRandRange(.7, 1.) : Random.FRandRange(0., .25)), 20.);
    const double GateY = -FMath::Clamp(HalfY * (PlanChoice(Match, 3, 0x47415445u) * .05 + Random.FRandRange(.22, .26)), 1115., 2450.);
    // Perpendicular gallery arms share a corner. Their open ends empty into
    // the same court, while the inner walls screen all the initial starts.
    const double Apex = -HalfY + 250;
    const double Arm = FMath::GridSnap(double(Random.FRandRange(710.f, 780.f)), 20.);
    constexpr double GalleryHalf = 220;
    const double ExitX = Arm + 125;
    const double CourtBack = Apex + Arm + 285, CrossY = CourtBack + 105;
    const double FlankX = (Waist + 660) * .5;

    // A court may stand off the axis of its gate, with the opposing court off to the other side.
    // The offset shrinks until the gallery, the court and the three approaches all fit the rim.
    TArray<FVector> Rims[2];
    double Shift = 0, CourtSide = 0;
    const int32 Lean = PlanChoice(Match, 3, 0x4c45414eu) - 1;
    const FRandomStream Draws = Random;
    bool Fits = false;
    for (double Reach = Lean == 0 ? 0. : 1.; !Fits && Reach > -.01; Reach -= .2)
    {
        Random = Draws;
        const double Most = FMath::Min(1500., FMath::Min(HalfX * .34, HalfX - 1230)) * Random.FRandRange(.75, 1.);
        Shift = Lean == 0 || Reach < .1 ? 0. : FMath::GridSnap(Lean * Reach * Most, 10.);
        CourtSide = FMath::Min(FMath::Clamp(HalfY * Random.FRandRange(.34, .46), 900., 1850.),
            GateY - CourtBack - (Shift == 0 ? 90. : 360.));
        Fits = CourtSide >= 480;
        for (int32 Index = 0; Index < 2; ++Index)
        {
            const Shoulder Kind = Shape[Index];
            const double Hand = Index == 0 ? 1. : -1., Toward = Hand * Shift;
            const double Outer = Kind == Shoulder::Narrow ?
                FMath::Min(HalfX, FMath::Max3(HalfX * .8, Waist + 250, Toward + 1230)) : HalfX;
            const double Rear = FMath::Min(Outer - 200, FMath::Max(450 + Toward,
                HalfX * (Kind == Shoulder::Chamfer ? Random.FRandRange(.25, .33) : Random.FRandRange(.42, .58))));
            const double Cut = (Outer - Rear) * (Kind == Shoulder::Chamfer ? Random.FRandRange(.86, .96) : Random.FRandRange(.34, .6));
            const double End = FMath::Clamp(HalfY * Random.FRandRange(.46, .62), Cut + 220, HalfY + GateY - 150);
            Fits &= End >= Cut + 200;
            Rims[Index] = {{Hand * Rear, -HalfY, 0}, {Hand * Outer, -HalfY + Cut, 0},
                {Hand * Outer, -HalfY + End, 0}, {Hand * Waist, GateY, 0}, {Hand * Waist, 0, 0}};
            // The front corner of the court stays clear of the wall that closes on the gate.
            const double Close = (CourtBack + CourtSide + HalfY - End) / (HalfY + GateY - End);
            if (Shift != 0 && Close > 0)
                Fits &= FMath::Lerp(Outer, Waist, Close) > Toward + CourtSide * .5 + 130;
            // The flank approaches run past the cover standing on the court.
            const double Cover = FMath::Min(390., CourtSide * .5 - 95);
            for (double Offset : {-Cover, Cover})
                Fits &= Shift == 0 || FMath::Abs(Hand * FlankX - Shift - Offset) > 170;
        }
    }
    if (!Fits) return false;
    WallPair(Rims[1][0], Rims[0][0], 900, Material::Concrete);
    for (const auto& Rim : Rims)
    {
        const double Edge = FMath::Sign(Rim[0].X) * HalfX;
        TArray<FVector> Outside = Rim, Opposite;
        Outside.Append({{Edge, 0, 0}, {Edge, -HalfY, 0}});
        for (const FVector& Point : Outside) Opposite.Add(Mate(Point));
        Layout.InaccessibleGroundPolygons.Add(MoveTemp(Outside));
        Layout.InaccessibleGroundPolygons.Add(MoveTemp(Opposite));
    }
    for (int32 Index = 1; Index < Rims[0].Num(); ++Index)
    {
        const FVector A = Rims[0][Index - 1], B = Rims[0][Index];
        const FVector C = Rims[1][Index], D = Rims[1][Index - 1];
        WallPair(A, B, 900, Material::Concrete);
        WallPair(D, C, 900, Material::Concrete);
        Layout.FlatGroundQuads.Append({A, D, C, B, Mate(A), Mate(D), Mate(C), Mate(B)});
    }

    const double CourtFront = CourtBack + CourtSide;
    const double CourtCenter = (CourtBack + CourtFront) * .5;

    for (double Side : {-1., 1.})
    {
        WallPair({Shift, Apex - GalleryHalf, 0}, {Shift + Side * Arm, Apex + Arm - GalleryHalf, 0}, 310, Material::Brick);
        WallPair({Shift, Apex + GalleryHalf, 0}, {Shift + Side * Arm, Apex + Arm + GalleryHalf, 0}, 330, Material::Concrete);
        const FVector CanopyStart(Shift + Side * 125, Apex + 125, 326);
        const FVector CanopyEnd(Shift + Side * (Arm - 45), Apex + Arm - 45, 326);
        const FVector Span = CanopyEnd - CanopyStart;
        OrientedPair(FTransform(Span.Rotation(), (CanopyStart + CanopyEnd) * .5,
            FVector(Span.Size2D(), 345, 32) / 100), Material::Metal, true);
        RoutePair(Layout.SpawnExitRoutes, {{Shift, Apex, 100}, {Shift + Side * ExitX, Apex + ExitX, 100},
            {Shift + Side * ExitX, CrossY, 100}, {Shift, CrossY, 100}});
    }
    const FBox SpawnCourt(FVector(Shift - ExitX - 100, -HalfY, 0), FVector(Shift + ExitX + 100, CourtBack, 400));
    Layout.OpenGroundExcluded = {SpawnCourt, FBox(ForceInit) + Mate(SpawnCourt.Min) + Mate(SpawnCourt.Max)};

    const double CourtHalf = CourtSide * .5;
    const FBox Plaza(FVector(Shift - CourtHalf, CourtBack, 0), FVector(Shift + CourtHalf, CourtFront, 2));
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
    const FBox Stack(FVector(Shift + CoverX - 80, CourtCenter + StackOffset - 65, 2),
        FVector(Shift + CoverX + 80, CourtCenter + StackOffset + 65, 107));
    AddPieceCells(900, Material::Wood, Stack, true, Cells, Layout.Panels);
    AddPieceCells(901, Material::Wood, FBox(ForceInit) + Mate(Stack.Min) + Mate(Stack.Max), true, Cells, Layout.Panels);
    Pair({Shift - CoverX - 95, CourtCenter + 105, 2}, {Shift - CoverX + 95, CourtCenter + 160, 145}, Material::Concrete);

    constexpr double TunnelHalf = 625, WallThickness = 35, DeckHalf = TunnelHalf + WallThickness;
    constexpr double LightWellHalf = 90, Roof = 320, UnderRoof = 290;
    const double DeckEnd = FMath::GridSnap(FMath::Lerp(420., FMath::Clamp(-GateY - 700, 420., 760.),
        PlanChoice(Match, 3, 0x4445434bu) * .5), 10.);
    constexpr double DividerHeight = 655, WingHeight = 440, WingDepth = 60, PortalHeight = 270;
    constexpr double MiddleDoor = 195, FlankDoor = 140;
    constexpr double JunctionY = -303, JunctionHalf = 112;
    constexpr double LaneHalf = 515, LaneRun = 360;
    const double LaneHeight = FMath::GridSnap(double(Random.FRandRange(80.f, 92.f)), 2.);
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

    constexpr double RampHalf = 112, RampRun = 565, RampDepth = 28;
    const double RampX = Random.RandRange(0, 1) == 0 ? 440. : -440.;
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
    TArray<FVector> Middle{{Shift, CrossY, 100}};
    if (Shift != 0) Middle.Add({Shift, CourtFront + 70, 100});
    Middle.Append(Layout.UnderpassRoute);
    if (Shift != 0) Middle.Add({-Shift, -CourtFront - 70, 100});
    Middle.Add({-Shift, -CrossY, 100});
    Layout.GroundRoutes.Add(MoveTemp(Middle));

    RoutePair(Layout.CrossingRoutes, {{Shift, CrossY, 100}, {FlankX, CrossY, 100}, {FlankX, GateY, 100},
        {FlankX, -LaneHalf - LaneRun, 100}, {FlankX, -LaneHalf, LaneHeight + 100},
        {FlankX, LaneHalf, LaneHeight + 100}, {FlankX, LaneHalf + LaneRun, 100},
        {FlankX, -GateY, 100}, {FlankX, -CrossY, 100}, {-Shift, -CrossY, 100}});
    RoutePair(Layout.RoomAccessRoutes, {{FlankX, JunctionY, LaneHeight + 100},
        {DeckHalf, JunctionY, LaneHeight + 100}, {LandingX, JunctionY, 100}, {TurnX, JunctionY, 100}});
    RoutePair(Layout.GroundRoutes, {{0, RampStart.Y, 100}, RampStart});

    // Shipping containers turn each shoulder into a yard of its own. Everything beside them stays
    // wide enough to run through, and the three approaches stay clear.
    constexpr double ContainerLong = 300, ContainerShort = 120, ContainerHeight = 260, Aisle = 150;
    TArray<FBox> Containers;
    for (const auto& Rim : Rims)
    {
        const int32 Wanted = Random.RandRange(0, HalfX > 2600 ? 5 : 3);
        const double Hand = FMath::Sign(Rim[0].X);
        for (int32 Attempt = 0, Placed = 0; Attempt < 60 && Placed < Wanted; ++Attempt)
        {
            const bool Lengthways = Random.RandRange(0, 2) != 0;
            const FVector Half(Lengthways ? ContainerShort : ContainerLong, Lengthways ? ContainerLong : ContainerShort, 0);
            const FVector Spot(Hand * FMath::GridSnap(Random.FRandRange(FlankX, HalfX), 10.),
                FMath::GridSnap(Random.FRandRange(CourtBack, GateY), 10.), 0);
            const FBox Box(Spot - Half, Spot + Half + FVector(0, 0, ContainerHeight));
            bool Clear = FMath::Abs(Spot.X) - Half.X > FlankX + FlankDoor + 40 && Box.Max.Y < GateY - 200;
            for (int32 Edge = 1; Clear && Edge < Rim.Num(); ++Edge)
            {
                // Distance to the inside of each rim wall, taken at the nearest corner.
                const FVector Direction = (Rim[Edge] - Rim[Edge - 1]).GetSafeNormal();
                const FVector Inside(-Hand * Direction.Y, Hand * Direction.X, 0);
                const double Gap = FVector::DotProduct(Spot - Rim[Edge], Inside)
                    - FMath::Abs(Inside.X) * Half.X - FMath::Abs(Inside.Y) * Half.Y;
                Clear = Gap > Aisle + 20;
            }
            // The way from an offset court to the middle gate crosses in front of it.
            Clear &= Shift == 0 || Box.Max.Y < CourtFront - 80 || FMath::Abs(Spot.X) - Half.X > FMath::Abs(Shift) + 200;
            for (const FBox& Court : {Plaza, SpawnCourt})Clear &= !Court.ExpandBy(FVector(Aisle, Aisle, 0)).Intersect(Box);
            for (const FBox& Other : Containers) Clear &= !Other.ExpandBy(FVector(Aisle, Aisle, 0)).Intersect(Box);
            if (!Clear) continue;
            Containers.Add(Box);
            Pair(Box.Min, Box.Max, Material::Metal);
            ++Placed;
        }
    }

    FERLayoutInterior Hall;
    Hall.Frame = FTransform(FVector(0, (-DeckEnd - LightWellHalf) * .5, 0));
    Hall.Half = {TunnelHalf, (DeckEnd - LightWellHalf) * .5};
    Hall.Height = UnderRoof;
    Hall.Kind = EERInteriorKind::Hall;
    Hall.Walls = 10;
    Hall.Doors = {{0, -DeckEnd, 0}, {TurnX, -LightWellHalf, 0}, {DeckHalf, JunctionY, LaneHeight}};
    AddInteriorPair(Layout, MoveTemp(Hall));
    if (Shift != 0) Layout.FeatureNames.Add(TEXT("Twbb.OffsetCourts"));
    Layout.Routes = Layout.GroundRoutes;
    Layout.Routes.Append(Layout.CrossingRoutes);
    Layout.Routes.Append(Layout.RoomAccessRoutes);
    Layout.Routes.Append(Layout.SpawnExitRoutes);

    // Interleave the arms so a small party still uses both exits.
    for (int32 Index = 0; Index < 10; ++Index)
    {
        const double Side = Index % 2 == 0 ? 1. : -1.;
        const double Along = 115 + (Index / 2) * 110;
        const FVector Start(Shift + Side * Along, Apex + Along, 100);
        const FVector Facing(Side, 1, 0);
        Layout.AlphaSpawns.Emplace(Facing.Rotation(), Start);
        Layout.OmegaSpawns.Emplace(Mate(Facing).Rotation(), Mate(Start));
    }
    Layout.Spawn = Layout.AlphaSpawns[0].GetLocation();
    Out = MoveTemp(Layout);
    return true;
}
