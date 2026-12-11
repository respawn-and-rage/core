#include "ERProceduralMap.h"

namespace
{
using M = EERBlockMaterial;
using Kind = EERInteriorKind;
using Path = TArray<FVector>;

FVector Mate(FVector P) { return {-P.X, -P.Y, P.Z}; }
FBox MateBox(const FBox& B) { return FBox(ForceInit) + Mate(B.Min) + Mate(B.Max); }

void PairPath(TArray<Path>& Routes, Path Points)
{
    Routes.Add(Points);
    for (FVector& P : Points) P = Mate(P);
    Routes.Add(MoveTemp(Points));
}

enum class EUpper { Terrace, Apartment, Tower };

// Dimensions in centimetres. Each street or lot is sampled once, including its
// entrances, then turned about the centre. Opposite sides of a street can differ.
struct FUrbanPlan
{
    FERProceduralLayout L;
    const FERCellSettings& Cells;
    FRandomStream Random;
    const double X, Y, Hub;
    int32 PieceId = 0;

    FUrbanPlan(FVector2D Size, int32 Seed, const FERCellSettings& Settings)
        : Cells(Settings), Random(Seed), X(Size.X / 2), Y(Size.Y / 2), Hub(Y - 650)
    {
        L.LayoutSymmetry = EERTemplateSymmetry::HalfTurn;
        L.ArenaSize = FVector(Size, 1100);
    }

    void Single(FVector Min, FVector Max, M Material, bool Roof = false)
    {
        const FTransform Frame(FQuat::Identity, (Min + Max) * .5, (Max - Min) / 100);
        L.FixedPieces.Add_GetRef({Frame, Material}).Roof = Roof;
    }

    void Pair(FVector Min, FVector Max, M Material, bool Roof = false)
    {
        Single(Min, Max, Material, Roof);
        const FBox Other = MateBox(FBox(Min, Max));
        Single(Other.Min, Other.Max, Material, Roof);
    }

    void Deck(FVector Min, FVector Max, M Material)
    {
        Pair(Min, Max, Material, true);
        L.ElevatedDecks.Append({FBox(Min, Max), MateBox(FBox(Min, Max))});
    }

    void Breakable(FVector Min, FVector Max, M Material)
    {
        for (const FBox& Box : {FBox(Min, Max), MateBox(FBox(Min, Max))})
            ERProcedural::AddPieceCells(PieceId++, Material, Box, true, Cells, L.Panels);
    }

    void Reserve(FVector Min, FVector Max)
    {
        const FBox Box(Min, Max);
        L.SpawnPocketExcluded.Append({Box, MateBox(Box)});
        L.OpenGroundExcluded.Append({Box, MateBox(Box)});
    }

    // Shuttered premises along the boundary keep the side streets enclosed.
    // Upper bays project over the footpath, leaving its whole width walkable.
    void StreetEdge(M Masonry)
    {
        const int32 Count = FMath::Max(2, FMath::RoundToInt32(Y / 530));
        const double Width = 2 * Y / Count;
        const M Trim = Masonry == M::Stone ? M::Wood : M::Metal;
        for (int32 I = 0; I < Count; ++I)
        {
            const double A = -Y + I * Width, Mid = A + Width * .5;
            const double Height = (I % 3 == 0 ? 1050. : 850.);
            const M Finish = I % 2 == 0 ? M::Brick : M::Drywall;
            Pair({-X, A, 315}, {-X + 55, A + Width, Height}, Finish);
            Pair({-X, A, 287}, {-X + 75, A + Width, 315}, Trim);
            for (double At : {Mid - 210, Mid + 210})
            {
                Pair({-X + 55, At - 102, 450}, {-X + 62, At + 102, 590}, Trim);
                Pair({-X + 55, At - 117, 438}, {-X + 79, At + 117, 450}, M::Concrete);
            }
            if (I % 2 == 0)
                Pair({-X, Mid - 200, 0}, {-X + 12, Mid + 200, 265}, Trim);
        }
    }

