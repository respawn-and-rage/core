#include "ERProceduralMap.h"

bool ERProcedural::BuildWall(const FERProceduralConfig& Config, FERProceduralLayout& Out, const FERCellSettings& Cells)
{
    const UERMapTemplate& Recipe = *Config.TemplateAsset;
    const FVector2D Size = Recipe.SizingTeamSize > 0 ? Recipe.SizingArena : FVector2D(Recipe.ArenaSize);
    if (Recipe.Symmetry != EERTemplateSymmetry::HalfTurn || Config.Floors != 1 ||
        Size.ContainsNaN() || Size.X < 3900 || Size.Y < 3800) return false;

    using Material = EERBlockMaterial;
    FERProceduralLayout L;
    L.LayoutSymmetry = EERTemplateSymmetry::HalfTurn;
    L.ArenaSize = FVector(Size, 1120);
    L.FeatureNames.Add(TEXT("Wall"));
    L.Corridors.Add({-Size * .5, Size * .5});
    FRandomStream Random(Config.Seed);
    const double HalfX = Size.X * .5, HalfY = Size.Y * .5;
    constexpr double Deck = 300, GalleryDeck = 420, WallTop = 720, TowerTop = 760, WallHalf = 130;
    const double Inner = HalfX - 340, Gallery = HalfX - 170;
    const double RearY = -HalfY, Base = RearY + 340;
    const double SpurY = RearY + 150, DoorY = Base + 25;
    const auto Mate = [](FVector Point) { return FVector(-Point.X, -Point.Y, Point.Z); };
    const auto Block = [&](FVector Min, FVector Max, Material Finish, bool Roof = false)
    {
        auto& Piece = L.FixedPieces.Add_GetRef({FTransform(FQuat::Identity, (Min + Max) * .5, (Max - Min) / 100), Finish});
        Piece.Roof = Roof;
    };
    const auto Pair = [&](FVector Min, FVector Max, Material Finish, bool Roof = false)
    {
        Block(Min, Max, Finish, Roof);
        const FBox Rotated = FBox(ForceInit) + Mate(Min) + Mate(Max);
        Block(Rotated.Min, Rotated.Max, Finish, Roof);
    };
    const auto Route = [&](TArray<TArray<FVector>>& Routes, TArray<FVector> Path)
    {
        Routes.Add(Path);
        for (auto& Point : Path) Point = Mate(Point);
        Routes.Add(MoveTemp(Path));
    };
    const auto Ladder = [&](FVector Edge, FVector Normal, double Top)
    {
        const double Rise = Top - Edge.Z;
        const FTransform Frame(Normal.Rotation(), Edge + Normal * 16);
        const FTransform Opposite(Mate(Normal).Rotation(), Mate(Frame.GetLocation()));
        for (const FTransform& Side : {Frame, Opposite})
        {
            L.Ladders.Add({Side, float(Rise + 5), float(Rise)});
            const auto Metal = [&](FVector Min, FVector Max)
            {
                L.FixedPieces.Add({FTransform(Side.GetRotation(),
                    Side.TransformPositionNoScale((Min + Max) * .5), (Max - Min) / 100), Material::Metal});
            };
            for (double Rail : {-42., 42.}) Metal({-4, Rail - 4, 0}, {4, Rail + 4, Rise + 110});
            for (double Z = 25; Z < Rise; Z += 25) Metal({-3, -41, Z - 3}, {3, 41, Z + 3});
        }
        return Frame;
    };

    // The full court stays open between the base facade and the divider.
    L.OpenGroundExcluded.Add(FBox(FVector(-Inner, RearY, 0), FVector(HalfX, -WallHalf, 800)));
    L.OpenGroundExcluded.Add(FBox(FVector(-HalfX, WallHalf, 0), FVector(Inner, HalfY, 800)));
    L.SpawnPocketExcluded = L.OpenGroundExcluded;
    Block({HalfX, -HalfY - 55, 0}, {HalfX + 55, HalfY + 55, 985}, Material::Concrete);
    Block({-HalfX - 55, -HalfY - 55, 0}, {-HalfX, HalfY + 55, 985}, Material::Concrete);
    Pair({-HalfX, -HalfY - 55, 0}, {HalfX, -HalfY, 1030}, Material::Concrete);

    // Low slit course at standing eye height. The cap forms a walkable crest.
    const double SlitStart = FMath::GridSnap(Inner * Random.FRandRange(.24, .38), 10.);
    const double SlitEnd = FMath::GridSnap(Inner * Random.FRandRange(.77, .87), 10.);
    Block({-Inner, -WallHalf, 0}, {Inner, WallHalf, 130}, Material::Stone);
    Block({-Inner, -WallHalf, 190}, {Inner, WallHalf, WallTop}, Material::Stone);
    Block({-SlitStart, -WallHalf, 130}, {SlitStart, WallHalf, 190}, Material::Stone);
    Block({SlitEnd, -WallHalf, 130}, {Inner, WallHalf, 190}, Material::Stone);
    Block({-Inner, -WallHalf, 130}, {-SlitEnd, WallHalf, 190}, Material::Stone);
    L.InaccessibleGround.Add(FBox(FVector(-HalfX, -WallHalf, 0), FVector(HalfX, WallHalf, WallTop)));
    const double CrestAccessX = SlitStart * .58;
    for (double X : {-CrestAccessX, CrestAccessX})
    {
        const FTransform Access = Ladder({X, -WallHalf, 0}, {0, -1, 0}, WallTop);
        Route(L.GroundRoutes, {{X, -450, 100}, Access.TransformPosition({55, 0, 100})});
    }
    L.RooftopRoutes.Add({{-Inner + 110, 0, WallTop + 100}, {Inner - 110, 0, WallTop + 100}});

    // Each corridor stays on its side of the arena. The short end serves
    // the opposite court and the roof of its covered wing.
    constexpr double PassageCeiling = GalleryDeck + 265;
    const double AccessY = RearY + 900;
    const double FarEnd = -AccessY + 145;
    Pair({-HalfX, RearY, 0}, {-Inner, FarEnd, GalleryDeck}, Material::Concrete);
    Pair({-HalfX, RearY, PassageCeiling}, {-Inner, FarEnd, 985}, Material::Concrete, true);
    Pair({-Inner, RearY + 300, GalleryDeck}, {-Inner + 20, AccessY - 105, PassageCeiling}, Material::Concrete);
    Pair({-Inner, AccessY + 105, GalleryDeck}, {-Inner + 20, -AccessY - 105, PassageCeiling}, Material::Concrete);
    Pair({-Inner, -AccessY + 105, GalleryDeck}, {-Inner + 20, FarEnd, PassageCeiling}, Material::Concrete);
    L.InaccessibleGround.Add(FBox(FVector(-HalfX, RearY, 0), FVector(-Inner, FarEnd, GalleryDeck)));
    L.InaccessibleGround.Add(FBox(FVector(Inner, -FarEnd, 0), FVector(HalfX, -RearY, GalleryDeck)));
    for (double Y : {AccessY, -AccessY})
    {
        const FTransform Access = Ladder({-Inner, Y, 0}, {1, 0, 0}, GalleryDeck);
        Route(L.GroundRoutes, {{-Inner + 260, Y, 100}, Access.TransformPosition({55, 0, 100})});
    }
    Route(L.CrossingRoutes, {{-Gallery, SpurY, GalleryDeck + 100}, {-Gallery, -AccessY, GalleryDeck + 100}});

    // The base has one door on the left. Its covered right wing fills the
    // rear of the court almost to the opposite perimeter.
    constexpr double BaseHalf = 500;
    const double FrontY = Base + 335, WingRight = HalfX - 90;
    Pair({-BaseHalf, FrontY - 35, 0}, {BaseHalf, FrontY, Deck - 30}, Material::Concrete);
    Pair({WingRight - 35, RearY, 0}, {WingRight, FrontY - 35, Deck - 30}, Material::Concrete);
    Pair({-BaseHalf, RearY, 0}, {-BaseHalf + 35, DoorY - 95, Deck - 30}, Material::Concrete);
    Pair({-BaseHalf, DoorY + 95, 0}, {-BaseHalf + 35, FrontY - 35, Deck - 30}, Material::Concrete);
    Pair({-BaseHalf, DoorY - 95, 235}, {-BaseHalf + 35, DoorY + 95, Deck - 30}, Material::Concrete);

    // A rear aisle serves a row of rooms. Some have a door to the court,
    // the others look onto it through waist-high openings.
    constexpr double Partition = 25, RoofUnderside = Deck - 30;
    const double Aisle = RearY + 105, RoomsBack = RearY + 210;
    Pair({BaseHalf - Partition, RoomsBack - Partition * .5, 0},
        {BaseHalf, FrontY - 35, RoofUnderside}, Material::Concrete);
    const auto WallOpening = [&](double Left, double Right, double Y, double Depth,
        double DoorX, double HalfOpening, double Sill, double Head)
    {
        Pair({Left, Y, 0}, {DoorX - HalfOpening, Y + Depth, RoofUnderside}, Material::Concrete);
        Pair({DoorX + HalfOpening, Y, 0}, {Right, Y + Depth, RoofUnderside}, Material::Concrete);
        if (Sill > 0) Pair({DoorX - HalfOpening, Y, 0}, {DoorX + HalfOpening, Y + Depth, Sill}, Material::Concrete);
        Pair({DoorX - HalfOpening, Y, Head}, {DoorX + HalfOpening, Y + Depth, RoofUnderside}, Material::Concrete);
    };
    const int32 RoomCount = FMath::Clamp(FMath::RoundToInt32((WingRight - BaseHalf) / 650.), 3, 10);
    const double Width = (WingRight - 35 - BaseHalf) / RoomCount;
    for (int32 Index = 0; Index < RoomCount; ++Index)
    {
        const double Left = BaseHalf + Index * Width, Right = Left + Width, X = (Left + Right) * .5;
        if (Index > 0)
            Pair({Left - Partition * .5, RoomsBack + Partition * .5, 0},
                {Left + Partition * .5, FrontY - 35, RoofUnderside}, Material::Concrete);
        WallOpening(Left, Right, RoomsBack - Partition * .5, Partition, X, 85, 0, 235);
        const bool CourtDoor = Index % 2 == 0;
        WallOpening(Left, Index + 1 == RoomCount ? WingRight : Right, FrontY - 35, 35,
            X, CourtDoor ? 95 : 135, CourtDoor ? 0 : 90, CourtDoor ? 235 : 210);

        const FVector RearDoor(X, RoomsBack, 0), FrontOpening(X, FrontY, 0);
        FERLayoutInterior Room;
        const double NearY = RoomsBack + Partition * .5 + 2, FarY = FrontY - 37;
        Room.Frame = FTransform(FVector(X, (NearY + FarY) * .5, 0));
        Room.Half = {Width * .5 - Partition * .5 - 2, (FarY - NearY) * .5};
        Room.Height = RoofUnderside;
        Room.Kind = EERInteriorKind::BackRoom;
        Room.Walls = 15;
        Room.Doors = {RearDoor, FrontOpening};
        AddInteriorPair(L, MoveTemp(Room));

        TArray<FVector> Path{{0, DoorY, 100}, {320, DoorY, 100}, {320, Aisle, 100},
            {X, Aisle, 100}, {X, CourtDoor ? FrontY + 130 : FrontY - 125, 100}};
        Route(L.RoomAccessRoutes, MoveTemp(Path));
    }

    constexpr double HatchHalf = 85;
    const double HatchBack = RearY + 70, HatchFront = RearY + 230;
    const auto HatchSlab = [&](double Left, double Right, double Tail, double Nose, double Top, double Thickness,
        const auto& Piece)
    {
        Piece(FVector(Left, Tail, Top - Thickness), FVector(Right, HatchBack, Top));
        Piece(FVector(Left, HatchFront, Top - Thickness), FVector(Right, Nose, Top));
        Piece(FVector(Left, HatchBack, Top - Thickness), FVector(-HatchHalf, HatchFront, Top));
        Piece(FVector(HatchHalf, HatchBack, Top - Thickness), FVector(Right, HatchFront, Top));
    };
    HatchSlab(-BaseHalf, WingRight, RearY, FrontY, Deck, 30,
        [&](FVector Min, FVector Max) { Pair(Min, Max, Material::Concrete, true); });
    // The wing roof has its own approach, separated from the tower terrace by a concrete screen.
    Pair({BaseHalf - 20, RearY, Deck}, {BaseHalf, FrontY, Deck + 245}, Material::Concrete);

    // The brick walls are anchored along the base roof. The open platform
    // and its low parapet derive their support from these masonry panels.
    constexpr double TowerHalf = 210, BrickDepth = 25, FloorBase = TowerTop - 25;
    const double TowerFront = RearY + 400, ParapetTop = TowerTop + 75;
    int32 PanelId = 860;
    const auto Masonry = [&](FVector Min, FVector Max, bool Anchored = false)
    {
        AddPieceCells(PanelId++, Material::Brick, FBox(Min, Max), Anchored, Cells, L.Panels);
        AddPieceCells(PanelId++, Material::Brick, FBox(ForceInit) + Mate(Min) + Mate(Max), Anchored, Cells, L.Panels);
    };
    Masonry({-TowerHalf, RearY, Deck}, {-TowerHalf + BrickDepth, TowerFront, FloorBase}, true);
    Masonry({TowerHalf - BrickDepth, RearY, Deck}, {TowerHalf, TowerFront, FloorBase}, true);
    Masonry({-TowerHalf + BrickDepth, RearY, Deck}, {TowerHalf - BrickDepth, RearY + BrickDepth, FloorBase}, true);
    Masonry({-TowerHalf + BrickDepth, TowerFront - BrickDepth, Deck},
        {TowerHalf - BrickDepth, TowerFront, FloorBase}, true);
    HatchSlab(-TowerHalf, TowerHalf, RearY, TowerFront, TowerTop, 25,
        [&](FVector Min, FVector Max) { Masonry(Min, Max); });
    Masonry({-TowerHalf, RearY, TowerTop}, {TowerHalf, RearY + BrickDepth, ParapetTop});
    Masonry({TowerHalf - BrickDepth, RearY + BrickDepth, TowerTop}, {TowerHalf, TowerFront, ParapetTop});
    Masonry({-TowerHalf, RearY + BrickDepth, TowerTop}, {-TowerHalf + BrickDepth, SpurY - 75, ParapetTop});
    Masonry({-TowerHalf, SpurY + 75, TowerTop}, {-TowerHalf + BrickDepth, TowerFront, ParapetTop});
    Masonry({-TowerHalf + BrickDepth, TowerFront - BrickDepth, TowerTop},
        {TowerHalf - BrickDepth, TowerFront, ParapetTop});

    const FTransform InsideLadder = Ladder({0, HatchFront, 0}, {0, -1, 0}, TowerTop);
    Route(L.GroundRoutes, {{0, Base, 100}, {115, Base, 100}, {115, RearY + 105, 100},
        {0, RearY + 105, 100}, InsideLadder.TransformPosition({55, 0, 100})});
    const FTransform OutsideLadder = Ladder({-TowerHalf, SpurY, GalleryDeck}, {-1, 0, 0}, TowerTop);
    // The tower bridge stays at gallery height and opens directly onto the
    // external ladder. Its court-facing edge is unobstructed.
    Pair({-Inner, RearY, GalleryDeck - 30}, {-TowerHalf, RearY + 300, GalleryDeck}, Material::Concrete);
    Route(L.RooftopRoutes, {{-Gallery, SpurY, GalleryDeck + 100}, OutsideLadder.TransformPosition({55, 0, 100})});

    // Keep the wing roof at base height and step down to it after the span.
    const double WingEdge = -FrontY;
    Pair({-WingRight, FarEnd, GalleryDeck - 30}, {-Inner, WingEdge, GalleryDeck}, Material::Concrete);
    Pair({-WingRight, FarEnd, GalleryDeck}, {-WingRight + 15, WingEdge, GalleryDeck + 105}, Material::Concrete);
    Pair({-Inner - 15, FarEnd, GalleryDeck}, {-Inner, WingEdge, GalleryDeck + 105}, Material::Concrete);
    Pair({BaseHalf, FrontY - 20, Deck}, {Inner, FrontY, Deck + 105}, Material::Concrete);
    constexpr double StepRise = 20, StepDepth = 42;
    constexpr int32 StepCount = int32((GalleryDeck - Deck) / StepRise);
    TArray<FVector> Steps{{-Gallery, WingEdge - 55, GalleryDeck + 100}};
    for (int32 Step = 0; Step < StepCount; ++Step)
    {
        const double StartY = WingEdge + Step * StepDepth, Top = GalleryDeck - (Step + 1) * StepRise;
        if (Top > Deck)
            Pair({-WingRight, StartY, Deck}, {-Inner, StartY + StepDepth, Top}, Material::Concrete);
        Steps.Add({-Gallery, StartY + StepDepth * .5, Top + 100});
    }
    const FVector RoofStart(-Gallery, WingEdge + StepCount * StepDepth + 55, Deck + 100);
    Steps.Add(RoofStart);
    Route(L.RooftopRoutes, {{-Gallery, -AccessY, GalleryDeck + 100}, Steps[0]});
    Route(L.StairRoutes, MoveTemp(Steps));
    Route(L.RooftopRoutes, {RoofStart, {-BaseHalf - 150, RoofStart.Y, Deck + 100}});
    Route(L.SpawnExitRoutes, {{0, Base, 100}, {0, DoorY, 100}, {-675, DoorY, 100}, {-675, FrontY + 160, 100}});
    L.GroundRoutes.Append(L.SpawnExitRoutes);
    Route(L.GroundRoutes, {{-675, FrontY + 160, 100}, {-675, -450, 100}, {0, -450, 100}, {675, -450, 100}});
    L.Routes = L.GroundRoutes;
    L.Routes.Append(L.CrossingRoutes);

    for (int32 Index = 0; Index < 10; ++Index)
    {
        const FVector Start((Index % 5 - 2) * 102, Base + 15 + (Index / 5) * 110, 100);
        L.AlphaSpawns.Emplace(FRotator(0, 180, 0), Start);
        L.OmegaSpawns.Emplace(FRotator(0, 0, 0), Mate(Start));
    }
    L.Spawn = L.AlphaSpawns[0].GetLocation();

    Out = MoveTemp(L);
    return true;
}
