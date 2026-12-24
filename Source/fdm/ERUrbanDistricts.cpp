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

enum class EUpper { Terrace, Apartment };

// What carries a destructible piece besides the pieces it touches.
struct FHold
{
    bool Base = false; // lies along a fixed structure
    bool Span = false; // crosses a void at street level
    FVector2D Ends = FVector2D::ZeroVector; // bearing at the low and high end of its long side
};

// Centimetres. Starts stay paired. A street, a roof run and a landmark may
// occupy just one side of a district. Shared pieces opt into a half-turn.
struct FUrbanPlan
{
    FERProceduralLayout L;
    const FERCellSettings& Cells;
    FRandomStream Random;
    // Picks the structure of the district. Retries redraw the details from Random.
    const int32 Match;
    const double X, Y, Hub;
    int32 PieceId = 0;

    FUrbanPlan(FVector2D Size, int32 Seed, int32 MatchSeed, const FERCellSettings& Settings)
        : Cells(Settings), Random(Seed), Match(MatchSeed), X(Size.X / 2), Y(Size.Y / 2), Hub(Y - 650)
    {
        L.ArenaSize = FVector(Size, 2000);
    }

    void Single(FVector Min, FVector Max, M Material, bool Roof = false)
    {
        const FTransform Frame(FQuat::Identity, (Min + Max) * .5, (Max - Min) / 100);
        L.FixedPieces.Add_GetRef({Frame, Material}).Roof = Roof;
    }

    void Pair(FVector Min, FVector Max, M Material, bool Roof = false)
    {
        Single(Min, Max, Material, Roof);
        if (!Twin) return;
        const FBox Other = MateBox(FBox(Min, Max));
        Single(Other.Min, Other.Max, Material, Roof);
    }

    void Deck(FVector Min, FVector Max, M Material)
    {
        Pair(Min, Max, Material, true);
        L.ElevatedDecks.Emplace(Min,Max);
        if (Twin) L.ElevatedDecks.Add(MateBox(FBox(Min,Max)));
    }

    void Breakable(FVector Min, FVector Max, M Material)
    {
        const FBox Box(Min,Max);
        ERProcedural::AddPieceCells(PieceId++, Material, Box, true, Cells, L.Panels);
        if (Twin)
            ERProcedural::AddPieceCells(PieceId++, Material, MateBox(Box), true, Cells, L.Panels);
    }

    // A whole member in damage cells, with its half-turn mate.
    void Member(const FTransform& Frame, FVector Size, M Material, const FHold& Hold)
    {
        const FTransform Other(FQuat(FVector::UpVector, PI) * Frame.GetRotation(), Mate(Frame.GetLocation()));
        for (int32 I = 0; I < (Twin ? 2 : 1); ++I)
        {
            auto& Panel = ERProcedural::AddSolidPanel(PieceId++, Material, I ? Other : Frame, Size, Cells, L.Panels);
            Panel.bAnchorBottom = Hold.Base; Panel.bSpan = Hold.Span; Panel.EndBearing = Hold.Ends;
        }
    }

    void Member(FVector Min, FVector Max, M Material, const FHold& Hold = FHold())
    {
        Member(FTransform((Min + Max) * .5), Max - Min, Material, Hold);
    }

    void Reserve(FVector Min, FVector Max)
    {
        const FBox Box(Min, Max);
        L.SpawnPocketExcluded.Add(Box); L.OpenGroundExcluded.Add(Box);
        if (Twin) { L.SpawnPocketExcluded.Add(MateBox(Box)); L.OpenGroundExcluded.Add(MateBox(Box)); }
    }

    // Each strip ends at the actual street front. There is no enclosing box
    // behind it. The cut-outs also exclude pocket spawns and automatic infill.
    enum class Style { Avenue, Village, River, Station };
    Style District = Style::Avenue;
    bool Twin = true;
    FRandomStream Facades{Random.GetInitialSeed() ^ 0x217341};

    void Front(double A, double B, double Edge, int32 Direction, bool End = false)
    {
        // On a half-turn plan each frontage (including returns) faces the
        // opposite way to its mate. Sample window bays and roof depth once.
        const bool Paired = L.LayoutSymmetry == EERTemplateSymmetry::HalfTurn;
        if (Paired && Direction > 0) return;
        const double Run = B - A;
        const int32 Bays = FMath::Max(1, FMath::RoundToInt32(Run / (District == Style::Station ? 1050. : 710.)));
        const double Span = Run / Bays;
        const double Base = District == Style::River && !End && A<0 && B>0 ? L.PoolWater[0].Min.Z : -10.;
        const bool Village = District == Style::Village, River = District == Style::River;
        const bool Station = District == Style::Station;
        const auto Point = [&](double U, double V, double Z)
        {
            const double Cross = Direction * (Edge + V);
            return End ? FVector(U,Cross,Z) : FVector(Cross,U,Z);
        };
        const auto Box = [&](double U, double V, double Z, double W, double Depth, double Top, M Finish)
        {
            const FVector P = Point(U,V,Z), Q = Point(U+W,V+Depth,Top);
            const int32 First = L.FixedPieces.Num();
            if (Paired) Pair(P.ComponentMin(Q), P.ComponentMax(Q), Finish);
            else Single(P.ComponentMin(Q), P.ComponentMax(Q), Finish);
            // The glazing bars and shutter seams sit flush against a solid facade.
            if (Depth<=12 && V<0)
                for (int32 J=First; J<L.FixedPieces.Num(); ++J) L.FixedPieces[J].VisualOnly=true;
        };
        for (int32 I=0; I<Bays; ++I)
        {
            const double U = A + I*Span;
            const int32 Floors = Village ? 1 + Facades.RandRange(0,1) : River ? 2 : Facades.RandRange(2,4);
            const double H = Floors*300;
            const double D = Facades.RandRange(225,390);
            // The street front closes the map, so it never wears brick or timber: those always break.
            const M Finish = Village ? M::Drywall : River ? (I%2 ? M::Stone : M::Concrete) :
                Station ? M::Concrete : Facades.RandRange(0,2)==0 ? M::Drywall : M::Stone;
            const M Frame = M::Metal;
            Box(U,0,Base,Span,D,H,Finish);
            Box(U,-16,H,Span,D+30, H+22, Village ? M::Stone : M::Concrete);
            Box(U,-10,0,Span,10,57,River ? M::Stone : M::Concrete);
            if (Village || River)
            {
                const double Width = FMath::Min(390.,D);
                const FVector P = Point(U+Span*.5,Width*.5,H+22);
                Gable(P, Width*.5+22, Span, End, M::Stone);
                if (Span>350 && I%2==0) Box(U+70,45,H+22,65,66,H+185, M::Stone);
            }
            else
            {
                Box(U,-12,263,Span,12,292,Frame);
                if (Span>390) Box(U+60,45,H+22,140,125,H+98,Frame);
            }
            if (Span<200) continue;
            const int32 N = FMath::Max(1,FMath::FloorToInt32(Span/210));
            const double Bay = Span/N;
            for (int32 F=0; F<Floors; ++F)
            {
                if (F==0 && !River && !Village && Span>405)
                {
                    Box(U+55,-7,0,Span-110,7,246,Frame);
                    for (int32 K=1; K<6; ++K) Box(U+55,-10,K*39,Span-110,3,K*39+5, M::Concrete);
                    continue;
                }
                for (int32 J=0; J<N; ++J)
                {
                    const double C = U+Bay*(J+.5), W = Station ? Bay*.43 : 59.;
                    const double Z = F*300+93;
                    Box(C-W,-8,Z,W*2,8,Z+132,Frame);
                    Box(C-W-9,-19,Z-12,W*2+18,19,Z, M::Concrete);
                    Box(C-4,-11,Z,8,3,Z+132,Finish);
                    if (Village || River) Box(C-W,-11,Z+86,W*2,3,Z+93,Finish);
                }
            }
        }
    }

    double LastWest=0, LastEast=0;

    void Band(double A, double B, double West, double East)
    {
        const auto Cut = [&](FVector Min, FVector Max)
        {
            if (Max.X-Min.X<1) return;
            L.InaccessibleGround.Emplace(Min,Max);
            L.SpawnPocketExcluded.Emplace(Min,Max);
        };
        Cut({-X,A,-80},{-West,B,1800});
        Cut({East,A,-80},{X,B,1800});
        const auto Floor = [&](double U, double V, double Z)
        {
            L.FlatGroundQuads.Append({{-West,U,Z},{-West,V,Z},{East,V,Z},{East,U,Z}});
        };
        if (District==Style::River && A<0 && B>0)
        {
            const FBox& Channel=L.PoolWater[0];
            Floor(A,Channel.Min.Y-50,0);
            Floor(Channel.Min.Y,Channel.Max.Y,Channel.Min.Z);
            Floor(Channel.Max.Y+50,B,0);
        }
        else Floor(A,B,0);
        // Continue the frontage around each return instead of filling the
        // entire cut-out with a rectangular building visible from above.
        if (A>-Y)
        {
            const auto ReturnWall=[&](double Before, double After, int32 Sign)
            {
                if(FMath::Abs(Before-After)<120) return;
                const double Start=FMath::Min(Before*Sign,After*Sign);
                const double Finish=FMath::Max(Before*Sign,After*Sign);
                const int32 Facing=After<Before ? 1 : -1;
                Front(Start,Finish,A*Facing,Facing,true);
            };
            ReturnWall(LastWest,West,-1);
            ReturnWall(LastEast,East,1);
        }
        LastWest=West; LastEast=East;
        Front(A,B,West,-1);
        Front(A,B,East,1);
        if (A==-Y) Front(-West,East,Y,-1,true);
        if (B==Y) Front(-West,East,Y,1,true);
    }