    void Bases(double Offset, M Masonry)
    {
        Pair({-X - 30, -Y - 30, -50}, {X + 30, -Y, 1020}, Masonry);
        Pair({-X - 30, -Y, -50}, {-X, Y, 840}, Masonry);
        StreetEdge(Masonry);
        // Two covered exits. Leave the cross street at Hub clear across its whole width.
        Pair({Offset - 560, -Y + 430, 0}, {Offset + 560, -Y + 470, 310}, M::Concrete);
        Pair({Offset - 560, -Y, 310}, {Offset + 560, -Y + 470, 335}, M::Metal);
        Reserve({Offset - 770, -Y, 0}, {Offset + 770, -Hub, 350});
        for (int32 I = 0; I < 10; ++I)
        {
            const FVector Start(Offset + (I % 5 - 2) * 135, -Y + 135 + (I / 5) * 145, 100);
            L.AlphaSpawns.Emplace(FRotator(0, 90, 0), Start);
            L.OmegaSpawns.Emplace(FRotator(0, -90, 0), Mate(Start));
        }
        L.Spawn = L.AlphaSpawns[0].GetLocation();
        for (double Side : {-1., 1.})
        {
            const double Exit = Offset + Side * 700;
            PairPath(L.SpawnExitRoutes, {{Offset, -Y + 210, 100}, {Exit, -Y + 210, 100},
                {Exit, -Hub, 100}, {0, -Hub, 100}});
        }
    }

    // The local climb line is x=55, the dismount is at x=-100.
    void Ladder(FVector Foot)
    {
        for (double Rail : {-42., 42.})
            Pair(Foot + FVector(-4, Rail - 4, 0), Foot + FVector(4, Rail + 4, 430), M::Metal);
        for (int32 Z = 25; Z < 320; Z += 25)
            Pair(Foot + FVector(-3, -41, Z - 3), Foot + FVector(3, 41, Z + 3), M::Metal);
        L.Ladders.Add({FTransform(Foot), 325, 320});
        L.Ladders.Add({FTransform(FRotator(0, 180, 0), Mate(Foot)), 325, 320});
    }

    void Hatch(double Left, double Right, double Back, double Front, FVector Foot)
    {
        const double A = Foot.X - 4, B = Foot.X + 115, Top = Foot.Z + 320;
        Deck({Left, Back, Top - 20}, {A, Front, Top}, M::Concrete);
        Deck({B, Back, Top - 20}, {Right, Front, Top}, M::Concrete);
        Deck({A, Back, Top - 20}, {B, Foot.Y - 65, Top}, M::Concrete);
        Deck({A, Foot.Y + 65, Top - 20}, {B, Front, Top}, M::Concrete);
        Ladder(Foot);
    }

