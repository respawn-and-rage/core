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

// Centimetres. Starts stay paired. A street, a roof run and a landmark may
// occupy just one side of a district. Shared pieces opt into a half-turn.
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
        const double Base = District == Style::River ? -65. : -10.;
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
            const M Finish = Village ? M::Drywall : River ? (I%2 ? M::Stone : M::Brick) :
                Station ? M::Concrete : Facades.RandRange(0,2)==0 ? M::Drywall : M::Brick;
            const M Frame = River ? M::Wood : Village ? M::Brick : M::Metal;
            Box(U,0,Base,Span,D,H,Finish);
            Box(U,-16,H,Span,D+30, H+22, Village ? M::Brick : M::Concrete);
            Box(U,-10,0,Span,10,57,River ? M::Stone : M::Concrete);
            if (Village || River)
            {
                const double Width = FMath::Min(390.,D);
                const FVector P = Point(U+Span*.5,Width*.5,H+22);
                Gable(P, Width*.5+22, Span, End, Village ? M::Brick : M::Wood);
                if (Span>350 && I%2==0) Box(U+70,45,H+22,65,66,H+185, M::Brick);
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
        const auto Floor = [&](double U, double V, double Z1, double Z2)
        {
            L.FlatGroundQuads.Append({{-West,U,Z1},{-West,V,Z2},{East,V,Z2},{East,U,Z1}});
        };
        if (L.PoolWater.IsEmpty()) Floor(A,B,0,0);
        else
        {
            const double R = L.PoolWater[0].Max.Y;
            double Prev = A, Height = ERProcedural::RuinsGroundHeight(L,{0,A});
            for (double CutY : {-R-48,-R,-R+48,R-48,R,R+48,B})
            {
                if (CutY<=Prev || CutY>B) continue;
                const double Z = ERProcedural::RuinsGroundHeight(L,{0,CutY});
                Floor(Prev,CutY,Height,Z);
                Prev=CutY; Height=Z;
            }
        }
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

    void Gable(FVector P, double Half, double Length, bool AlongX, M Finish)
    {
        const double Rise=FMath::Min(Half*.46,188.);
        for (double Side : {-1.,1.})
        {
            const FVector Run=AlongX ? FVector(0,Side*Half,-Rise) : FVector(Side*Half,0,-Rise);
            const FVector Center=P+FVector(0,0,Rise)+Run*.5;
            const FVector Scale(Run.Size()/100.,Length/100.,.17);
            const FQuat Rotation=Run.Rotation().Quaternion();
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
            if(JunctionSides==2 || (JunctionSides==1 && Side>0))continue;
            const double Edge=U+Side*(Half-6);
            Pair({Edge-5,A,Z+77},{Edge+5,B,Z+87},Surface);
            Pair({Edge-5,A,Z+37},{Edge+5,B,Z+42},Surface);
            const int32 Count=FMath::Max(1,FMath::CeilToInt32((B-A)/235.));
            for (int32 J=0;J<=Count;++J)
            {
                const double V=A+4+(B-A-8)*J/Count;
                Pair({Edge-5,V-4,Z},{Edge+5,V+4,Z+77},Surface);
            }
        }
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
                if (Cross && (A==Left || (District==Style::Village && Use==Kind::Shop && Upper==EUpper::Terrace)) && Z==320)
                {
                    Pair({A,Back+18,Z},{A+18,CY-110,Z+85},Wall);
                    Pair({A,CY+110,Z},{A+18,Front-18,Z+85},Wall);
                }
                else Pair({A,Back+18,Z},{A+18,Front-18,Z+85},Wall);
            }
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
                    {CX - 290, Front - 100, 420}, {CX - 290, -310, 420}, {CX, -310, 420}});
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
                const FVector Center = FVector(CX, CY, 800) + Run * .5;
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
    L.FeatureNames={TEXT("City.TJunction"),TEXT("City.RoofRun"),TEXT("City.LoadingBays")};
    const double Main=FMath::Max(1500.,X*.58);
    const double Arm=Y*Random.FRandRange(.225f,.285f);
    const double Offset=Random.RandRange(-55,55);
    Band(-Y,-Hub+120,Main+135,Main);
    Band(-Hub+120,Offset-Arm,Main,Main+55);
    Band(Offset-Arm,Offset+Arm,Main,X);
    Band(Offset+Arm,Hub-120,Main+65,Main);
    Band(Hub-120,Y,Main,Main+155);

    // One bank is a row of tenements. On the other the loading halls
    // share a continuous roof walk, with a second branch into the side street.
    Twin=false;
    const int32 Rows=2*FMath::Max(1,FMath::RoundToInt32(Hub/1470));
    const double Pitch=2*Hub/Rows, Lane=Random.RandRange(835,885);
    double Previous=0,First=0,Last=0,ShopEnd=0;
    const double Shop=-Lane+Random.RandRange(-48,48);
    Path Street={{0,-Hub,100}};
    for (int32 I=0;I<Rows;++I)
    {
        const double CY=-Hub+Pitch*(I+.5);
        // Leave the central junction wide enough on both sides of the
        // crossing. Additional rows come in pairs so no hall seals the T.
        const bool Junction=I==Rows/2 || I==Rows/2-1;
        const double D=Pitch*.5-(Junction ? 258 : Random.RandRange(150,210));
        const bool Cross=I==0 || I==Rows-1 || I==Rows/2;
        Building(Lane,CY,395,D,Kind::Hall,EUpper::Terrace,M::Concrete,false,true,Cross);
        const bool AtYard=I==Rows/2;
        if (I>0) SpanRoof(Lane,Previous,CY-D,M::Metal,111,320,AtYard ? 1:0);
        else First=CY-D+105;
        Last=CY+D-105;
        const double ShopD=D-Random.RandRange(10,45);
        Building(Shop,CY,385,ShopD,Kind::Shop,EUpper::Apartment,I%2==0 ? M::Brick : M::Drywall,false,true,Cross);
        if(I>0)
            for(double Z:{320.,640.})SpanRoof(Shop,ShopEnd,CY-ShopD,M::Metal,111,Z);
        ShopEnd=CY+ShopD;
        const double East=Cross ? Lane-395 : Shop+520;
        Balcony(Shop+385,East,CY);
        if(Cross)L.RooftopRoutes.Add({{Shop,CY,420},{Lane,CY,420}});
        else Single({East-10,CY-100,320},{East,CY+100,405},M::Metal);
        Street.Emplace(0,CY,100);
        if(I+1<Rows && I+1!=Rows/2)
        {
            // Offset loading bays across the centre line. Leave both door axes clear.
            const double V=CY+Pitch*.5;
            const double Sign=I<Rows/2 ? 1. : -1.;
            const double U=Sign*((FMath::Min(I,Rows-2-I)%2)==0 ? 1. : -1.);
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
                Single({Left,V-18,0},{Right,V+18,185},M::Brick);
                Single({Left,V-18,185},{Right,V+18,198},M::Stone);
            };
            Fence(330,Axis-350);
            double Edge=Axis+345;
            for(double Outer=2030;Outer+590<Main;Outer+=1170)
            {
                Fence(Edge,Outer-360);
                Edge=Outer+360;
            }
            Fence(Edge,Main);
            Street.Emplace(-235*U,V-145,100);
            Street.Emplace(-235*U,V+145,100);
        }
        L.GroundRoutes.Add({{0,CY,100},{Lane,CY,100}});
        L.GroundRoutes.Add({{0,CY,100},{Shop,CY,100}});
        for (double Side : {-1.,1.})
            for (double U=2030;U+590<Main;U+=1170)
            {
                const double Axis=U*Side;
                Building(Axis,CY,435,D,Kind::BackRoom,EUpper::Terrace,M::Brick,false,true);
                if(I>0)SpanRoof(Axis,Previous,CY-D,M::Metal,111,320,AtYard && Side>0 ? 2:0);
                if(I==Rows-1)L.RooftopRoutes.Add({{Axis,First,420},{Axis,Last,420}});
            }
        Previous=CY+D;
    }
    L.RooftopRoutes.Add({{Lane,First,420},{Lane,Last,420}});
    for(double Z:{420.,740.})L.RooftopRoutes.Add({{Shop,First,Z},{Shop,Last,Z}});
    // A transverse service yard, only on the east. A recessed garage at
    // the end faces the crossing. Side buildings frame its forecourt.
    const double Wide=FMath::Clamp((X-Main)*.283,300.,475.);
    const double Yard=X-148-Wide;
    Building(Yard,Offset,Wide,Arm-145,Kind::Hall,EUpper::Terrace,M::Brick,false,false,true);
    double Start=Lane+111;
    for(double U=2030;U+590<Main;U+=1170)
    {
        Balcony(Start,U-111,Offset);
        Start=U+111;
    }
    Balcony(Start,Yard-Wide,Offset);
    L.RooftopRoutes.Add({{Lane,Offset,420},{Yard,Offset,420}});
    for (double Side : {-1.,1.})
        Single({Yard-Wide-22,Offset+Side*230-55,0},{Yard-Wide,Offset+Side*230+55,218},M::Metal);
    L.GroundRoutes.Add({{0,Offset,100},{X-72,Offset,100}});
    for(double U=495;U<Yard-Wide-141;U+=288)
        Single({U,Offset-6,0},{U+131,Offset+6,1},M::Drywall);
    L.CrossingRoutes.Add({{0,-Hub,100},{Lane,-Hub,100},{Lane,Hub,100},{0,Hub,100}});
    L.CrossingRoutes.Add({{0,-Hub,100},{Shop,-Hub,100},{Shop,Hub,100},{0,Hub,100}});
    Street.Emplace(0,Hub,100);
    L.GroundRoutes.Add(MoveTemp(Street));
    Twin=true;
    Pair({355,-Hub,0},{Lane-395,Hub,4},M::Concrete);
    for(double Along=250; Along<Hub-100; Along+=360)
        Pair({-6,-Along-80,0},{6,-Along+80,1},M::Drywall);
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
    Bases(Random.RandRange(420,640));
    L.FeatureNames={TEXT("LittleTown.Market"),TEXT("LittleTown.Gardens"),TEXT("LittleTown.RidgeWalk")};
    const double Near=FMath::Max(1560.,X*.59), Far=FMath::Max(1880.,X*.84);
    Band(-Y,-Hub+25,Near,Far);
    Band(-Hub+25,-555,X,Far);
    Band(-555,555,Near,Near);
    Band(555,Hub-25,Far,X);
    Band(Hub-25,Y,Far,Near);
    const double Lane=Random.RandRange(765,850);
    const double EastLane=Lane+215;
    // A covered cross-lane links two upper markets. The house roofs to
    // the west follow the lane from the orchard to the opposite gate.
    Twin=false;
    for(double S : {-1.,1.})
    {
        const double Axis=S>0 ? EastLane : Lane;
        Building(Axis*S,0,410,395,Kind::Shop,S>0 ? EUpper::Apartment : EUpper::Terrace,M::Drywall,false,true,true);
        const double Edge=Axis-410;
        for(int32 I=0;I<10;++I)
            Single({S*Edge-(S>0 ? 168:0),-355.+I*71,255},
                {S*Edge+(S>0 ? 0:168),-284.+I*71,270},I%2==0 ? M::Brick:M::Drywall);
        for(double Post : {-322.,305.})
            Single({S*(Edge-145)-8,Post,0},{S*(Edge-145)+8,Post+16,255},M::Wood);
        Breakable({S*(Edge-58)-40,140,0},{S*(Edge-58)+40,289,90},M::Wood);
    }
    Deck({410-Lane,-110,298},{EastLane-410,110,320},M::Wood);
    for(double V : {-110.,100.})
    {
        Single({410-Lane,V,398},{EastLane-410,V+10,410},M::Wood);
        for(int32 K=-2;K<=2;++K)
            Single({K*146.-6,V,320},{K*146.+6,V+10,398},M::Wood);
    }
    L.RooftopRoutes.Add({{-Lane,0,420},{EastLane,0,420}});
    const int32 Rows=FMath::Max(1,FMath::FloorToInt32((Hub-550)/1110));
    const double Pitch=(Hub-550)/Rows;
    for(double Side : {-1.,1.})
    {
        double Prior=395;
        for(int32 I=0;I<Rows;++I)
        {
            const double CY=Side*(550+Pitch*(I+.5));
            const double D=Pitch*.5-132;
            const double FarEdge=Side<0 ? X : Far;
            const bool Loggia=I==0 && FarEdge>=Lane+920;
            Building(-Lane,CY,420,D,Kind::Home,EUpper::Terrace,M::Drywall,false,true,Loggia);
            if (Loggia)
            {
                // A shaded L-shaped arcade terminates the lane against
                // the street front. Its tiled return shelters a balcony.
                const double Start=-Lane-420, Stop=Far>2680 ? -1705. : FMath::Max(-FarEdge+38,Start-1120);
                Deck({Stop,CY-172,299},{Start,CY+172,320},M::Wood);
                for(double Sign : {-1.,1.})
                {
                    const double V=CY+Sign*162;
                    Single({Stop,V-9,320},{Start,V+9,395},M::Drywall);
                    Single({Stop+48,V-13,0},{Stop+86,V+13,299},M::Stone);
                    Single({Stop+164,V-13,0},{Stop+187,V+13,299},M::Wood);
                    Single({Stop,V-12,283},{Start,V+12,299},M::Wood);
                    for(double Post : {Stop+38,Stop+290})
                        Single({Post-10,V-10,395},{Post+10,V+10,562},M::Wood);
                }
                Gable({Stop+179,CY,562},209,422,false,M::Brick);
                L.RooftopRoutes.Add({{-Lane,CY,420},{Stop+146,CY,420}});
                Reserve({Stop,CY-195,0},{Start,CY+195,660});
            }
            if(Side>0) SpanRoof(-Lane,Prior,CY-D,M::Wood);
            else SpanRoof(-Lane,CY+D,-Prior,M::Wood);
            for(double Z:{320.,640.})
                SpanRoof(EastLane,Side>0 ? Prior : CY+D,Side>0 ? CY-D : -Prior,M::Wood,111,Z);
            Prior=FMath::Abs(CY)+D;
            // The eastern upper walk follows the garden houses.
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
            for(double U=2150;U+570<Far;U+=1200)
                for(double Sign : {-1.,1.})
                    Building(Sign*U,CY,419,D-68,Kind::Home,EUpper::Apartment,M::Drywall);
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
            L.FixedPieces.Last().Material=M::Brick;
        };
        Trim({CX-324,CY+Side*349-2,1644},{CX+324,CY+Side*349+2,1674});
        Trim({CX+Side*335-2,CY-340,1644},{CX+Side*335+2,CY+340,1674});
    }
    // Open bell chamber, a suspended bell and a stepped hipped cap.
    Block(-334,-348,1640,334,348,1678,M::Drywall);
    Block(-247,-24,1600,247,24,1640,M::Wood);
    Block(-30,-30,1545,30,30,1600,M::Metal);
    Block(-52,-52,1516,52,52,1545,M::Metal);
    Block(-74,-74,1500,74,74,1516,M::Metal);
    Block(-12,-12,1479,12,12,1500,M::Metal);
    for(int32 I=0;I<13;++I)
    {
        const double W=306-I*15, Z=1678+I*18.;
        Block(-W,-W,Z,W,W,Z+18,M::Wood);
    }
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
    Bases(-Random.RandRange(330,510));
    L.FeatureNames = {TEXT("Ramelle.Quays"), TEXT("Ramelle.TwinBridges"), TEXT("Ramelle.Belfry")};
    const double River = Random.RandRange(245, 320);
    L.PoolWater.Emplace(FVector(-X, -River, -48), FVector(X, River, -24));
    // The same shallow banks as Ruins. Both ends of the lower passage can be waded out.
    const TArray<double> Cuts{-Y, -River - 48, -River, -River + 48, River - 48, River, River + 48, Y};
    const double Bridge = FMath::Clamp(X*Random.FRandRange(.255f,.295f),620.,1120.);
    const double Narrow=FMath::Max(Bridge+608,X*.49);
    // Band walks the boundary in increasing Y. Reverse the order of the
    // strips on the far bank and exchange the two street setbacks.
    struct FBankStrip { double A, B, West, East; };
    const FBankStrip Bank[] = {
        {-Y,-Hub+120,FMath::Max(1520.,X-486),Narrow},
        {-Hub+120,-1060,X,Narrow},
        {-1060,-538,X-152,Bridge+455}
    };
    for (const auto& Strip : Bank) Band(Strip.A,Strip.B,Strip.West,Strip.East);
    Band(-538,538,X,X);
    for (int32 I=UE_ARRAY_COUNT(Bank)-1; I>=0; --I)
        Band(-Bank[I].B,-Bank[I].A,Bank[I].East,Bank[I].West);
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
    // The covered ends face opposite quays. Leave both terrace entrances open.
    for (double U : {Bridge-174,Bridge+156})
        for (double V : {-365.,-110.,147.})
            Pair({U,V,410},{U+18,V+18,605},M::Wood);
    for(double U : {Bridge-184,Bridge+157})
        Pair({U,-415,586},{U+27,235,610},M::Wood);
    for(double V : {-375.,-112.,150.})
        Pair({Bridge-187,V,596},{Bridge+184,V+19,615},M::Wood);
    Gable({Bridge,-90,613},235,705,false,M::Wood);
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
        Building(Bridge, CY, 420, Depth, Kind::Hall, EUpper::Apartment, M::Stone);
        Gable({Bridge,CY,650},462,2*Depth+64,false,M::Wood);
        Pair({Bridge+145,CY-141,650},{Bridge+215,CY-59,884},M::Brick);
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
    const double TowerX=450-X, TowerY=-Hub+612;
    Belfry(TowerX,TowerY);
    // The nave turns towards the water. A damaged arcade hides the
    // approach, with an open bay at the arch and a colonnade below.
    const double NaveStart=TowerY+672;
    if(NaveStart<-1040)
    {
        const double U=TowerX+38;
        const double Run=-567-NaveStart;
        const int32 Bays=FMath::Max(1,FMath::FloorToInt32(Run/370.));
        for(double K : {U-122,U+174})
        {
            for(int32 I=0;I<=Bays;++I)
            {
                const double V=NaveStart+I*(Run-61)/Bays;
                Pair({K,V,0},{K+49,V+61,470},M::Stone);
                Pair({K-8,V-7,410},{K+57,V+68,485},M::Concrete);
            }
            Pair({K,NaveStart,485},{K+49,-567,525},M::Wood);
        }
        Gable({U+50,(NaveStart-567)*.5,524},244,Run+40,false,M::Wood);
    }
    PairPath(L.GroundRoutes, {{0,-Hub,100},{TowerX+394,-Hub,100},{TowerX+394,TowerY,100}});
    // Each church opens onto a small riverside square. Keep the fountain
    // beside the arcade, clear of the arch, the steps and the roof walk.
    const double CourtX=TowerX+480, CourtY=-802;
    Pair({CourtX-108,CourtY-108,0},{CourtX+108,CourtY+108,31},M::Stone);
    Pair({CourtX-84,CourtY-84,31},{CourtX+84,CourtY+84,63},M::Concrete);
    Pair({CourtX-25,CourtY-25,63},{CourtX+25,CourtY+25,172},M::Stone);
    Reserve({TowerX-325,TowerY,0},{CourtX+156,-538,660});
    for (double U=Bridge+1140;U+540<X-835;U+=1100)
        for (int32 I=0;I<Rows;++I)
        {
            const double V=1020+(I+.5)*Pitch;
            const double D=FMath::Min(Pitch*.5-140,570.);
            if (I%2==0) Building(-U,-V,402,D,Kind::Home,EUpper::Apartment,M::Stone);
            else Building(-U,-V,410,D,Kind::Shop,EUpper::Terrace,M::Brick);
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
    District=Style::Station;
    Bases(Random.RandRange(230,480));
    // The railway crosses a long factory block. One end opens into a
    // service court, the opposite end doglegs into the freight entrance.
    const double Bay=FMath::Max(1410.,X*.57);
    const double OfficeWing=FMath::Max(1680.,X*.79);
    Band(-Y,-Hub+75,OfficeWing,Bay);
    Band(-Hub+75,-991,OfficeWing,X*.83);
    Band(-991,-360,OfficeWing,X);
    Band(-360,360,X,X);
    Band(360,991,X,OfficeWing);
    Band(991,Hub-75,Bay,X);
    Band(Hub-75,Y,Bay,OfficeWing);
    L.FeatureNames = {TEXT("Turnpike.Concourse"), TEXT("Turnpike.FireEscape"), TEXT("Turnpike.FreightDocks")};
    const double StairX = X - 440;
    const double Office = Random.RandRange(800, 935);
    const int32 Rows = FMath::Max(1, FMath::FloorToInt32((Hub - 370) / 1460));
    const double Pitch = (Hub - 370) / Rows;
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
            Building(-U,CY,400,D,Kind::BackRoom,EUpper::Terrace,M::Concrete);
            Building(U,CY,410,D,Kind::Hall,EUpper::Terrace,M::Brick);
        }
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
    PairPath(L.GroundRoutes, {{0,-Hub,100},{-Office,-Hub,100},{-Office,0,100}});
    PairPath(L.RooftopRoutes, {{-Office,-Previous+140,420},{-Office,-245,420},{-Office,0,420}});
    // A single annex on the eastern apron gives this concourse its L plan.
    Twin=false;
    const double Annex=FMath::Max(1710.,Bay+75);
    const double End=X-165;
    const double Rear=Hub-255;
    const double High=FMath::Max(1135.,Rear-1180.);
    if(End-Annex>650 && Rear-High>480)
    {
        const double U=(End+Annex)*.5,V=(High+Rear)*.5;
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
    Pair({-310, -450, 0}, {-280, -420, 238}, M::Metal);
    Pair({280, -450, 0}, {310, -420, 238}, M::Metal);
    // Steel ties stop short of the walking line, and portal frames
    // span the line at alternating intervals.
    for(double U=135;U<X-375;U+=98)
        Pair({U-10,-131,320},{U+10,131,323},M::Wood);
    for(double U=541;U<X-580;U+=1270)
    {
        if(FMath::Abs(U-Office)<180) continue;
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
    FUrbanPlan Plan(Size, Config.Seed, Cells);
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