    // With a hold the two slopes are destructible, otherwise they are fixed.
    void Gable(FVector P, double Half, double Length, bool AlongX, M Finish, const FHold* Hold = nullptr)
    {
        const double Rise=FMath::Min(Half*.46,188.);
        for (double Side : {-1.,1.})
        {
            const FVector Run=AlongX ? FVector(0,Side*Half,-Rise) : FVector(Side*Half,0,-Rise);
            const FVector Center=P+FVector(0,0,Rise)+Run*.5;
            const FVector Scale(Run.Size()/100.,Length/100.,.17);
            const FQuat Rotation=Run.Rotation().Quaternion();
            if(Hold)
            {
                Member(FTransform(Rotation,Center),Scale*100,Finish,*Hold);
                continue;
            }
            L.FixedPieces.Add({FTransform(Rotation,Center,Scale),Finish});
            if (L.LayoutSymmetry==EERTemplateSymmetry::HalfTurn)
                L.FixedPieces.Add({FTransform(FQuat(FVector::UpVector, PI)*Rotation,Mate(Center),Scale),Finish});
        }
    }

    void RoomSpace(FERLayoutInterior Space)
    {
        if (Twin) ERProcedural::AddInteriorPair(L,MoveTemp(Space));
        else L.Interiors.Add(MoveTemp(Space));
    }

    void Route(TArray<Path>& Routes, Path Points)
    {
        if (Twin) PairPath(Routes,MoveTemp(Points));
        else Routes.Add(MoveTemp(Points));
    }

    void SpanRoof(double U, double A, double B, M Surface, double Half = 111, double Z = 320, int32 JunctionSides = 0)
    {
        if (B<=A) return;
        Deck({U-Half,A,Z-21},{U+Half,B,Z},Surface);
        for (double Side : {-1.,1.})
        {
            if(JunctionSides==2 || (JunctionSides==1 && Side>0) || (JunctionSides==3 && Side<0))continue;
            const double Edge=U+Side*(Half-6);
            const int32 First=L.FixedPieces.Num();
            Pair({Edge-5,A,Z+77},{Edge+5,B,Z+87},Surface);
            Pair({Edge-5,A,Z+37},{Edge+5,B,Z+42},Surface);
            const int32 Count=FMath::Max(1,FMath::CeilToInt32((B-A)/235.));
            for (int32 J=0;J<=Count;++J)
            {
                const double V=A+4+(B-A-8)*J/Count;
                Pair({Edge-5,V-4,Z},{Edge+5,V+4,Z+77},Surface);
            }
            ERProcedural::JoinPieces(L,First,Twin);
        }
    }

    // A walk over an open lot stands on its own posts.
    void Posts(double U, double A, double B, M Surface, double Half = 111)
    {
        // An odd number of bays leaves the middle of the lot free to cross.
        const int32 Count=2*FMath::FloorToInt32((B-A)/1000.)+1;
        const int32 First=L.FixedPieces.Num();
        for(int32 J=0;J<=Count;++J)
        {
            const double V=FMath::Lerp(A+16,B-16,double(J)/Count);
            for(double Side : {-1.,1.})
                Pair({U+Side*(Half-12)-9,V-9,0},{U+Side*(Half-12)+9,V+9,299},Surface);
        }
        ERProcedural::JoinPieces(L,First,Twin);
    }

    void Balcony(double A,double B,double V)
    {
        Deck({A,V-110,299},{B,V+110,320},M::Metal);
        for(double Edge:{V-110,V+100})
        {
            Single({A,Edge,397},{B,Edge+10,407},M::Metal);
            for(double U=A+20;U<B-10;U+=150)
                Single({U,Edge,320},{U+10,Edge+10,397},M::Metal);
        }
    }

    void Bases(double Offset)
    {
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
        if (Twin) L.Ladders.Add({FTransform(FRotator(0, 180, 0), Mate(Foot)), 325, 320});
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

    // Back plots behind the main frontages may stay open, so the blocks do not form a full grid.
    bool Vacant() { return Random.FRand()<.34f; }

    // A roof passage normally opens to the left. A yard on the other bank needs it on the right.
    bool OpenRight = false;

    // A cross passage with four doors. Upper storeys have open window reveals
    // and a breakable pane. Station offices also open onto the raised line.
    void Building(double CX, double CY, double W, double D, Kind Use, EUpper Upper, M Wall, bool Quay = false, bool Linked = false, bool Cross = false)
    {
        const double Left = CX - W, Right = CX + W, Back = CY - D, Front = CY + D;
        Reserve({Left - 70, Back - 70, 0}, {Right + 70, Front + 70, 760});
        const FVector Foot(Left + 175, Front - 155, 0);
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
                if (Sill > 0 || (Linked && Z>0 && !(Cross && (A==Left)==(District==Style::Village)))) Pair({A, CY - Gap, Z}, {A + 20, CY + Gap, Z + 90}, Finish);
            }
        };
        const auto Rim = [&](double Z)
        {
            for (double V : {Back, Front-18})
            {
                if (Linked)
                {
                    Pair({Left,V,Z},{CX-111,V+18,Z+85},Wall);
                    Pair({CX+111,V,Z},{Right,V+18,Z+85},Wall);
                }
                else Pair({Quay && V>CY ? CX-185 : Left,V,Z},{Right,V+18,Z+85},Wall);
            }
            for (double A : {Left, Right-18})
            {
                if (Cross && ((A==Left)!=OpenRight || (District==Style::Village && Use==Kind::Shop && Upper==EUpper::Terrace)) && Z==320)
                {
                    Pair({A,Back+18,Z},{A+18,CY-110,Z+85},Wall);
                    Pair({A,CY+110,Z},{A+18,Front-18,Z+85},Wall);
                }
                else Pair({A,Back+18,Z},{A+18,Front-18,Z+85},Wall);
            }
        };
        // Trim on a wall that breaks has to break with it.
        const M Trim = Use == Kind::Home || Wall == M::Stone || Wall == M::Brick ? M::Wood : M::Metal;
        const double Opening = Use == Kind::Shop ? 125 : 90;
        Storey(0, Opening, 0, 230, Wall);
        // Flush thresholds, a contrasting fascia and continuous door lintels.
        Pair({Left + 20, Back + 20, 0}, {Right - 20, Front - 20, 2}, Use == Kind::Home ? M::Wood : M::Concrete);
        const int32 FirstTrim = L.FixedPieces.Num();
        for (double A : {Back - 14, Front})
        {
            Pair({CX - Opening - 35, A, 230}, {CX + Opening + 35, A + 14, 251}, Trim);
            Pair({Left, A, 282}, {Right, A + 14, 300}, Trim);
        }
        for (double A : {Left - 14, Right})
            Pair({A, Back - 14, 282}, {A + 14, Front + 14, 300}, Trim);
        ERProcedural::JoinPieces(L, FirstTrim, Twin);
        Hatch(Left, Right, Back, Front, Foot);
        Route(L.RoomAccessRoutes, {{CX, Back - 80, 100}, {CX, Front + 80, 100}});
        Route(L.RoomAccessRoutes, {{Left - 80, CY, 100}, {Right + 80, CY, 100}});
        Route(L.RoomAccessRoutes, {{CX, CY, 100}, {CX, Foot.Y, 100}, Foot + FVector(55, 0, 100)});
        const FVector Landing = Foot + FVector(-100, 0, 420);
        Route(L.RooftopRoutes, {Landing, {Landing.X, CY, 420}, {CX, CY, 420}, {Linked ? CX + 80 : Right - 85, CY, 420}});
        FERLayoutInterior Room;
        Room.Frame = FTransform(FVector(CX, CY, 0));
        Room.Half = {W - 20, D - 20};
        Room.Kind = Use;
        Room.Doors = {{CX, Back, 0}, {CX, Front, 0}, {Left, CY, 0}, {Right, CY, 0}, Foot};
        RoomSpace(Room);
        if (Linked)
        {
            Reserve({CX-120,Back,290},{CX+120,Front,520});
            if (District==Style::Village && Use==Kind::Home && Upper==EUpper::Terrace)
            {
                // A pitched wing with a broad flat ridge walk beside the roof hatch.
                Gable({Right-129,CY,328},136,2*D,false,M::Brick);
            }
        }
        if (Upper == EUpper::Terrace)
        {
            Rim(320);
            if (Quay)
                Route(L.RooftopRoutes, {{Landing.X, CY, 420}, {Landing.X, Front - 100, 420},
                    {CX - 290, Front - 100, 420}, {CX - 290, -310, 420}});
            else if (Use == Kind::Hall || Use == Kind::BackRoom)
            {
                // A service cabinet breaks views across a warehouse roof.
                Pair({Right - 245, Back + 65, 320}, {Right - 75, Back + 175, 450}, M::Metal);
                Pair({Right - 255, Back + 55, 450}, {Right - 65, Back + 185, 460}, M::Concrete);
            }
            return;
        }