    // A cross passage with four doors. Upper storeys have open window reveals
    // and one breakable pane. The tower's second climb is across the room.
    void Building(double CX, double CY, double W, double D, Kind Use, EUpper Upper, M Wall, bool Quay = false)
    {
        const double Left = CX - W, Right = CX + W, Back = CY - D, Front = CY + D;
        Reserve({Left - 70, Back - 70, 0}, {Right + 70, Front + 70, 760});
        const FVector Foot(Left + 175, Front - 155, 0);
        const FVector Second(Right - 225, Back + 155, 320);
        const auto Storey = [&](double Z, double Gap, double Sill, double Head, M Finish)
        {
            for (double A : {Back, Front - 20})
            {
                Pair({Left, A, Z}, {CX - Gap, A + 20, Z + 300}, Finish);
                Pair({CX + Gap, A, Z}, {Right, A + 20, Z + 300}, Finish);
                Pair({CX - Gap, A, Z + Head}, {CX + Gap, A + 20, Z + 300}, Finish);
                if (Sill > 0) Pair({CX - Gap, A, Z}, {CX + Gap, A + 20, Z + Sill}, Finish);
            }
            for (double A : {Left, Right - 20})
            {
                Pair({A, Back + 20, Z}, {A + 20, CY - Gap, Z + 300}, Finish);
                Pair({A, CY + Gap, Z}, {A + 20, Front - 20, Z + 300}, Finish);
                Pair({A, CY - Gap, Z + Head}, {A + 20, CY + Gap, Z + 300}, Finish);
                if (Sill > 0) Pair({A, CY - Gap, Z}, {A + 20, CY + Gap, Z + Sill}, Finish);
            }
        };
        const auto Rim = [&](double Z)
        {
            Pair({Left, Back, Z}, {Right, Back + 18, Z + 85}, Wall);
            Pair({Quay ? CX - 185 : Left, Front - 18, Z}, {Right, Front, Z + 85}, Wall);
            for (double A : {Left, Right - 18})
                Pair({A, Back + 18, Z}, {A + 18, Front - 18, Z + 85}, Wall);
        };
        const M Trim = Use == Kind::Home || Wall == M::Stone ? M::Wood : M::Metal;
        const double Opening = Use == Kind::Shop ? 125 : 90;
        Storey(0, Opening, 0, 230, Wall);
        // Flush thresholds, a contrasting fascia and continuous door lintels.
        Pair({Left + 20, Back + 20, 0}, {Right - 20, Front - 20, 2}, Use == Kind::Home ? M::Wood : M::Concrete);
        for (double A : {Back - 14, Front})
        {
            Pair({CX - Opening - 35, A, 230}, {CX + Opening + 35, A + 14, 251}, Trim);
            Pair({Left, A, 282}, {Right, A + 14, 300}, Trim);
        }
        for (double A : {Left - 14, Right})
            Pair({A, Back - 14, 282}, {A + 14, Front + 14, 300}, Trim);
        Hatch(Left, Right, Back, Front, Foot);
        PairPath(L.RoomAccessRoutes, {{CX, Back - 80, 100}, {CX, Front + 80, 100}});
        PairPath(L.RoomAccessRoutes, {{Left - 80, CY, 100}, {Right + 80, CY, 100}});
        PairPath(L.RoomAccessRoutes, {{CX, CY, 100}, {CX, Foot.Y, 100}, Foot + FVector(55, 0, 100)});
        const FVector Landing = Foot + FVector(-100, 0, 420);
        PairPath(L.RooftopRoutes, {Landing, {Landing.X, CY, 420}, {CX, CY, 420}, {Right - 85, CY, 420}});
        FERLayoutInterior Room;
        Room.Frame = FTransform(FVector(CX, CY, 0));
        Room.Half = {W - 20, D - 20};
        Room.Kind = Use;
        Room.Doors = {{CX, Back, 0}, {CX, Front, 0}, {Left, CY, 0}, {Right, CY, 0}, Foot};
        ERProcedural::AddInteriorPair(L, Room);
        if (Upper == EUpper::Terrace)
        {
            Rim(320);
            if (Quay)
                PairPath(L.RooftopRoutes, {{Landing.X, CY, 420}, {Landing.X, Front - 100, 420},
                    {CX - 290, Front - 100, 420}, {CX - 290, -310, 420}, {CX, -310, 420}});
            else if (Use == Kind::Hall || Use == Kind::BackRoom)
            {
                // A service cabinet breaks views across a warehouse roof.
                Pair({Right - 245, Back + 65, 320}, {Right - 75, Back + 175, 450}, M::Metal);
                Pair({Right - 255, Back + 55, 450}, {Right - 65, Back + 185, 460}, M::Concrete);
            }
            return;
        }

        Storey(320, 125, 90, 235, Upper == EUpper::Tower ? Wall : M::Drywall);
        for (double A : {Back - 20, Front})
        {
            Pair({CX - 160, A, 395}, {CX + 160, A + 20, 410}, M::Stone);
            for (double Shutter : {CX - 190, CX + 125})
                Pair({Shutter, A, 410}, {Shutter + 65, A + 20, 555}, Trim);
        }
        Breakable({CX - 125, Back + 9, 410}, {CX + 125, Back + 9 + Cells.GlassThickness, 555}, M::Glass);
        Room.Frame = FTransform(FVector(CX, CY, 320));
        Room.Kind = Use == Kind::Hall ? Kind::BackRoom : Kind::Home;
        Room.Doors = {Foot + FVector(50, 0, 320), Landing - FVector(0, 0, 100)};
        if (Upper == EUpper::Tower)
        {
            Hatch(Left, Right, Back, Front, Second);
            Rim(640);
            Room.Doors.Add(Second);
            PairPath(L.RooftopRoutes, {{CX, CY, 420}, {Second.X + 55, CY, 420}, Second + FVector(55, 0, 100)});
            PairPath(L.RooftopRoutes, {Second + FVector(-100, 0, 420), {CX, CY, 740}, {CX, Front - 90, 740}});
        }
        else if (Use == Kind::Home)
        {
            // A pitched timber roof with a closed attic and a chimney.
            Pair({Left, Back, 620}, {Right, Front, 640}, M::Wood);
            for (double Side : {-1., 1.})
            {
                const FVector Run(Side * (W + 38), 0, -160);
                const FQuat Rotation = Run.Rotation().Quaternion();
                const FVector Center = FVector(CX, CY, 800) + Run * .5;
                const FVector Scale = FVector(Run.Size(), 2 * D + 65, 18) / 100;
                L.FixedPieces.Add({FTransform(Rotation, Center, Scale), M::Wood});
                L.FixedPieces.Add({FTransform(FQuat(FVector::UpVector, PI) * Rotation, Mate(Center), Scale), M::Wood});
            }
            Pair({CX + 140, Back + 95, 640}, {CX + 215, Back + 185, 840}, M::Brick);
        }
        else Pair({Left - 20, Back - 20, 620}, {Right + 20, Front + 20, 648}, M::Concrete);
        ERProcedural::AddInteriorPair(L, MoveTemp(Room));
    }