        Storey(320, 125, Linked ? 0 : 90, 235, M::Drywall);
        for (double A : {Back - 20, Front})
        {
            if (!Linked) Pair({CX - 160, A, 395}, {CX + 160, A + 20, 410}, M::Stone);
            for (double Shutter : {CX - 190, CX + 125})
                Pair({Shutter, A, 410}, {Shutter + 65, A + 20, 555}, Trim);
        }
        if (Linked)
        {
            const double Pane=Cross && District==Style::Village ? Right-11 : Left+9;
            Breakable({Pane,CY-125,410},{Pane+Cells.GlassThickness,CY+125,555},M::Glass);
        }
        else Breakable({CX - 125, Back + 9, 410}, {CX + 125, Back + 9 + Cells.GlassThickness, 555}, M::Glass);
        Room.Frame = FTransform(FVector(CX, CY, 320));
        Room.Kind = Use == Kind::Hall ? Kind::BackRoom : Kind::Home;
        Room.Doors = {Foot + FVector(50, 0, 320), Landing - FVector(0, 0, 100)};
        if (Linked)
        {
            Room.Doors.Add({CX,Back,320});
            Room.Doors.Add({CX,Front,320});
        }
        if (Linked && (District==Style::Avenue || District==Style::Village))
        {
            // Alternate ends so the second climb has a solid floor below it.
            const FVector UpperFoot(Left+175,Back+155,320);
            Hatch(Left,Right,Back,Front,UpperFoot);
            Rim(640);
            Room.Doors.Add(UpperFoot);
            Route(L.RooftopRoutes,{{CX,CY,420},{CX,UpperFoot.Y,420},UpperFoot+FVector(55,0,100)});
            const FVector Top=UpperFoot+FVector(-100,0,420);
            Route(L.RooftopRoutes,{Top,{Top.X,CY,740},{CX,CY,740}});
        }
        else if (Use == Kind::Home)
        {
            // A pitched timber roof with a closed attic and a chimney.
            Pair({Left, Back, 620}, {Right, Front, 640}, M::Wood);
            for (double Side : {-1., 1.})
            {
                const FVector Run(Side * (W + 38), 0, -160);
                const FQuat Rotation = Run.Rotation().Quaternion();
                const FVector Center = FVector(CX, CY, 786) + Run * .5; // the eaves lie on the attic floor
                const FVector Scale = FVector(Run.Size(), 2 * D + 65, 18) / 100;
                L.FixedPieces.Add({FTransform(Rotation, Center, Scale), M::Brick});
                if (Twin) L.FixedPieces.Add({FTransform(FQuat(FVector::UpVector, PI) * Rotation, Mate(Center), Scale), M::Brick});
            }
            Pair({CX + 140, Back + 95, 640}, {CX + 215, Back + 185, 840}, M::Brick);
        }
        else Pair({Left - 20, Back - 20, 620}, {Right + 20, Front + 20, 648}, M::Concrete);
        RoomSpace(MoveTemp(Room));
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

    void Belfry(double CX, double CY);
    void City();
    void LittleTown();
    void Ramelle();
    void Turnpike();
};

void FUrbanPlan::City()
{
    District=Style::Avenue;
    Bases(Random.RandRange(-2,2)*90.);
    L.FeatureNames={TEXT("City.RoofRun"),TEXT("City.LoadingBays")};
    // The side streets meet the avenue in a T, face each other or stand one block apart.
    enum class ECorner : uint8 { Tee, Crossroads, Staggered };
    // A single side street also leaves the avenue one block before or after the middle.
    // The smallest arena has room for one only.
    int32 Junction=ERProcedural::PlanChoice(Match,5,0x43495459u);
    if(Y<3400. && (Junction==1 || Junction==2))Junction+=2;
    const ECorner Corner=Junction>=3 ? ECorner::Tee:ECorner(Junction);
    L.FeatureNames.Add(Corner==ECorner::Tee ? TEXT("City.TJunction") :
        Corner==ECorner::Crossroads ? TEXT("City.Crossroads") : TEXT("City.StaggeredJunctions"));
    const double Main=FMath::Max(1500.,X*Random.FRandRange(.55,.64));
    // Lots come in pairs so that both ends of the avenue have the same number.
    const double Lots[]={1280,1600,2050};
    const int32 Rows=2*FMath::Clamp(FMath::RoundToInt32(Hub/Lots[ERProcedural::PlanChoice(Match,3,0x4c4f5453u)]),
        2,FMath::Max(2,FMath::FloorToInt32(Hub/1255.)));
    const double Pitch=2*Hub/Rows;
    struct FArm { double Side; int32 Gap; double Offset; };
    TArray<FArm,TInlineAllocator<2>> Arms;
    const int32 Skew=Corner==ECorner::Staggered || Junction==3 ? 1 : Junction==4 ? -1 : 0;
    const double Slip=Random.RandRange(-55,55);
    const auto AddArm=[&](double Side,int32 Gap)
    {
        Arms.Add({Side,Gap,Pitch*(Gap-Rows/2)+Slip});
    };
    AddArm(1,Rows/2+Skew);
    if(Corner!=ECorner::Tee)AddArm(-1,Rows/2-Skew);
    double Arm=Y*Random.FRandRange(.225f,.285f);
    if(Skew)Arm=FMath::Min(Arm,FMath::Min(Pitch,Hub-Pitch-120)-100.);
    const auto InArm=[&](double Side,double At)
    {
        return Arms.ContainsByPredicate([&](const FArm& A){return A.Side==Side && FMath::Abs(At-A.Offset)<Arm;});
    };
    TArray<double> Cuts={-Y,-Hub+120,Hub-120,Y};
    for(const FArm& A:Arms)
        for(double End:{A.Offset-Arm,A.Offset+Arm})
            if(!Cuts.ContainsByPredicate([&](double C){return FMath::Abs(C-End)<1;}))Cuts.Add(End);
    Cuts.Sort();
    for(int32 I=0;I+1<Cuts.Num();++I)
    {
        const double A=Cuts[I],B=Cuts[I+1],At=(A+B)*.5;
        const bool Start=I==0,End=I+2==Cuts.Num();
        const double West=InArm(-1,At) ? X : Start ? Main+135 : At<0 || End ? Main : Main+65;
        const double East=InArm(1,At) ? X : End ? Main+155 : At<0 && !Start ? Main+55 : Main;
        Band(A,B,West,East);
    }

    // One bank is a row of tenements. On the other the loading halls
    // share a continuous roof walk, with a second branch into the side street.
    Twin=false;
    const double Lane=Random.RandRange(835,FMath::Clamp(FMath::RoundToInt32(Main)-620,885,1010));
    const double Shop=-Lane+Random.RandRange(-48,48);
    const auto ArmAt=[&](double Side,int32 Gap)
    {
        return Arms.ContainsByPredicate([&](const FArm& A){return A.Side==Side && A.Gap==Gap;});
    };
    // Rows whose balconies cross the avenue.
    TArray<int32,TInlineAllocator<3>> Crossings;
    switch(ERProcedural::PlanChoice(Match,Rows>=6 ? 4:3,0x42524447u))
    {
    case 0: Crossings={0,Rows/2,Rows-1};break;
    case 1: Crossings={Rows/2-1,Rows/2};break;
    case 2: Crossings={0,Rows-1};break;
    default: Crossings={1,Rows-2};break;
    }
    // At most one lot on each bank is an open square. The walks above it stand on posts.
    const auto OpenLot=[&](double Side)
    {
        TArray<int32> Free;
        for(int32 I=1;I<Rows-1;++I)
            if(!Crossings.Contains(I) && !ArmAt(Side,I) && !ArmAt(Side,I+1))Free.Add(I);
        return Free.IsEmpty() || Random.RandRange(0,3)==0 ? INDEX_NONE : Free[Random.RandRange(0,Free.Num()-1)];
    };
    const int32 EastSquare=OpenLot(1),WestSquare=OpenLot(-1);
    if(EastSquare!=INDEX_NONE || WestSquare!=INDEX_NONE)L.FeatureNames.Add(TEXT("City.OpenSquare"));
    TMap<int32,double> OuterEnds;
    double LaneEnd=0,ShopEnd=0,LaneFirst=0,LaneLast=0,ShopFirst=0,ShopLast=0;
    Path Street={{0,-Hub,100}};
    for (int32 I=0;I<Rows;++I)
    {
        const double CY=-Hub+Pitch*(I+.5);
        // Leave the junctions wide enough on both sides of the crossing.
        const auto Depth=[&](double Side)
        {
            return Pitch*.5-(ArmAt(Side,I) || ArmAt(Side,I+1) ? 258 : Random.RandRange(150,FMath::Max(210,FMath::Min(I==0 || I==Rows-1 ? 250:340,FMath::RoundToInt32(Pitch*.5)-400))));
        };
        const double D=Depth(1), ShopD=Depth(-1)-Random.RandRange(10,45);
        const bool Cross=Crossings.Contains(I);
        if(I==EastSquare)Posts(Lane,CY-Pitch*.5,CY+Pitch*.5,M::Metal);
        else
        {
            Building(Lane,CY,395,D,Kind::Hall,EUpper::Terrace,M::Concrete,false,true,Cross);
            if (I>0) SpanRoof(Lane,LaneEnd,CY-D,M::Metal,111,320,ArmAt(1,I) ? 1:0);
            else LaneFirst=CY-D+105;
            LaneEnd=CY+D; LaneLast=LaneEnd-105;
        }
        if(I==WestSquare)Posts(Shop,CY-Pitch*.5,CY+Pitch*.5,M::Metal);
        else
        {
            Building(Shop,CY,385,ShopD,Kind::Shop,EUpper::Apartment,I%2==0 ? M::Brick : M::Drywall,false,true,Cross);
            if(I>0)
                for(double Z:{320.,640.})SpanRoof(Shop,ShopEnd,CY-ShopD,M::Metal,111,Z,Z<400 && ArmAt(-1,I) ? 3:0);
            else ShopFirst=CY-ShopD+105;
            ShopEnd=CY+ShopD; ShopLast=ShopEnd-105;
            const double East=Cross ? Lane-395 : Shop+520;
            Balcony(Shop+385,East,CY);
            if(Cross)L.RooftopRoutes.Add({{Shop,CY,420},{Lane,CY,420}});
            else Single({East-10,CY-100,320},{East,CY+100,405},M::Metal);
        }
        Street.Emplace(0,CY,100);
        const bool EastArm=ArmAt(1,I+1),WestArm=ArmAt(-1,I+1);
        if(I+1<Rows && !(I+1==Rows/2 && (EastArm || WestArm)))
        {
            // Offset loading bays across the centre line. Leave both door axes clear.
            // Beside a side street the load stands against the opposite kerb.
            const double V=CY+Pitch*.5;
            const double Sign=I<Rows/2 ? 1. : -1.;
            const double U=EastArm ? -1. : WestArm ? 1. : Sign*((FMath::Min(I,Rows-2-I)%2)==0 ? 1. : -1.);
            const bool Freight=I==0 || I==Rows-2;
            const double Reach=Freight ? 90. : 330.;
            const double A=U>0 ? -95. : -Reach;
            const double B=U>0 ? Reach : 95.;
            Single({A,V-65,0},{B,V+65,195},M::Concrete);
            Single({A-5,V-70,195},{B+5,V+70,210},M::Metal);
            Reserve({A-45,V-115,0},{B+45,V+115,250});
            // Close the kerb beside the load and return the rear alleys into
            // the through-rooms. Keep each doorway clear across its full width.
            const double Axis=U>0 ? Lane : -Shop;
            const auto Fence=[&](double From,double To)
            {
                if(To<=From)return;
                const double Left=U>0 ? From : -To;
                const double Right=U>0 ? To : -From;
                Single({Left,V-18,0},{Right,V+18,198},M::Brick);
            };
            // An open square keeps its corners open too.
            const int32 Square=U>0 ? EastSquare:WestSquare;
            if(Square!=I && Square!=I+1)
            {
                Fence(330,Axis-350);
                double Edge=Axis+345;
                for(double Outer=2030;Outer+590<Main;Outer+=1170)
                {
                    Fence(Edge,Outer-360);
                    Edge=Outer+360;
                }
                Fence(Edge,Main);
            }
            Street.Emplace(-235*U,V-145,100);
            Street.Emplace(-235*U,V+145,100);
        }
        L.GroundRoutes.Add({{0,CY,100},{Lane,CY,100}});
        L.GroundRoutes.Add({{0,CY,100},{Shop,CY,100}});
        for (double Side : {-1.,1.})
        {
            const double OuterD=Side>0 ? D : ShopD;
            for (double U=2030;U+590<Main;U+=1170)
            {
                const double Axis=U*Side;
                double& End=OuterEnds.FindOrAdd(FMath::RoundToInt32(Axis));
                if(I>0 && I<Rows-1 && !ArmAt(Side,I) && !ArmAt(Side,I+1) && Vacant())
                {
                    Posts(Axis,CY-Pitch*.5,CY+Pitch*.5,M::Metal);
                    continue;
                }
                Building(Axis,CY,435,OuterD,Kind::BackRoom,EUpper::Terrace,M::Brick,false,true);
                if(I>0)SpanRoof(Axis,End,CY-OuterD,M::Metal,111,320,ArmAt(Side,I) ? 2:0);
                End=CY+OuterD;
                if(I==Rows-1)L.RooftopRoutes.Add({{Axis,Side>0 ? LaneFirst:ShopFirst,420},{Axis,Side>0 ? LaneLast:ShopLast,420}});
            }
        }
    }
    L.RooftopRoutes.Add({{Lane,LaneFirst,420},{Lane,LaneLast,420}});
    for(double Z:{420.,740.})L.RooftopRoutes.Add({{Shop,ShopFirst,Z},{Shop,ShopLast,Z}});
    // Each side street ends in a transverse service yard. A recessed garage
    // faces the crossing. Side buildings frame its forecourt.
    const double Wide=FMath::Clamp((X-Main)*.283,300.,475.);
    const double Yard=X-148-Wide;
    for(const FArm& A:Arms)
    {
        const double Side=A.Side,At=A.Offset;
        const auto Walk=[&](double From,double To)
        {
            Balcony(FMath::Min(Side*From,Side*To),FMath::Max(Side*From,Side*To),At);
        };
        OpenRight=Side<0;
        Building(Side*Yard,At,Wide,Arm-145,Kind::Hall,EUpper::Terrace,M::Brick,false,false,true);
        OpenRight=false;
        const double Axis=Side>0 ? Lane : Shop;
        double Start=FMath::Abs(Axis)+111;
        for(double U=2030;U+590<Main;U+=1170)
        {
            Walk(Start,U-111);
            Start=U+111;
        }
        Walk(Start,Yard-Wide);
        L.RooftopRoutes.Add({{Axis,At,420},{Side*Yard,At,420}});
        for (double Post : {-1.,1.})
            Single({Side*(Yard-Wide-11)-11,At+Post*230-55,0},{Side*(Yard-Wide-11)+11,At+Post*230+55,218},M::Metal);
        L.GroundRoutes.Add({{A.Gap==Rows/2 ? 0.:Side*235,At,100},{Side*(X-72),At,100}});
        for(double U=495;U<Yard-Wide-141;U+=288)
            Single({Side*(U+65.5)-65.5,At-6,0},{Side*(U+65.5)+65.5,At+6,1},M::Drywall);
    }
    L.CrossingRoutes.Add({{0,-Hub,100},{Lane,-Hub,100},{Lane,Hub,100},{0,Hub,100}});
    L.CrossingRoutes.Add({{0,-Hub,100},{Shop,-Hub,100},{Shop,Hub,100},{0,Hub,100}});
    Street.Emplace(0,Hub,100);
    L.GroundRoutes.Add(MoveTemp(Street));
    Twin=true;
    Pair({355,-Hub,0},{Lane-395,Hub,4},M::Concrete);
    for(double Along=250; Along<Hub-100; Along+=360)
        Pair({-6,-Along-80,0},{6,-Along+80,1},M::Drywall);
    if(!Skew)
        for(int32 I=0; I<5; ++I)
            Pair({28.+I*65,-100,0},{64.+I*65,100,1},M::Drywall);
    // Freight steps lead to a parked truck. Its cab faces the intersection.
    const double Truck=-Hub+Pitch;
    Pair({122,Truck-200,0},{313,Truck+305,92},M::Metal);
    Pair({105,Truck-200,92},{330,Truck+305,140},M::Metal);
    Pair({105,Truck+185,140},{330,Truck+305,230},M::Concrete);
    Pair({125,Truck+305,158},{310,Truck+310,214},M::Metal);
    for(double A : {105.,313.})
        for(double B : {Truck-160,Truck+188})
            Pair({A,B,0},{A+17,B+75,92},M::Stone);
    Breakable({120,Truck-420,0},{305,Truck-310,45},M::Wood);
    Breakable({120,Truck-310,0},{305,Truck-200,95},M::Wood);
    Reserve({80,Truck-490,0},{350,Truck+355,300});
}