    // Sixteen 20 cm steps, with a solid core so the low end has no trap beneath it.
    void Flight(double CenterX, double EndY, double Direction, double HalfWidth, M Material)
    {
        const double StartY = EndY - Direction * 480;
        for (int32 I = 0; I < 16; ++I)
        {
            const double A = StartY + Direction * I * 30, B = A + Direction * 30;
            Pair({CenterX - HalfWidth, FMath::Min(A, B), 0},
                {CenterX + HalfWidth, FMath::Max(A, B), (I + 1) * 20.}, Material);
        }
        PairPath(L.StairRoutes, {{CenterX, StartY - Direction * 90, 100}, {CenterX, StartY, 100},
            {CenterX, EndY, 420}, {CenterX, EndY + Direction * 95, 420}});
    }

    void City();
    void LittleTown();
    void Ramelle();
    void Turnpike();
};

void FUrbanPlan::City()
{
    Bases(Random.RandRange(-2, 2) * 90., M::Brick);
    L.FeatureNames = {TEXT("City.Boulevard"), TEXT("City.Crosswalks"), TEXT("City.LoadingBays")};
    const double Lane = Random.RandRange(870, 930);
    const int32 Rows = FMath::Max(1, FMath::FloorToInt32(Hub / 1440));
    const double Pitch = Hub / Rows;
    const bool EastShop = Random.RandRange(0, 1) != 0;
    for (double Side : {-1., 1.})
    {
        const double CX = Side * Lane;
        for (int32 I = 0; I < Rows; ++I)
        {
            const bool Shop = ((I % 2 == 0) == EastShop) == (Side > 0);
            const double CY = -Pitch * (I + (Shop ? .43 : .57));
            const double Depth = FMath::Min(Pitch * .32, double(Random.RandRange(510, 760)));
            Building(CX, CY, 405, Depth, Shop ? Kind::Shop : Kind::Hall,
                Shop ? EUpper::Apartment : EUpper::Terrace, Shop ? M::Brick : M::Concrete);
            // Shop fronts and alleys meet the boulevard at different points.
            PairPath(L.GroundRoutes, {{0, CY, 100}, {CX, CY, 100}});
            if (Shop)
            {
                const double Edge = CX - Side * 405;
                Pair({FMath::Min(Edge, Edge - Side * 155), CY - 240, 260},
                    {FMath::Max(Edge, Edge - Side * 155), CY + 240, 277}, M::Metal);
            }
            if (X > 2750)
                Building(Side * (X - 780), CY, 480, Depth, Kind::BackRoom,
                    EUpper::Terrace, M::Brick);
        }
    }
    // A broken centre stripe and paired zebra crossings lead to the T junctions.
    Pair({370, -Hub, 0}, {Lane - 405, Hub, 4}, M::Concrete);
    for (double Along = 250; Along < Hub - 100; Along += 360)
        Pair({-6, -Along - 80, 0}, {6, -Along + 80, 1}, M::Drywall);
    for (int32 I = 0; I < 5; ++I)
        Pair({28. + I * 68, -100, 0}, {65. + I * 68, 100, 1}, M::Drywall);
    PairPath(L.CrossingRoutes, {{0, -Hub, 100}, {Lane, -Hub, 100}, {Lane, Hub, 100}, {0, Hub, 100}});
    PairPath(L.GroundRoutes, {{0, -Hub, 100}, {0, 0, 100}, {0, Hub, 100}});
    PairPath(L.GroundRoutes, {{0, 0, 100}, {X - 150, 0, 100}});
    // A parked trailer with a cab, climbable cargo and a loading platform.
    const double Truck = Rows > 1 ? -Pitch : -Pitch * .76;
    Pair({122, Truck - 200, 0}, {313, Truck + 305, 92}, M::Metal);
    Pair({105, Truck - 200, 92}, {330, Truck + 305, 140}, M::Metal);
    Pair({105, Truck + 185, 140}, {330, Truck + 305, 230}, M::Concrete);
    Pair({125, Truck + 305, 158}, {310, Truck + 310, 214}, M::Metal);
    for (double A : {105., 313.})
        for (double B : {Truck - 160, Truck + 188})
            Pair({A, B, 0}, {A + 17, B + 75, 92}, M::Stone);
    Breakable({120, Truck - 420, 0}, {305, Truck - 310, 45}, M::Wood);
    Breakable({120, Truck - 310, 0}, {305, Truck - 200, 95}, M::Wood);
    Reserve({80, Truck - 490, 0}, {350, Truck + 355, 300});
}

void FUrbanPlan::LittleTown()
{
    Bases(Random.RandRange(420, 690), M::Stone);
    L.FeatureNames = {TEXT("LittleTown.Market"), TEXT("LittleTown.Gardens"), TEXT("LittleTown.RoofHatches")};
    const double ShopX = Random.RandRange(790, 890), ShopY = -Random.RandRange(65, 155);
    Building(ShopX, ShopY, 420, 400, Kind::Shop, EUpper::Terrace, M::Stone);
    // A timber awning projects into the market. A low counter flanks its open door.
    const double Eave = ShopX - 420;
    for (int32 I = 0; I < 10; ++I)
        Pair({Eave - 185, ShopY - 355 + I * 71, 255}, {Eave, ShopY - 284 + I * 71, 270},
            I % 2 == 0 ? M::Wood : M::Drywall);
    for (double Post : {ShopY - 330, ShopY + 315})
        Pair({Eave - 175, Post, 0}, {Eave - 160, Post + 15, 255}, M::Wood);
    Breakable({Eave - 115, ShopY - 340, 0}, {Eave - 45, ShopY - 140, 90}, M::Wood);
    const int32 Rows = FMath::Max(1, FMath::FloorToInt32((Hub - 570) / 1250));
    const double Pitch = (Hub - 570) / Rows;
    for (int32 I = 0; I < Rows; ++I)
    {
        const double CY = -570 - Pitch * (I + .5);
        const double Depth = FMath::Min(530., Pitch * .5 - 125);
        const double Home = Random.RandRange(630, 930);
        Building(-Home, CY, 425, Depth, Kind::Home, EUpper::Apartment, M::Brick);
        // A walled garden off the rear of the shop, with entrances at opposite corners.
        const double Gate = Random.RandRange(500, 700);
        Pair({Gate, CY - Depth, 0}, {Gate + 20, CY + Depth - 210, 165}, M::Stone);
        Pair({Gate + 20, CY - Depth, 0}, {Gate + 570, CY - Depth + 20, 165}, M::Stone);
        Pair({Gate + 710, CY - Depth + 205, 0}, {Gate + 730, CY + Depth, 150}, M::Brick);
        Pair({Gate + 210, CY + Depth - 20, 0}, {Gate + 710, CY + Depth, 150}, M::Brick);
        PairPath(L.GroundRoutes, {{Gate + 635, CY - Depth - 80, 100}, {Gate + 635, CY, 100},
            {Gate + 110, CY, 100}, {Gate + 110, CY + Depth + 80, 100}});
        FERLayoutInterior Court;
        Court.Frame = FTransform(FVector(Gate + 365, CY, 0));
        Court.Half = {340, Depth - 20};
        Court.Kind = Kind::Court;
        Court.Doors = {{Gate + 635, CY - Depth, 0}, {Gate + 110, CY + Depth, 0}};
        ERProcedural::AddInteriorPair(L, MoveTemp(Court));
        if (X >= 3000)
            Building(X - 900, CY, 465, Depth, Kind::Shop, EUpper::Terrace, M::Stone);
    }

    // One crooked path between the stalls, two perimeter alleys and a cross-cut through both shops.
    PairPath(L.CrossingRoutes, {{0, -Hub, 100}, {X - 205, -Hub, 100}, {X - 205, Hub, 100}, {0, Hub, 100}});
    PairPath(L.GroundRoutes, {{0, -Hub, 100}, {0, -610, 100}, {-85, -350, 100}, {0, 0, 100},
        {85, 350, 100}, {0, 610, 100}, {0, Hub, 100}});
    PairPath(L.GroundRoutes, {{0, 0, 100}, {0, ShopY, 100}, {X - 205, ShopY, 100}});
    Breakable({45, -485, 0}, {169, -365, 110}, M::Wood);
}

void FUrbanPlan::Ramelle()
{
    Bases(-Random.RandRange(320, 680), M::Stone);
    L.FeatureNames = {TEXT("Ramelle.Quays"), TEXT("Ramelle.TwinBridges"), TEXT("Ramelle.BellTowers")};
    const double River = Random.RandRange(245, 320);
    L.PoolWater.Emplace(FVector(-X, -River, -48), FVector(X, River, -24));
    // The same shallow banks as Ruins. Both ends of the lower passage can be waded out.
    const TArray<double> Cuts{-Y, -River - 48, -River, -River + 48, River - 48, River, River + 48, Y};
    for (int32 I = 1; I < Cuts.Num(); ++I)
    {
        const double A = Cuts[I - 1], B = Cuts[I];
        const double ZA = ERProcedural::RuinsGroundHeight(L, {0, A}), ZB = ERProcedural::RuinsGroundHeight(L, {0, B});
        L.FlatGroundQuads.Append({{-X, A, ZA}, {-X, B, ZB}, {X, B, ZB}, {X, A, ZA}});
    }
    const double Bridge = X * Random.FRandRange(.36f, .49f);
    Deck({Bridge - 185, -440, 290}, {Bridge + 185, 440, 320}, M::Stone);
    for (double Edge : {Bridge - 185, Bridge + 155})
    {
        for (double Pier : {-440., 375.})
            Pair({Edge, Pier, 0}, {Edge + 30, Pier + 65, 290}, M::Stone);
        // The outside parapet opens onto a timber walk from the lower roof.
        if (Edge > Bridge)
            Pair({Edge, -440, 320}, {Edge + 30, 185, 410}, M::Brick);
        else Pair({Edge, -440, 320}, {Edge + 30, 440, 410}, M::Brick);
    }
    for (double Direction : {-1., 1.}) Flight(Bridge, -Direction * 440, Direction, 155, M::Stone);
    PairPath(L.RooftopRoutes, {{Bridge, -345, 420}, {Bridge, 345, 420}});
    Reserve({Bridge - 230, -1050, 0}, {Bridge + 230, 1050, 510});
    L.UnderpassRoute = {{-X + 150, 0, 52}, {0, 0, 52}, {X - 150, 0, 52}};
    L.GroundRoutes.Add(L.UnderpassRoute);
    // A roofed towpath section at each end of the canal, opening under the arches.
    Pair({X - 485, -265, 195}, {X, 265, 220}, M::Brick);
    for (double Side : {-1., 1.})
        Pair({X - 485, Side * 240 - 25, -48}, {X, Side * 240 + 25, 195}, M::Stone);
    const int32 Rows = FMath::Max(1, FMath::FloorToInt32((Hub - 1020) / 1350));
    const double Pitch = (Hub - 1020) / Rows;
    for (int32 I = 0; I < Rows; ++I)
    {
        const double CY = -1020 - (I + .5) * Pitch;
        const double Depth = FMath::Min(Pitch * .5 - 95, 560.);
        Building(Bridge, CY, 420, Depth, Kind::Hall, I == 0 ? EUpper::Tower : EUpper::Apartment, M::Stone);
        Building(-Bridge, CY, 415, Depth, Kind::Home, EUpper::Terrace, M::Brick, I == 0);
        if (I == 0)
        {
            const double Start = CY + Depth;
            Deck({-Bridge - 415, Start, 295}, {-Bridge - 185, -185, 320}, M::Wood);
            Pair({-Bridge - 415, Start, 320}, {-Bridge - 397, -185, 410}, M::Wood);
            Pair({-Bridge - 397, -203, 320}, {-Bridge - 185, -185, 410}, M::Wood);
            Pair({-Bridge - 205, Start, 320}, {-Bridge - 185, -440, 410}, M::Wood);
        }
    }
    PairPath(L.GroundRoutes, {{0, -Hub, 100}, {Bridge, -Hub, 100}, {Bridge, -1010, 100}});
    Path Ford{{0, -Hub, 100}};
    for (int32 I = 1; I + 1 < Cuts.Num(); ++I)
        Ford.Add({0, Cuts[I], 100 + ERProcedural::RuinsGroundHeight(L, {0, Cuts[I]})});
    Ford.Add({0, Hub, 100});
    PairPath(L.CrossingRoutes, MoveTemp(Ford));
    Breakable({205, -715, 0}, {345, -570, 100}, M::Wood);
}

void FUrbanPlan::Turnpike()
{
    Bases(Random.RandRange(230, 520), M::Concrete);
    L.FeatureNames = {TEXT("Turnpike.Concourse"), TEXT("Turnpike.FireEscape"), TEXT("Turnpike.FreightDocks")};
    const double StairX = X - 440;
    const double Office = Random.RandRange(800, 935);
    const int32 Rows = FMath::Max(1, FMath::FloorToInt32((Hub - 370) / 1460));
    const double Pitch = (Hub - 370) / Rows;
    for (int32 I = 0; I < Rows; ++I)
    {
        const double CY = -370 - Pitch * (I + .5);
        Building(-Office, CY, 485, FMath::Min(Pitch * .5 - 140, 640.), Kind::Hall, EUpper::Apartment, M::Brick);
        // Loading dock, stepped freight and a metal container with an open end.
        const double CargoX = Random.RandRange(640, 810);
        Pair({CargoX - 210, CY - 260, 0}, {CargoX + 210, CY + 260, 100}, M::Concrete);
        Pair({CargoX - 210, CY - 260, 100}, {CargoX - 190, CY + 260, 365}, M::Metal);
        Pair({CargoX + 190, CY - 260, 100}, {CargoX + 210, CY + 260, 365}, M::Metal);
        Pair({CargoX - 190, CY + 240, 100}, {CargoX + 190, CY + 260, 365}, M::Metal);
        Pair({CargoX - 210, CY - 260, 365}, {CargoX + 210, CY + 260, 385}, M::Metal);
        Breakable({CargoX + 220, CY - 205, 0}, {CargoX + 340, CY - 85, 105}, M::Wood);
        for (int32 J = 0; J < 5; ++J)
            Pair({CargoX - 130, CY - 410 + 30. * J, 0}, {CargoX + 130, CY - 380 + 30. * J, 20. * (J + 1)}, M::Concrete);
        PairPath(L.StairRoutes, {{CargoX, CY - 490, 100}, {CargoX, CY - 410, 100}, {CargoX, CY - 260, 200}, {CargoX, CY, 200}});
        Reserve({CargoX - 240, CY - 540, 0}, {CargoX + 360, CY + 290, 360});
    }

    // The viaduct doubles as the station ceiling. Side doors open under the tracks.
    Deck({0, -350, 290}, {X - 245, 350, 320}, M::Concrete);
    Pair({-630, -350, 0}, {-175, -320, 290}, M::Concrete);
    Pair({175, -350, 0}, {630, -320, 290}, M::Concrete);
    Pair({-175, -350, 225}, {175, -320, 290}, M::Concrete);
    for (double A : {-320., 120.})
        Pair({600, A, 0}, {630, A + 200, 290}, M::Brick);
    Pair({600, -120, 225}, {630, 120, 290}, M::Concrete);
    Pair({260, -290, 0}, {500, -235, 48}, M::Wood);
    Pair({260, -310, 0}, {500, -290, 105}, M::Metal);
    FERLayoutInterior Hall;
    Hall.Frame = FTransform(FVector(0, -160, 0));
    Hall.Half = {595, 160};
    Hall.Height = 290;
    Hall.Walls = 1;
    Hall.Kind = Kind::Hall;
    Hall.Doors = {{0, -335, 0}, {-615, 0, 0}, {615, 0, 0}};
    ERProcedural::AddInteriorPair(L, MoveTemp(Hall));
    PairPath(L.CrossingRoutes, {{0, -Hub, 100}, {0, -335, 100}, {0, 335, 100}, {0, Hub, 100}});
    PairPath(L.GroundRoutes, {{0, -Hub, 100}, {X - 115, -Hub, 100}, {X - 115, Hub, 100}, {0, Hub, 100}});
    PairPath(L.RoomAccessRoutes, {{0, 0, 100}, {X - 115, 0, 100}});
    Flight(StairX, -350, 1, 135, M::Metal);
    Pair({-X + 245, -350, 320}, {StairX - 135, -330, 405}, M::Concrete);
    Pair({StairX + 135, -350, 320}, {X - 245, -330, 405}, M::Concrete);
    for (double Edge : {-260., 205.})
        Pair({StairX - 40, Edge, 0}, {StairX + 40, Edge + 55, 290}, M::Concrete);
    PairPath(L.RooftopRoutes, {{StairX, -255, 420}, {StairX, 0, 420}, {-StairX, 0, 420}, {-StairX, 255, 420}});
    // Low rails run across the viaduct. Keep the centre between them clear.
    Pair({-X + 245, -90, 320}, {X - 245, -78, 325}, M::Metal);
    Pair({180, -275, 320}, {445, -140, 425}, M::Metal);
    Pair({-600, -465, 238}, {600, -350, 258}, M::Metal);
    Pair({-310, -450, 0}, {-280, -420, 238}, M::Metal);
    Pair({280, -450, 0}, {310, -420, 238}, M::Metal);
    Reserve({StairX - 165, -1020, 0}, {StairX + 165, 350, 460});
}
}