void FUrbanPlan::LittleTown()
{
    District=Style::Village;
    Bases((Random.RandRange(0,1)==0 ? 1:-1)*Random.RandRange(380,640));
    L.FeatureNames={TEXT("LittleTown.Market"),TEXT("LittleTown.Gardens"),TEXT("LittleTown.RidgeWalk")};
    const double Near=FMath::Max(1620.,X*.59), Far=FMath::Max(1880.,X*.84);
    // Where the walls stand back: courts at opposite corners, an open market cross, a wide court on
    // each bank, or four courts around a narrow market. Rows run south to north, west before east.
    const double M0=Near,M1=Far,M2=X;
    const double Outlines[][5][2]={
        {{M0,M1},{M2,M1},{M0,M0},{M1,M2},{M1,M0}},
        {{M1,M0},{M0,M0},{M2,M2},{M0,M0},{M0,M1}},
        {{M0,M0},{M2,M0},{M1,M1},{M0,M2},{M0,M0}},
        {{M0,M0},{M2,M2},{M0,M0},{M2,M2},{M0,M0}}};
    const int32 Shape=ERProcedural::PlanChoice(Match,4,0x4c49544cu);
    const auto& Outline=Outlines[Shape];
    const double Limits[]={-Y,-Hub+25,-555,555,Hub-25,Y};
    for(int32 I=0;I<5;++I)Band(Limits[I],Limits[I+1],Outline[I][0],Outline[I][1]);
    const TCHAR* Shapes[]={TEXT("LittleTown.CornerCourts"),TEXT("LittleTown.MarketCross"),
        TEXT("LittleTown.OffsetCourts"),TEXT("LittleTown.FourCourts")};
    L.FeatureNames.Add(Shapes[Shape]);
    // The room between the lane houses and the wall, by bank and by end of town.
    const auto Edge=[&](double Bank,double End){return Outline[End<0 ? 1:3][Bank<0 ? 0:1];};
    const double Lane=Random.RandRange(765,850);
    const double EastLane=Lane+215;
    // A covered cross-lane links two upper markets. The house roofs to
    // the west follow the lane from the orchard to the opposite gate.
    Twin=false;
    for(double S : {-1.,1.})
    {
        const double Axis=S>0 ? EastLane : Lane;
        Building(Axis*S,0,410,395,Kind::Shop,S>0 ? EUpper::Apartment : EUpper::Terrace,M::Drywall,false,true,true);
        const double Stall=Axis-410;
        for(int32 I=0;I<10;++I)
            Single({S*Stall-(S>0 ? 168:0),-355.+I*71,255},
                {S*Stall+(S>0 ? 0:168),-284.+I*71,270},I%2==0 ? M::Metal:M::Drywall);
        for(double Post : {-322.,305.})
            Single({S*(Stall-145)-8,Post,0},{S*(Stall-145)+8,Post+16,255},M::Wood);
        Breakable({S*(Stall-58)-40,140,0},{S*(Stall-58)+40,289,90},M::Wood);
    }
    Deck({410-Lane,-110,298},{EastLane-410,110,320},M::Wood);
    for(double V : {-110.,100.})
    {
        const int32 Rail=L.FixedPieces.Num();
        Single({410-Lane,V,398},{EastLane-410,V+10,410},M::Wood);
        for(int32 K=-2;K<=2;++K)
            Single({K*146.-6,V,320},{K*146.+6,V+10,398},M::Wood);
        ERProcedural::JoinPieces(L,Rail,false);
    }
    L.RooftopRoutes.Add({{-Lane,0,420},{EastLane,0,420}});
    // Each bank is divided into house plots of its own.
    const double Plots=Hub-550;
    const auto Split=[&]
    {
        const int32 Fewest=FMath::Max(1,FMath::CeilToInt32(Plots/1750));
        return Random.RandRange(Fewest,FMath::Max(Fewest,FMath::FloorToInt32(Plots/1040)));
    };
    const int32 Banks[]={Split(),Split()};
    for(double Side : {-1.,1.})
    {
        // The garden houses line the eastern lane.
        double Prior=395;
        for(int32 I=0;I<Banks[1];++I)
        {
            const double Pitch=Plots/Banks[1];
            const double CY=Side*(550+Pitch*(I+.5));
            const double D=Pitch*.5-132;
            for(double Z:{320.,640.})
                SpanRoof(EastLane,Side>0 ? Prior : CY+D,Side>0 ? CY-D : -Prior,M::Wood,111,Z);
            Prior=FMath::Abs(CY)+D;
            const double CX=EastLane;
            Building(CX,CY,400,D,Kind::Home,EUpper::Apartment,M::Drywall,false,true);
            const double Gate=CX-570;
            const double Front=CY+D,Back=CY-D;
            Single({Gate-225,Back,0},{Gate,Back+18,135},M::Stone);
            Single({Gate-225,Back+18,0},{Gate-203,CY-94,145},M::Wood);
            Single({Gate-225,CY+94,0},{Gate-203,Front,145},M::Wood);
            Single({Gate-203,Front-18,0},{Gate+92,Front,122},M::Stone);
            FERLayoutInterior Court;
            Court.Frame=FTransform(FVector(Gate-10,CY,0));
            Court.Half={145,D-24}; Court.Kind=Kind::Court;
            Court.Doors={{Gate-215,CY,0},{CX-400,CY,0}};
            RoomSpace(MoveTemp(Court));
            for(double U=2150;U+570<Edge(1,Side);U+=1200)
                if(!Vacant())Building(U,CY,419,D-68,Kind::Home,EUpper::Apartment,M::Drywall);
        }
        // To the west the terraces run from house to house. One plot may be a square below the walk.
        Prior=395;
        const int32 Rows=Banks[0];
        const double Pitch=Plots/Rows, FarEdge=Edge(-1,Side);
        const int32 Open=Rows>1 && Random.RandRange(0,2)!=0 ? Random.RandRange(0,Rows-2):INDEX_NONE;
        const int32 Tall=Random.RandRange(0,2*Rows-1);
        int32 Arcade=Random.RandRange(0,Rows-1);
        if(Arcade==Open)Arcade=Rows-1;
        for(int32 I=0;I<Rows;++I)
        {
            const double CY=Side*(550+Pitch*(I+.5));
            const double D=Pitch*.5-132;
            for(double U=2150;U+570<FarEdge;U+=1200)
                if(!Vacant())Building(-U,CY,419,D-68,Kind::Home,EUpper::Apartment,M::Drywall);
            if(I==Open)
            {
                Posts(-Lane,CY-Pitch*.5,CY+Pitch*.5,M::Wood);
                continue;
            }
            const bool Loggia=I==Arcade && FarEdge>=FMath::Max(Lane+920,1690.);
            Building(-Lane,CY,420,D,Kind::Home,I==Tall ? EUpper::Apartment:EUpper::Terrace,M::Drywall,false,true,Loggia);
            if (Loggia)
            {
                // A shaded L-shaped arcade terminates the lane against
                // the street front. Its tiled return shelters a balcony.
                const double Start=-Lane-420, Stop=FarEdge>2720 ? -1705. : FMath::Max(-FarEdge+38,Start-1120);
                Deck({Stop,CY-172,299},{Start,CY+172,320},M::Wood);
                for(double Sign : {-1.,1.})
                {
                    const double V=CY+Sign*162;
                    Single({Stop,V-9,320},{Start,V+9,395},M::Drywall);
                    Single({Stop+48,V-13,0},{Stop+86,V+13,299},M::Stone);
                    Single({Stop+164,V-13,0},{Stop+187,V+13,299},M::Wood);
                    Single({Stop,V-12,283},{Start,V+12,299},M::Wood);
                    // The posts reach into the pitch of the roof they carry.
                    for(double Post : {Stop+38,Stop+290})
                        Single({Post-10,V-10,395},{Post+10,V+10,562+209*.46*(1-FMath::Abs(Post-Stop-179)/209)},M::Wood);
                }
                Gable({Stop+179,CY,562},209,422,false,M::Brick);
                L.RooftopRoutes.Add({{-Lane,CY,420},{Stop+146,CY,420}});
                Reserve({Stop,CY-195,0},{Start,CY+195,660});
            }
            if(Side>0) SpanRoof(-Lane,Prior,CY-D,M::Wood);
            else SpanRoof(-Lane,CY+D,-Prior,M::Wood);
            Prior=FMath::Abs(CY)+D;
        }
    }
    const double End=Hub-238;
    L.RooftopRoutes.Add({{-Lane,-End,420},{-Lane,End,420}});
    for(double Z:{420.,740.})L.RooftopRoutes.Add({{EastLane,-End,Z},{EastLane,End,Z}});
    L.CrossingRoutes.Add({{0,-Hub,100},{-Lane,-Hub,100},{-Lane,Hub,100},{0,Hub,100}});
    L.CrossingRoutes.Add({{0,-Hub,100},{-1400,-Hub,100},{-1400,Hub,100},{0,Hub,100}});
    L.GroundRoutes.Add({{0,-Hub,100},{-74,-570,100},{0,0,100},{-74,570,100},{0,Hub,100}});
    L.GroundRoutes.Add({{105-Near,0,100},{Near-105,0,100}});
    Breakable({42,-505,0},{160,-385,100},M::Wood);
}

void FUrbanPlan::Belfry(double CX, double CY)
{
    // The four ladders alternate inside each shaft. Rotate the ladders,
    // hatch openings and landing routes with the surrounding masonry.
    const auto Block=[&](double A,double B,double C,double D,double E,double F,M Mat)
    {
        Pair({CX+A,CY+B,C},{CX+D,CY+E,F},Mat);
    };
    Reserve({CX-375,CY-386,0},{CX+375,CY+386,1900});
    for(int32 I=0;I<4;++I)
    {
        const double Z=I*320., V=I%2==0 ? 145. : -145.;
        for(double A : {-280.,248.})
        {
            for(double B : {-295.,263.})
            {
                const double Start=B<0 ? -295. : 79., End=B<0 ? -79. : 295.;
                Block(A,Start,Z,A+32,End,Z+300,M::Stone);
            }
            if(I>0) Block(A,-79,Z,A+32,79,Z+97,M::Stone);
            Block(A,-79,Z+235,A+32,79,Z+300,M::Stone);
        }
        for(double B : {-295.,263.})
        {
            Block(-248,B,Z,-61,B+32,Z+300,M::Stone);
            Block(61,B,Z,248,B+32,Z+300,M::Stone);
            if(I>0) Block(-61,B,Z,61,B+32,Z+98,M::Stone);
            Block(-61,B,Z+230,61,B+32,Z+300,M::Stone);
            Block(-98,B-12,Z+232,98,B+43,Z+249,M::Drywall);
        }
        const FVector Foot(CX,CY+V,Z);
        Hatch(CX-280,CX+280,CY-295,CY+295,Foot);
        if(I==0)
        {
            PairPath(L.RoomAccessRoutes, {{CX+395,CY,100},{CX,CY,100},{CX+85,CY,100},Foot+FVector(85,0,100)});
            PairPath(L.RoomAccessRoutes, {{CX,CY-378,100},{CX,CY,100}});
        }
        else PairPath(L.RooftopRoutes, {{CX-100,CY-V,Z+100},{CX-100,CY,Z+100},{CX+85,CY,Z+100},{CX+85,CY+V,Z+100}});
        Block(-310,-319,Z+296,310,-295,Z+324,M::Drywall);
        Block(-310,295,Z+296,310,319,Z+324,M::Drywall);
        for(double A : {-304.,280.}) Block(A,-295,Z+296,A+24,295,Z+324,M::Drywall);
    }
    for(double A : {-315.,229.})for(double B : {-330.,244.})
    {
        Block(A,B,0,A+86,B+86,1270,M::Concrete);
        Block(A-14,B-14,0,A+100,B+100,132,M::Stone);
        Block(A-9,B-9,1215,A+95,B+95,1280,M::Drywall);
        Block(A,B,1280,A+86,B+86,1640,M::Stone);
        Block(A-14,B-14,1590,A+100,B+100,1640,M::Drywall);
    }
    for(double S : {-1.,1.})
    {
        Block(-230,S*273-16,1280,230,S*273+16,1350,M::Stone);
        Block(S*259-16,-245,1280,S*259+16,245,1350,M::Stone);
    }
    // Contrasting trim identifies the two towers without changing collision.
    for (double Side : {-1.,1.})
    {
        const auto Trim=[&](FVector Min,FVector Max)
        {
            Pair(Min,Max,M::Drywall);
            L.FixedPieces.Last(1).VisualOnly=true;
            L.FixedPieces.Last().VisualOnly=true;
            L.FixedPieces.Last().Material=M::Metal;
        };
        Trim({CX-324,CY+Side*349-2,1644},{CX+324,CY+Side*349+2,1674});
        Trim({CX+Side*335-2,CY-340,1644},{CX+Side*335+2,CY+340,1674});
    }
    // Open bell chamber, a suspended bell and a stepped hipped cap.
    Block(-334,-348,1640,334,348,1678,M::Drywall);
    Block(-247,-24,1600,247,24,1640,M::Metal);
    Block(-30,-30,1545,30,30,1600,M::Metal);
    Block(-52,-52,1516,52,52,1545,M::Metal);
    Block(-74,-74,1500,74,74,1516,M::Metal);
    Block(-12,-12,1479,12,12,1500,M::Metal);
    const int32 Cap=L.FixedPieces.Num();
    for(int32 I=0;I<13;++I)
    {
        const double W=306-I*15, Z=1678+I*18.;
        Block(-W,-W,Z,W,W,Z+18,M::Wood);
    }
    ERProcedural::JoinPieces(L,Cap,Twin);
    PairPath(L.RooftopRoutes, {{CX-100,CY-145,1380},{CX-100,CY,1380},{CX+145,CY,1380},{CX+145,CY+158,1380}});
    // A surviving side arch of the nave. The riverside exit runs under it.
    Block(-48,295,263,48,641,492,M::Stone);
    Block(-50,586,0,50,675,572,M::Stone);
    Block(-51,295,228,51,353,263,M::Stone);
    Block(-51,526,228,51,586,263,M::Stone);
    Block(-57,295,492,57,457,535,M::Drywall);
    Block(-59,305,535,59,398,614,M::Stone);
    PairPath(L.GroundRoutes, {{CX-183,CY+440,100},{CX+188,CY+440,100}});
}