bool ERProcedural::BuildUrbanDistrict(const FERProceduralConfig& Config, FERProceduralLayout& Out, const FERCellSettings& Cells)
{
    const UERMapTemplate& T = *Config.TemplateAsset;
    const FVector2D Size = T.SizingTeamSize > 0 ? T.SizingArena : FVector2D(T.ArenaSize);
    if (T.Symmetry != EERTemplateSymmetry::HalfTurn || Config.Floors != 1 || Size.ContainsNaN() ||
        Size.X > 30000 || Size.Y > 30000) return false;
    FUrbanPlan Plan(Size, Config.Seed, Cells);
    switch (T.Archetype)
    {
    case EERMapArchetype::City:
        if (Size.X < 3200 || Size.Y < 6000) return false;
        Plan.City();
        break;
    case EERMapArchetype::LittleTown:
        if (Size.X < 4000 || Size.Y < 4600) return false;
        Plan.LittleTown();
        break;
    case EERMapArchetype::Ramelle:
        if (Size.X < 3600 || Size.Y < 5300) return false;
        Plan.Ramelle();
        break;
    case EERMapArchetype::Turnpike:
        if (Size.X < 3900 || Size.Y < 4800) return false;
        Plan.Turnpike();
        break;
    default: return false;
    }
    auto& L = Plan.L;
    L.Routes = L.CrossingRoutes;
    L.Routes.Append(L.GroundRoutes);
    L.Routes.Append(L.SpawnExitRoutes);
    L.Routes.Append(L.RoomAccessRoutes);
    L.Routes.Append(L.StairRoutes);
    L.Routes.Append(L.RooftopRoutes);
    Out = MoveTemp(L);
    return true;
}