void FUrbanPlan::Ramelle()
{
    District=Style::River;
    Bases((Random.RandRange(0,3)==0 ? 1:-1)*Random.RandRange(300,510));
    L.FeatureNames = {TEXT("Ramelle.Quays"), TEXT("Ramelle.TwinBridges"), TEXT("Ramelle.Belfry")};
    const double River = Random.RandRange(245, 320);
    constexpr double Water=-200, Bed=-300;
    L.PoolWater.Emplace(FVector(-X,-River,Bed),FVector(X,River,Water));
    const double Bridge = FMath::Clamp(X*(.24+.06*ERProcedural::PlanChoice(Match,3,0x42524447u)+Random.FRandRange(-.01f,.01f)),620.,FMath::Clamp(X-1505.,640.,1180.));
    const bool Gardens=ERProcedural::PlanChoice(Match,3,0x47415244u)==1;
    const double Narrow=FMath::Max(Bridge+608,X*(Gardens ? .78:Random.FRandRange(.46,.6)));
    // Band walks the boundary in increasing Y. Reverse the order of the
    // strips on the far bank and exchange the two street setbacks.
    // The church closes the far corner of its bank, with a nave towards the water, or stands on the
    // quay at the end of the nave. The hall and the terrace house exchange bridges.
    const int32 Church=ERProcedural::PlanChoice(Match,3,0x52414d45u);
    const bool Riverside=Church==1;
    const double HallX=ERProcedural::PlanChoice(Match,2,0x48414c4cu) ? -Bridge:Bridge, HomeX=-HallX;
    if(Riverside)L.FeatureNames.Add(TEXT("Ramelle.RiversideChurch"));
    struct FBankStrip { double A, B, West, East; };
    const FBankStrip Bank[] = {
        {-Y,-Hub+120,FMath::Max(1520.,X-486),Narrow},
        {-Hub+120,-1060,X,Narrow},
        {-1060,-538,Riverside ? X:X-152,Bridge+455}
    };
    for (const auto& Strip : Bank) Band(Strip.A,Strip.B,Strip.West,Strip.East);
    Band(-538,538,X,X);
    for (int32 I=UE_ARRAY_COUNT(Bank)-1; I>=0; --I)
        Band(-Bank[I].B,-Bank[I].A,Bank[I].East,Bank[I].West);
    // The quay face meets the street flush. Keep a clear channel between
    // the flights even at the narrowest river width.
    Pair({-X,-River-50,Bed},{X,-River,0},M::Stone);
    L.UnderpassRoute = {{-X+150,0,Bed+100},{0,0,Bed+100},{X-150,0,Bed+100}};
    L.GroundRoutes.Add(L.UnderpassRoute);
    // Close the ends against the house foundations under the covered towpath.
    Pair({X-485,-River,-30},{X,River,0},M::Brick);
    for (double Side : {-1.,1.})
        Pair({X-485,Side*(River-25)-25,Bed},{X,Side*(River-25)+25,-30},M::Stone);

    // Three stone stairs per bank. Each landing opens sideways onto the quay.
    for (double Start : {-Bridge-885,-285.,Bridge+330})
    {
        const double Lane=-River+70, End=Start+450, Exit=End+75;
        for (int32 I=0;I<15;++I)
            Pair({Start+30*I,-River,Bed},{Start+30*(I+1),-River+140,Bed+20*(I+1)},M::Stone);
        Pair({End,-River,Bed},{End+150,-River+140,0},M::Stone);
        PairPath(L.StairRoutes,{{Start-80,0,Bed+100},{Start-80,Lane,Bed+100},{Start,Lane,Bed+100},
                                {End,Lane,100},{Exit,Lane,100},{Exit,-River-105,100}});
        Reserve({Start-135,-River-165,Bed},{End+170,0,200});
    }

    // Only the channel needs a slab. The covered approaches stand on the street.
    // Everything here breaks: the deck bears on the quays, the parapets on the streets
    // at either end, and the roof stands on their posts.
    Member({Bridge-185,-River,-30},{Bridge+185,River,0},M::Brick,{false,true,FVector2D(20)});
    for (double Edge : {Bridge-185,Bridge+155})
    {
        Member({Edge,-440,0},{Edge+30,440,90},M::Brick,{false,true,FVector2D(440-River)});
        for (double V : {-365.,-110.,147.,355.})
            Member({Edge+6,V,90},{Edge+24,V+18,285},M::Wood);
        Member({Edge+2,-415,266},{Edge+29,415,290},M::Wood);
    }
    // The tie beams reach the eaves, where the two slopes rest on them.
    for (double V : {-375.,-112.,150.,352.})
        Member({Bridge-228,V,276},{Bridge+228,V+19,295},M::Wood);
    const FHold Carried{}, Laid{true};
    Gable({Bridge,0,293},235,890,false,M::Wood,&Carried);
    PairPath(L.CrossingRoutes,{{Bridge,-1010,100},{Bridge,1010,100}});
    Reserve({Bridge-230,-1050,Bed},{Bridge+230,1050,510});
    const int32 FewestRows = FMath::Max(1, FMath::CeilToInt32((Hub - 1020) / 1900));
    const int32 Rows = Random.RandRange(FewestRows, FMath::Max(FewestRows, FMath::FloorToInt32((Hub - 1020) / 1130)));
    const double Pitch = (Hub - 1020) / Rows;
    // One lot along the street is an open square. The terrace beside the bridge always stands.
    const int32 Square=Rows>1 ? ERProcedural::PlanChoice(Match,4,0x53515541u) : 0;
    const int32 HallSquare=Square==1 ? 0 : Square==2 ? Rows-1 : INDEX_NONE, HomeSquare=Square==3 ? Rows-1 : INDEX_NONE;
    if(Square)L.FeatureNames.Add(TEXT("Ramelle.OpenSquare"));
    for (int32 I = 0; I < Rows; ++I)
    {
        const double CY = -1020 - (I + .5) * Pitch;
        const double Depth = FMath::Min(Pitch * .5 - 95, 560.);
        if (I != HallSquare)
        {
            Building(HallX, CY, 420, Depth, Kind::Hall, EUpper::Apartment, M::Stone);
            Gable({HallX,CY,650},462,2*Depth+64,false,M::Wood,&Laid);
            Pair({HallX+145,CY-141,650},{HallX+215,CY-59,884},M::Brick);
        }
        if (I == HomeSquare) continue;
        Building(HomeX, CY, 415, Depth, Kind::Home, EUpper::Terrace, M::Brick, I == 0);
        if (I == 0)
        {
            const double Start = CY + Depth;
            // The balcony hangs from the house front.
            const FBox Balcony(FVector(HomeX - 415, Start, 295), FVector(HomeX - 185, -185, 320));
            Member(Balcony.Min, Balcony.Max, M::Wood, {false, true, {30, 0}});
            L.ElevatedDecks.Add(Balcony);
            L.ElevatedDecks.Add(MateBox(Balcony));
            Member({HomeX - 415, Start, 320}, {HomeX - 397, -185, 410}, M::Wood);
            Member({HomeX - 397, -203, 320}, {HomeX - 185, -185, 410}, M::Wood);
            Member({HomeX - 205, Start, 320}, {HomeX - 185, -203, 410}, M::Wood);
        }
    }
    const double TowerX=450-X, TowerY=Riverside ? FMath::Max(-1290.,-Hub+612) :
        Church==2 ? FMath::Min(-1290.,FMath::Max((-Hub-1290.+612.)*.5,-Hub+612.)) : -Hub+612;
    if(Church==2)L.FeatureNames.Add(TEXT("Ramelle.CrossingChurch"));
    Belfry(TowerX,TowerY);
    // The nave turns towards the water. A damaged arcade hides the
    // approach, with an open bay at the arch and a colonnade below.
    const double NaveStart=Riverside ? -Hub+200 : TowerY+672, NaveEnd=Riverside ? TowerY-400 : -567;
    if(NaveEnd-NaveStart>473)
    {
        const double U=TowerX+38;
        const double Run=NaveEnd-NaveStart;
        const int32 Bays=FMath::Max(1,FMath::FloorToInt32(Run/370.));
        for(double K : {U-122,U+174})
        {
            for(int32 I=0;I<=Bays;++I)
            {
                const double V=NaveStart+I*(Run-61)/Bays;
                Pair({K,V,0},{K+49,V+61,470},M::Stone);
                Pair({K-8,V-7,410},{K+57,V+68,485},M::Concrete);
            }
            Member({K,NaveStart,485},{K+49,NaveEnd,525},M::Wood,Laid);
        }
        // Low enough for both slopes to rest on the wall plates.
        Gable({U+50,(NaveStart+NaveEnd)*.5,496},244,Run+40,false,M::Wood,&Carried);
    }
    PairPath(L.GroundRoutes, {{0,-Hub,100},{TowerX+394,-Hub,100},{TowerX+394,TowerY,100}});
    // Each church opens onto a small riverside square. Keep the fountain
    // beside the arcade, clear of the arch, the steps and the roof walk.
    const double CourtX=TowerX+(Riverside ? 560:480), CourtY=-802;
    Pair({CourtX-108,CourtY-108,0},{CourtX+108,CourtY+108,31},M::Stone);
    Pair({CourtX-84,CourtY-84,31},{CourtX+84,CourtY+84,63},M::Concrete);
    Pair({CourtX-25,CourtY-25,63},{CourtX+25,CourtY+25,172},M::Stone);
    Reserve({TowerX-325,TowerY,0},{CourtX+156,-538,660});
    // A larger village may leave one whole row behind the street open: a market green across the bank.
    const int32 Green=Rows>2 ? ERProcedural::PlanChoice(Match,Rows+1,0x47524545u) : Rows;
    if(Green<Rows)L.FeatureNames.Add(TEXT("Ramelle.MarketGreen"));
    for (double Shore : {-1.,1.})
    for (double U=Bridge+1140;U+540<(Shore<0 ? X-835:Narrow);U+=1100)
        for (int32 I=0;I<Rows;++I)
        {
            if(I==Green || Vacant())continue;
            // On the narrow side the first lot backs onto the boundary: step its door away from the wall.
            const double Step=Shore>0 && I==0 ? 30. : 0.;
            const double V=1020+(I+.5)*Pitch+Step;
            const double D=FMath::Min(Pitch*.5-140,570.)-Step;
            if (I%2==0) Building(Shore*U,-V,402,D,Kind::Home,EUpper::Apartment,M::Stone);
            else Building(Shore*U,-V,410,D,Kind::Shop,EUpper::Terrace,M::Brick);
        }
    PairPath(L.GroundRoutes, {{0, -Hub, 100}, {Bridge, -Hub, 100}, {Bridge, -1010, 100}});
    PairPath(L.GroundRoutes,{{0,-Hub,100},{0,-505,100},{Bridge,-505,100}});
    Breakable({205, -715, 0}, {345, -570, 100}, M::Wood);
}

void FUrbanPlan::Turnpike()
{
    District=Style::Station;
    Bases((Random.RandRange(0,1)==0 ? 1:-1)*Random.RandRange(230,480));
    // The railway crosses a long factory block. One end opens into a
    // service court, the opposite end doglegs into the freight entrance.
    const double Bay=FMath::Max(1410.,X*.57);
    const double OfficeWing=FMath::Max(1680.,X*.79);
    // One annex apron, an apron at each end, tight wings without aprons or broad forecourts.
    enum class EApron : uint8 { Single, Paired, None, Forecourt };
    // The smallest arena has no floor to spare for a yard at both ends.
    const int32 Aprons=ERProcedural::PlanChoice(Match,4,0x5455524eu);
    const EApron Apron=Y>=2800. ? EApron(Aprons) : Aprons%2==0 ? EApron::Single : EApron::None;
    const bool Tight=Apron==EApron::None, Broad=Apron==EApron::Forecourt;
    const double Yard=Tight ? FMath::Max(Bay,1560.) : Apron==EApron::Paired ? X : X*.83;
    const double Fore=Broad ? X*.94:Bay;
    Band(-Y,-Hub+75,Broad ? X:OfficeWing,Fore);
    Band(-Hub+75,-991,OfficeWing,Yard);
    Band(-991,-360,OfficeWing,X);
    Band(-360,360,X,X);
    Band(360,991,X,OfficeWing);
    Band(991,Hub-75,Apron==EApron::Single ? Bay:Yard,Apron==EApron::Single ? X:OfficeWing);
    Band(Hub-75,Y,Fore,Broad ? X:OfficeWing);
    L.FeatureNames = {TEXT("Turnpike.Concourse"), TEXT("Turnpike.FireEscape"), TEXT("Turnpike.FreightDocks")};
    if(Broad)L.FeatureNames.Add(TEXT("Turnpike.Forecourts"));
    const bool OuterRow=2030+530<Bay, TwoAnnexes=Apron==EApron::Paired;
    // Annexes stand outside the offices at one end and outside the docks at the other.
    const double Annex=FMath::Max(1710.,Bay+75);
    // The stair climbs at the far end of the platform or nearer the middle.
    const double StairX = Random.RandRange(0,1)==0 ? X-440 : FMath::GridSnap(FMath::Lerp(FMath::Min(1450.,X-440),X-440,double(Random.FRand())),10.);
    const double Office = FMath::GridSnap(Random.FRandRange(800.,OuterRow ? 935. : FMath::Clamp((Apron==EApron::Single ? FMath::Min(OfficeWing,Annex+55):OfficeWing)-830.,935.,2100.)),10.);
    const int32 FewestRows=FMath::Max(1,FMath::CeilToInt32((Hub-370)/2000));
    const int32 Rows = Random.RandRange(FewestRows,FMath::Max(FewestRows,FMath::FloorToInt32((Hub - 370) / 1140)));
    const double Pitch = (Hub - 370) / Rows;
    const int32 FirstDock=Random.RandRange(0,Rows-1);
    const double Apart=FMath::Min(Yard,TwoAnnexes ? Annex : Apron==EApron::Single ? FMath::Max(Bay,1310.):Yard);
    const double LastCargo=FMath::Min(FMath::Min(Apart-480.,StairX-540.),OuterRow ? 1120.:1400.);
    double Previous=350;
    for (int32 I = 0; I < Rows; ++I)
    {
        const double CY = -370 - Pitch * (I + .5);
        const double D=Pitch*.5-160;
        Building(-Office,CY,485,D,Kind::Hall,EUpper::Apartment,M::Brick,false,true);
        SpanRoof(-Office,CY+D,-Previous,M::Metal);
        Previous=-CY+D;
        // A projecting cornice, panelled side wing and service arcade over
        // the street turn the office frontage back towards the station.
        Pair({-Office-510,CY-D-20,641},{-Office+508,CY+D+20,682},M::Metal);
        const double Left=-Office-485;
        Pair({Left-172,CY-D,286},{Left,CY+D,301},M::Metal);
        for(double K : {CY-D+70,CY+D-70})
            Pair({Left-168,K-12,0},{Left-143,K+12,286},M::Metal);
        for(double K=CY-D+65;K<CY+D-100;K+=168)
            if(FMath::Abs(K-CY)>240)
            {
                Pair({Left-11,K,413},{Left,K+94,550},M::Metal);
                Pair({Left-15,K+42,413},{Left-11,K+49,550},M::Concrete);
            }
        for (double U=2030;U+530<Bay;U+=1100)
        {
            if(!Vacant())Building(-U,CY,400,D,Kind::BackRoom,EUpper::Terrace,M::Concrete);
            if(!Vacant())Building(U,CY,410,D,Kind::Hall,EUpper::Terrace,M::Brick);
        }
        // Loading dock, stepped freight and a metal container with an open end.
        // Its steps face the base or the station. A goods shed takes the place of some docks.
        const double CargoX = FMath::GridSnap(Random.FRandRange(640.,FMath::Max(700.,LastCargo)),10.);
        if(I!=FirstDock && Random.RandRange(0,1)==0)
        {
            Building(FMath::Clamp(CargoX,740.,FMath::Min(Apart-540.,OuterRow ? 1080.:1400.)),CY,400,D,Kind::BackRoom,EUpper::Terrace,M::Concrete);
            continue;
        }
        const double Face=Random.RandRange(0,1)==0 ? 1. : -1.;
        const auto Along=[&](double A,double B){return FVector2D(CY+FMath::Min(Face*A,Face*B),CY+FMath::Max(Face*A,Face*B));};
        Pair({CargoX - 210, CY - 260, 0}, {CargoX + 210, CY + 260, 100}, M::Concrete);
        Pair({CargoX - 210, CY - 260, 100}, {CargoX - 190, CY + 260, 365}, M::Metal);
        Pair({CargoX + 190, CY - 260, 100}, {CargoX + 210, CY + 260, 365}, M::Metal);
        const FVector2D Shut=Along(240,260);
        Pair({CargoX - 190, Shut.X, 100}, {CargoX + 190, Shut.Y, 365}, M::Metal);
        Pair({CargoX - 210, CY - 260, 365}, {CargoX + 210, CY + 260, 385}, M::Metal);
        Breakable({CargoX + 220, CY - 205, 0}, {CargoX + 340, CY - 85, 105}, M::Wood);
        for (int32 J = 0; J < 5; ++J)
        {
            const FVector2D Tread=Along(-410+30.*J,-380+30.*J);
            Pair({CargoX - 130, Tread.X, 0}, {CargoX + 130, Tread.Y, 20. * (J + 1)}, M::Concrete);
        }
        PairPath(L.StairRoutes, {{CargoX, CY - Face*490, 100}, {CargoX, CY - Face*410, 100}, {CargoX, CY - Face*260, 200}, {CargoX, CY, 200}});
        Reserve({CargoX - 240, Along(-540,290).X, 0}, {CargoX + 360, Along(-540,290).Y, 360});
    }

    // The viaduct doubles as the station ceiling. Side doors open under the tracks.
    Deck({0, -350, 290}, {X - 245, 350, 320}, M::Concrete);
    // The doors face each other through the hall, or stand at opposite ends of it.
    const double Door=ERProcedural::PlanChoice(Match,2,0x444f4f52u) ? -400. : 0.;
    Pair({-630, -350, 0}, {Door-175, -320, 290}, M::Concrete);
    Pair({Door+175, -350, 0}, {630, -320, 290}, M::Concrete);
    Pair({Door-175, -350, 225}, {Door+175, -320, 290}, M::Concrete);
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
    Hall.Doors = {{Door, -335, 0}, {-615, 0, 0}, {615, 0, 0}};
    ERProcedural::AddInteriorPair(L, MoveTemp(Hall));
    if(Door==0)PairPath(L.CrossingRoutes, {{0, -Hub, 100}, {0, -335, 100}, {0, 335, 100}, {0, Hub, 100}});
    else PairPath(L.CrossingRoutes, {{0, -Hub, 100}, {0, -440, 100}, {Door, -440, 100}, {Door, -180, 100},
        {-Door, 180, 100}, {-Door, 440, 100}, {0, 440, 100}, {0, Hub, 100}});
    PairPath(L.GroundRoutes, {{0,-Hub,100},{-Office,-Hub,100},{-Office,0,100}});
    PairPath(L.RooftopRoutes, {{-Office,-Previous+140,420},{-Office,-245,420},{-Office,0,420}});
    // A single annex on the eastern apron gives this concourse its L plan.
    Twin=TwoAnnexes;
    const double End=X-165;
    const double Rear=Hub-255;
    const double High=FMath::Max(1135.,Rear-1180.);
    if((TwoAnnexes || Apron==EApron::Single) && End-Annex>650 && Rear-High>480)
    {
        const double U=(End+Annex)*.5,V=(TwoAnnexes ? -1:1)*(High+Rear)*.5;
        const double W=FMath::Min((End-Annex)*.5,590.);
        Building(U,V,W,(Rear-High)*.5,Kind::BackRoom,EUpper::Terrace,M::Concrete);
    }
    Twin=true;
    PairPath(L.RoomAccessRoutes, {{0, 0, 100}, {X - 115, 0, 100}});
    Flight(StairX, -350, 1, 135, M::Metal);
    Pair({-X+245,-350,320},{-Office-111,-330,405},M::Concrete);
    Pair({-Office+111,-350,320},{StairX-135,-330,405},M::Concrete);
    Pair({StairX + 135, -350, 320}, {X - 245, -330, 405}, M::Concrete);
    for (double Edge : {-260., 205.})
        Pair({StairX - 40, Edge, 0}, {StairX + 40, Edge + 55, 290}, M::Concrete);
    PairPath(L.RooftopRoutes, {{StairX, -255, 420}, {StairX, 0, 420}, {-StairX, 0, 420}, {-StairX, 255, 420}});
    // Low rails run across the viaduct. Keep the centre between them clear.
    Pair({-X + 245, -90, 320}, {X - 245, -78, 325}, M::Metal);
    Pair({180, -275, 320}, {445, -140, 425}, M::Metal);
    Pair({-600, -465, 238}, {600, -350, 258}, M::Metal);
    const double CanopyPost=Door==0 ? 295:585;
    for(double Side : {-1.,1.})
        Pair({Side*CanopyPost-15, -450, 0}, {Side*CanopyPost+15, -420, 238}, M::Metal);
    // Steel ties stop short of the walking line, and portal frames
    // span the line at alternating intervals.
    const int32 FirstTie=L.FixedPieces.Num();
    for(double U=135;U<X-375;U+=98)
        Pair({U-10,-131,320},{U+10,131,323},M::Wood);
    ERProcedural::JoinPieces(L,FirstTie,Twin);
    for(double U=541;U<X-580;U+=1270)
    {
        if(FMath::Abs(U-Office)<180 || FMath::Abs(U-StairX)<120) continue;
        for(double V : {-286.,262.}) Pair({U-12,V,320},{U+12,V+24,747},M::Metal);
        Pair({U-12,-309,747},{U+12,309,774},M::Metal);
    }
    Single({-X+270,-13,774},{X-270,-5,784},M::Metal);
    Reserve({StairX - 165, -1020, 0}, {StairX + 165, 350, 460});
}
}

bool ERProcedural::BuildUrbanDistrict(const FERProceduralConfig& Config, FERProceduralLayout& Out, const FERCellSettings& Cells)
{
    const UERMapTemplate& T = *Config.TemplateAsset;
    const FVector2D Size = T.SizingTeamSize > 0 ? T.SizingArena : FVector2D(T.ArenaSize);
    const auto Required = T.Archetype == EERMapArchetype::Ramelle ? EERTemplateSymmetry::HalfTurn : EERTemplateSymmetry::None;
    if (T.Symmetry != Required || Config.Floors != 1 || Size.ContainsNaN() ||
        Size.X > 30000 || Size.Y > 30000) return false;
    FUrbanPlan Plan(Size, Config.Seed, PlanSeed(Config), Cells);
    Plan.L.LayoutSymmetry = T.Symmetry;
    switch (T.Archetype)
    {
    case EERMapArchetype::City:
        if (Size.X < 4800 || Size.Y < 6400) return false;
        Plan.City();
        break;
    case EERMapArchetype::LittleTown:
        if (Size.X < 4300 || Size.Y < 4500) return false;
        Plan.LittleTown();
        break;
    case EERMapArchetype::Ramelle:
        if (Size.X < 4400 || Size.Y < 5400) return false;
        Plan.Ramelle();
        break;
    case EERMapArchetype::Turnpike:
        if (Size.X < 4600 || Size.Y < 4750) return false;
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
