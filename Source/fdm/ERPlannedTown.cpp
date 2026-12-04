#include "ERProceduralMap.h"
#include "ERLayoutSolids.h"
#include "ERTacticalPlan.h"
#include "ERPlanArchive.h"
#include "Algo/Reverse.h"

// The Planned family, shared by every template but the legacy assembly, each with its own theme and
// a district style (FPlannedStyle). The tactical plan is routed on its grid, every ground edge and
// node is carved out of an otherwise solid district, and what stays is fixed mass. The intact
// ground plan therefore walks exactly the planned graph: breaches are timber walls across their
// passage, raised rooms sit on the block between two lanes with a ladder up from each. Shops open
// off the ways into the blocks: dead ends with one door, so they add floor and places to hold
// but no way through, and the budget is met at a compact pitch. A slot deeper than a shop keeps an
// open yard behind it, entered through the shop, so large districts fill their blocks too.
namespace
{
struct FRect{FVector2D Min,Max;};
constexpr double BaseMargin=900,BaseCourtHalf=650,RoomHalf=300;
// Shop slot sizes.
constexpr double ShopMinLen=400,ShopMinDepth=400,ShopMaxDepth=1000,YardMaxDepth=3000,ShopSlot=900;
// Alcoves that open a thin block off a way (BlockShops).
constexpr double AlcoveMinLen=100,AlcoveMinDepth=50;
// Fields: outcrop side, the rock ring kept around a base court, and the outcrop lattices from the
// sparsest: a small arena that holds too much ground at its smallest pitch takes a denser one. The
// sparsest is still 5.5 m: a field with fewer fins lets the middle see into the base courts.
constexpr double FieldRockSide=340,FieldRings[]={400,800,1200,1600},FieldLattices[]={550,450,380,320,280};
// Fields: the outline is an ellipse through the envelope, or a squarer superellipse when a small
// arena cannot hold the budget inside an ellipse, FieldEdge clear of the open ground and at most
// FieldOutlineAspect long, drawn in FieldSteps rock steps per
// quarter; fins and the screen before a base court are FieldScreen thick, and crouch rocks stand
// FieldLowRock high.
constexpr double FieldOutlinePowers[]={2,3,5,12},FieldEdge=150,FieldOutlineAspect=1.25,FieldDepthMost=1.2,FieldRowStretch=1.4,FieldScreen=80;constexpr int32 FieldSteps=12;constexpr float FieldLowRock=130;

// How a district stands around its plan, after the reference radar family its template belongs to
// (scripts/maplab families). Corridors: ways carved out of solid blocks two or three storeys high.
// Yards: narrower ways kept apart by a fence-high wall, every block opened from the ways round it
// into shops, the yards behind them and alcoves (BlockShops), so the ground reads as broad floor
// with buildings standing in it and only the outline stays solid. Open: no buildings; one round
// field of ground inside a rock outline, sized to the budget, with the bases near its ends; the
// blocks between the plan's ways hold crouch rocks and thin tall fins, so the ways are lanes of
// cover rather than walled passages and the ground reads as open floor. A ring of rock round the
// sides and back of each base court joins the outline, and a thin screen closes its front. Yards
// and Open keep the envelope tight to the outermost ways, so the district has a compact outline
// instead of shops reaching outward.
enum class EPlannedStyle : uint8 { Corridors, Yards, Open };
struct FPlannedStyle
{
    EPlannedStyle Kind=EPlannedStyle::Corridors;
    // Solid ground kept between parts of the plan that share no node or edge, and to the envelope.
    double MassMin=400;
    // Solid kept from a shop to any other way and between neighbouring shops.
    double WayGap=100,ShopGap=40;
    // Street and alley widths over the kit's.
    float WayScale=1;
    bool Shops=true;
    // Every closed block that a way fronts and the envelope does not reach becomes a shop, with a
    // yard behind when deep, so the district holds no walled-in mass (BlockShops).
    bool FillBlocks=false;
    // Mass that fronts no shop: two or three storeys, or MassHeight when it is set and the run is no
    // wider than ThinMass (any width when ThinMass is zero); wider runs then stand one or two storeys.
    float MassHeight=0,ThinMass=0;
    bool TightEnvelope=false;
    // One round field (FieldRocks): the ground inside the outline counts but the rocks.
    bool Fields=false;
    EERBlockMaterial Mass=EERBlockMaterial::Brick,Envelope=EERBlockMaterial::Brick;
};
FPlannedStyle StyleFor(EERMapArchetype Archetype)
{
    FPlannedStyle S;
    if(Archetype==EERMapArchetype::CentralBuilding || Archetype==EERMapArchetype::Village || Archetype==EERMapArchetype::FireTraining)
    {S.Kind=EPlannedStyle::Yards;S.MassMin=60;S.WayGap=30;S.ShopGap=30;S.MassHeight=300;S.ThinMass=100;S.TightEnvelope=true;S.FillBlocks=true;S.WayScale=.75f;}
    else if(Archetype==EERMapArchetype::Rocky)
    {S.Kind=EPlannedStyle::Open;S.MassMin=150;S.Shops=false;S.Fields=true;S.MassHeight=450;S.TightEnvelope=true;S.Mass=S.Envelope=EERBlockMaterial::Stone;}
    return S;
}

// Exact XY area of a union of rectangles, by vertical slabs.
double UnionArea(const TArray<FRect>& Rects)
{
    TArray<double> Xs;for(const auto& R:Rects){Xs.Add(R.Min.X);Xs.Add(R.Max.X);}
    Xs.Sort();double Area=0;
    for(int32 I=1;I<Xs.Num();++I)
    {
        const double X0=Xs[I-1],X1=Xs[I];if(X1-X0<=0)continue;
        const double Mid=(X0+X1)*.5;TArray<FVector2D> Spans;
        for(const auto& R:Rects)if(R.Min.X<Mid && R.Max.X>Mid)Spans.Emplace(R.Min.Y,R.Max.Y);
        Spans.Sort([](const FVector2D& A,const FVector2D& B){return A.X<B.X;});
        double Covered=0,Start=0,End=0;bool Open=false;
        for(const auto& S:Spans)
        {
            if(!Open){Start=S.X;End=S.Y;Open=true;continue;}
            if(S.X>End){Covered+=End-Start;Start=S.X;End=S.Y;}
            else End=FMath::Max(End,S.Y);
        }
        if(Open)Covered+=End-Start;
        Area+=Covered*(X1-X0);
    }
    return Area;
}

struct FPlannedGrid
{
    const FERTacticalPlan& Plan;const FERPlanEmbedding& Routes;const FPlannedStyle& Style;
    float Street,Alley,Covered;
    double PX=1000,PY=1000;
    // Junction squares as a share of the smaller pitch. Raised when the budget would push the
    // arena past its cap: the extra ground goes to open squares, not to a wider district.
    float Square=.22f;
    // Grid lines from -CMax to CMax and -RMax to RMax, placed by Fit.
    int32 CMax=1,RMax=1;TArray<double> ColX,RowY;
    FVector2D At(FIntPoint P) const { return FVector2D(ColX[P.X+CMax],RowY[P.Y+RMax]); }
    FVector2D At(const FERPlanNode& N) const { return At(FIntPoint(N.Col,N.Row)); }
    float Width(EERPlanEdgeKind Kind) const { return Kind==EERPlanEdgeKind::Street ? Street:(Kind==EERPlanEdgeKind::Covered ? Covered:Alley); }
    float MidHalf() const { return Street*.75f; }
    // A plaza is the widest open square: a fought-over site with room for cover.
    float PlazaHalf() const { return Street*.9f; }
    // Half the side of a node's open square: its widest ground edge, a court for the middle.
    // Junctions open into small squares that grow with the blocks; a choke stays as narrow as its way.
    float NodeHalf(int32 Node) const
    {
        const auto& N=Plan.Nodes[Node];
        if(N.Role==EERPlanRole::Mid)return FMath::Max(MidHalf(),float(FMath::Min(PX,PY)*(Square+.10f)));
        if(N.Role==EERPlanRole::Plaza)return FMath::Max(PlazaHalf(),float(FMath::Min(PX,PY)*(Square+.16f)));
        float Half=Alley*.5f;
        for(const auto& E:Plan.Edges)if((E.A==Node || E.B==Node) && Plan.OnGround(E))Half=FMath::Max(Half,Width(E.Kind)*.5f);
        if(N.Role!=EERPlanRole::Choke)Half=FMath::Max(Half,float(FMath::Min(PX,PY)*Square));
        return Half;
    }
    FRect RoomFloor(int32 Node,int32 West,int32 East) const
    {
        const double X0=At(Plan.Nodes[West]).X+NodeHalf(West),X1=At(Plan.Nodes[East]).X-NodeHalf(East),Y=At(Plan.Nodes[Node]).Y;
        return {FVector2D(X0,Y-RoomHalf),FVector2D(X1,Y+RoomHalf)};
    }
    double HalfX() const { return ColX.Last()+(Style.TightEnvelope ? Street*.5+Style.MassMin:FMath::Max(PX*.5,Street*.5+Style.MassMin)); }
    double HalfY() const { return RowY.Last()+BaseMargin; }
    // Places the grid lines: neighbouring lines are PX (PY) apart, and a gap widens only where two
    // parts of the ground that share no plan node or edge would come closer than Style.MassMin. Blocks
    // therefore differ in size as the plan needs, as on the reference radars, instead of every
    // block taking the size of the most crowded one. Mate gaps stay equal, so the half-turn holds.
    // False when two unrelated parts share a grid cell, which no pitch can separate.
    bool Fit()
    {
        CMax=1;RMax=1;for(const auto& N:Plan.Nodes){CMax=FMath::Max(CMax,FMath::Abs(N.Col));RMax=FMath::Max(RMax,FMath::Abs(N.Row));}
        struct FPart{FIntPoint Min,Max;FVector2D Lo,Hi;TArray<int32,TInlineAllocator<4>> Owners;};
        TArray<FPart> Parts;
        for(int32 I=0;I<Plan.Nodes.Num();++I)
        {
            const auto& N=Plan.Nodes[I];if(N.Level!=EERPlanLevel::Ground)continue;
            FPart P{FIntPoint(N.Col,N.Row),FIntPoint(N.Col,N.Row),FVector2D(NodeHalf(I)),FVector2D(NodeHalf(I)),{I}};
            if(N.Role==EERPlanRole::Base)
            {
                const double Near=BaseMargin,Far=Street*.5;
                P.Lo=FVector2D(BaseCourtHalf,N.Team==0 ? Near:Far);P.Hi=FVector2D(BaseCourtHalf,N.Team==0 ? Far:Near);
            }
            Parts.Add(P);
        }
        for(int32 I=0;I<Plan.Edges.Num();++I)
        {
            const auto& Path=Routes.Routes[I];const double H=Width(Plan.Edges[I].Kind)*.5;
            for(int32 J=1;J<Path.Num();++J)
            {
                FPart P{FIntPoint(FMath::Min(Path[J-1].X,Path[J].X),FMath::Min(Path[J-1].Y,Path[J].Y)),
                    FIntPoint(FMath::Max(Path[J-1].X,Path[J].X),FMath::Max(Path[J-1].Y,Path[J].Y)),FVector2D(H),FVector2D(H),{-1-I}};
                for(const FIntPoint& Q:{Path[J-1],Path[J]}){const int32 N=Plan.Find(Q.X,Q.Y);if(N!=INDEX_NONE)P.Owners.Add(N);}
                Parts.Add(P);
            }
        }
        // Pairs that share no node or edge and lie within three grid steps on some axis: farther
        // parts are kept apart by the gaps between them.
        TArray<FIntPoint> Pairs;
        for(int32 A=0;A<Parts.Num();++A)for(int32 B=A+1;B<Parts.Num();++B)
        {
            const FPart& P=Parts[A];const FPart& Q=Parts[B];
            if(P.Owners.ContainsByPredicate([&](int32 O){return Q.Owners.Contains(O);}))continue;
            const int32 StepsX=FMath::Max3(0,Q.Min.X-P.Max.X,P.Min.X-Q.Max.X),StepsY=FMath::Max3(0,Q.Min.Y-P.Max.Y,P.Min.Y-Q.Max.Y);
            if(FMath::Max(StepsX,StepsY)<=3)Pairs.Emplace(A,B);
        }
        TArray<double> GX,GY;GX.Init(PX,2*CMax);GY.Init(PY,2*RMax);
        auto Place=[](const TArray<double>& Gaps,int32 Half,TArray<double>& Lines)
        {
            Lines.SetNum(Gaps.Num()+1);Lines[0]=0;
            for(int32 K=0;K<Gaps.Num();++K)Lines[K+1]=Lines[K]+Gaps[K];
            const double Centre=Lines[Half];for(double& L:Lines)L-=Centre;
        };
        for(int32 Pass=0;Pass<64;++Pass)
        {
            Place(GX,CMax,ColX);Place(GY,RMax,RowY);bool Changed=false;
            for(const FIntPoint& Pair:Pairs)
            {
                const FPart& P=Parts[Pair.X];const FPart& Q=Parts[Pair.Y];
                // Clearance along one axis, or nothing when the two overlap on it in grid steps.
                auto Clear=[](int32 P0,int32 P1,double PLo,double PHi,int32 Q0,int32 Q1,double QLo,double QHi,const TArray<double>& Lines,int32 Half,FIntPoint& Span)->TOptional<double>
                {
                    if(P1<Q0){Span={P1+Half,Q0+Half};return TOptional<double>(Lines[Q0+Half]-Lines[P1+Half]-PHi-QLo);}
                    if(Q1<P0){Span={Q1+Half,P0+Half};return TOptional<double>(Lines[P0+Half]-Lines[Q1+Half]-QHi-PLo);}
                    return TOptional<double>();
                };
                FIntPoint SX,SY;
                const TOptional<double> CX=Clear(P.Min.X,P.Max.X,P.Lo.X,P.Hi.X,Q.Min.X,Q.Max.X,Q.Lo.X,Q.Hi.X,ColX,CMax,SX);
                const TOptional<double> CY=Clear(P.Min.Y,P.Max.Y,P.Lo.Y,P.Hi.Y,Q.Min.Y,Q.Max.Y,Q.Lo.Y,Q.Hi.Y,RowY,RMax,SY);
                const double MassMin=Style.MassMin;
                if((CX && *CX>=MassMin-1) || (CY && *CY>=MassMin-1))continue;
                if(!CX && !CY)return false;
                // Widen the axis that needs less, spread over the gaps between the two, and its mates.
                const double DX=CX ? MassMin-*CX:1e18,DY=CY ? MassMin-*CY:1e18;
                TArray<double>& Gaps=DX<=DY ? GX:GY;const FIntPoint Span=DX<=DY ? SX:SY;const double Add=FMath::Min(DX,DY)/(Span.Y-Span.X);
                for(int32 K=Span.X;K<Span.Y;++K){Gaps[K]+=Add;Gaps[Gaps.Num()-1-K]=Gaps[K]=FMath::Max(Gaps[K],Gaps[Gaps.Num()-1-K]);}
                Place(GX,CMax,ColX);Place(GY,RMax,RowY);Changed=true;
            }
            if(!Changed)return true;
        }
        return true;
    }
    FRect Base(int32 Team) const
    {
        const FVector2D B=At(Plan.Nodes[Plan.Base(Team)]);const double Side=Team==0 ? -1:1;
        const double Near=B.Y+Side*BaseMargin,Far=B.Y-Side*Street*.5;
        return {FVector2D(B.X-BaseCourtHalf,FMath::Min(Near,Far)),FVector2D(B.X+BaseCourtHalf,FMath::Max(Near,Far))};
    }
    // Ground ways that front shops: streets, alleys and covered passages, base exits past the court.
    bool Fronted(int32 Edge) const
    {
        const auto& E=Plan.Edges[Edge];
        return E.Kind==EERPlanEdgeKind::Street || E.Kind==EERPlanEdgeKind::Alley || E.Kind==EERPlanEdgeKind::Covered;
    }
    // Everything a player can stand on at ground level, both halves. Shared marks the rects of ways
    // that front shops of their own, so a block between two of them is split between both.
    TArray<FRect> Open(TArray<bool>* Shared=nullptr) const
    {
        TArray<FRect> Out;
        for(int32 I=0;I<Plan.Nodes.Num();++I)
        {
            const auto& N=Plan.Nodes[I];if(N.Level!=EERPlanLevel::Ground)continue;
            if(N.Role==EERPlanRole::Base){Out.Add(Base(N.Team));if(Shared)Shared->Add(false);continue;}
            const double H=NodeHalf(I);const FVector2D C=At(N);
            Out.Add({C-FVector2D(H),C+FVector2D(H)});
            if(Shared)Shared->Add(false);
        }
        for(int32 I=0;I<Plan.Edges.Num();++I)
        {
            const auto& Path=Routes.Routes[I];const double H=Width(Plan.Edges[I].Kind)*.5;
            for(int32 J=1;J<Path.Num();++J)
            {
                const FVector2D A=At(Path[J-1]),B=At(Path[J]);
                Out.Add({FVector2D(FMath::Min(A.X,B.X),FMath::Min(A.Y,B.Y))-FVector2D(H),FVector2D(FMath::Max(A.X,B.X),FMath::Max(A.Y,B.Y))+FVector2D(H)});
                if(Shared)Shared->Add(Fronted(I));
            }
        }
        return Out;
    }
};

FRect Turned(const FRect& R){return {-R.Max,-R.Min};}

// A shop in the lower half, entered from one street; the half-turn gives its mate.
struct FShop
{
    FRect Floor;
    bool AlongX=true; // The street runs along X.
    int32 Side=1;     // From the street into the shop, on the other axis.
    double Centre=0,Front=0; // Street centre line and shop face, on the other axis.
    bool Yard=false;         // The floor past ShopMaxDepth is a yard open to the sky, behind the shop.
    bool Alcove=false;       // No shop: open ground off the street, part of the way.
    double Back() const { return Front+Side*(Yard ? ShopMaxDepth:Depth()); } // Shop's back wall.
    FRect Part(double From,double To) const { return {Point(U0(),FMath::Min(From,To)),Point(U1(),FMath::Max(From,To))}; }
    double U0() const { return AlongX ? Floor.Min.X:Floor.Min.Y; }
    double U1() const { return AlongX ? Floor.Max.X:Floor.Max.Y; }
    double Depth() const { return AlongX ? Floor.Max.Y-Floor.Min.Y:Floor.Max.X-Floor.Min.X; }
    double Area() const { return (Floor.Max.X-Floor.Min.X)*(Floor.Max.Y-Floor.Min.Y); }
    FVector2D Point(double U,double P) const { return AlongX ? FVector2D(U,P):FVector2D(P,U); }
};

// Every shop the blocks can hold at this pitch, in a seeded order. Each side of a straight run of
// a way is cut into slots between its bends and junctions; a slot goes as deep as the block allows,
// sharing it with a way behind and keeping solid mass to rooms, other shops, the envelope and the axis.
TArray<FShop> Shops(const FPlannedGrid& G,const TArray<FRect>& Open,const TArray<bool>& Shared,const TArray<FRect>& Blocked,double HX,double HY,uint32 Seed)
{
    struct FSlot{bool AlongX;int32 Side;double Centre,Half,U0,U1;uint32 Key;int32 Order;};
    TArray<FSlot> Slots;const auto& Plan=G.Plan;const double WayGap=G.Style.WayGap,ShopGap=G.Style.ShopGap;
    if(!G.Style.Shops)return {};
    for(int32 I=0;I<Plan.Edges.Num();++I)
    {
        const auto& E=Plan.Edges[I];if(!G.Fronted(I))continue;
        const auto& Path=G.Routes.Routes[I];const double H=G.Width(E.Kind)*.5;
        // Clear of the square at a junction, of the whole court at a base, of the crossing way at a bend.
        auto Inset=[&](FIntPoint P,bool AlongX,bool Up)
        {
            const int32 N=Plan.Find(P.X,P.Y);
            if(N==INDEX_NONE)return H+WayGap;
            if(Plan.Nodes[N].Role!=EERPlanRole::Base)return double(G.NodeHalf(N))+WayGap;
            const FRect Court=G.Base(Plan.Nodes[N].Team);const FVector2D C=G.At(P);
            const double Reach=AlongX ? (Up ? Court.Max.X-C.X:C.X-Court.Min.X):(Up ? Court.Max.Y-C.Y:C.Y-Court.Min.Y);
            return FMath::Max(Reach,double(G.NodeHalf(N)))+WayGap;
        };
        // Straight runs: unit steps in one direction through grid points that are no plan node.
        for(int32 J0=0,J=1;J<Path.Num();J0=J,++J)
        {
            const FIntPoint Step=Path[J]-Path[J0];
            while(J+1<Path.Num() && Path[J+1]-Path[J]==Step && Plan.Find(Path[J].X,Path[J].Y)==INDEX_NONE)++J;
            const FVector2D A=G.At(Path[J0]),B=G.At(Path[J]);
            const bool AlongX=FMath::Abs(B.X-A.X)>FMath::Abs(B.Y-A.Y);
            const double UA=AlongX ? A.X:A.Y,UB=AlongX ? B.X:B.Y;
            const FIntPoint Low=UB>UA ? Path[J0]:Path[J],High=UB>UA ? Path[J]:Path[J0];
            double U0=FMath::Min(UA,UB)+Inset(Low,AlongX,true),U1=FMath::Max(UA,UB)-Inset(High,AlongX,false);
            if(AlongX){U0=FMath::Max(U0,-HX+ShopGap);U1=FMath::Min(U1,HX-ShopGap);}
            else{U0=FMath::Max(U0,-HY+ShopGap);U1=FMath::Min(U1,-ShopGap*.5);}
            const double Length=U1-U0;
            const int32 Most=FMath::FloorToInt32((Length+ShopGap)/(ShopMinLen+ShopGap));
            if(Most<1)continue;
            const int32 Count=FMath::Clamp(FMath::RoundToInt32(Length/ShopSlot),1,Most);
            const double Each=(Length-(Count-1)*ShopGap)/Count;
            for(const int32 Side:{-1,1})for(int32 K=0;K<Count;++K)
            {
                const double S0=U0+K*(Each+ShopGap);
                Slots.Add({AlongX,Side,AlongX ? A.Y:A.X,H,S0,S0+Each,
                    HashCombine(HashCombine(Seed,uint32(I*64+J)),uint32(K*2+(Side>0 ? 1:0))),Slots.Num()});
            }
        }
    }
    Slots.Sort([](const FSlot& A,const FSlot& B){return A.Key!=B.Key ? A.Key<B.Key:A.Order<B.Order;});
    TArray<FShop> Out;
    for(const auto& S:Slots)
    {
        const double Front=S.Centre+S.Side*S.Half;double Depth=YardMaxDepth;
        if(S.AlongX)Depth=FMath::Min(Depth,S.Side>0 ? -ShopGap*.5-Front:(Front>-ShopGap*.5 ? -1.:Front+HY-ShopGap));
        else Depth=FMath::Min(Depth,S.Side>0 ? HX-ShopGap-Front:Front+HX-ShopGap);
        const double Room=Depth;
        auto Limit=[&](const FRect& O,double Gap,double Share)
        {
            const double O0=S.AlongX ? O.Min.X:O.Min.Y,O1=S.AlongX ? O.Max.X:O.Max.Y;
            if(O1+Gap<=S.U0+1 || O0-Gap>=S.U1-1)return;
            const double P0=S.AlongX ? O.Min.Y:O.Min.X,P1=S.AlongX ? O.Max.Y:O.Max.X;
            const double Near=S.Side>0 ? P0-Front:Front-P1,Far=S.Side>0 ? P1-Front:Front-P0;
            if(Far<=1)return; // On the street side of the front.
            Depth=FMath::Min(Depth,(Near-Gap)/Share);
        };
        for(int32 I=0;I<Open.Num();++I)Limit(Open[I],WayGap,Shared[I] ? 2:1);
        for(const auto& O:Blocked)Limit(O,WayGap,1);
        for(const auto& O:Out)Limit(O.Floor,ShopGap,1);
        // Where the style fills its blocks, mass that the envelope closes is the outline: no shop.
        const bool Outline=S.Side*(S.AlongX ? 1:0)<=0 && Room<YardMaxDepth;
        if(G.Style.FillBlocks && Outline && Depth>=Room-1)continue;
        Depth=FMath::FloorToDouble(Depth/10)*10;
        if(Depth<ShopMinDepth)continue;
        // Too shallow for a yard behind the shop: the shop keeps its usual depth, or takes the whole
        // block where the style fills its blocks.
        if(Depth>ShopMaxDepth && Depth<ShopMaxDepth+ShopMinDepth && !G.Style.FillBlocks)Depth=ShopMaxDepth;
        const double Back=Front+S.Side*Depth;
        FShop Shop;Shop.AlongX=S.AlongX;Shop.Side=S.Side;Shop.Centre=S.Centre;Shop.Front=Front;Shop.Yard=Depth>=ShopMaxDepth+ShopMinDepth;
        Shop.Floor={Shop.Point(S.U0,FMath::Min(Front,Back)),Shop.Point(S.U1,FMath::Max(Front,Back))};
        Out.Add(Shop);
    }
    return Out;
}

// Shops in order while the open ground stays within the target; the next one is shortened to land on it.
double Fill(TArray<FShop>& Shops,double Open,double Target)
{
    TArray<FShop> Kept;double Area=Open;
    for(FShop S:Shops)
    {
        if(Area+2*S.Area()<=Target){Area+=2*S.Area();Kept.Add(S);continue;}
        const double Length=FMath::FloorToDouble((Target-Area)/(2*S.Depth())/10)*10;
        if(Length>=ShopMinLen)
        {
            (S.AlongX ? S.Floor.Max.X:S.Floor.Max.Y)=S.U0()+Length;
            Area+=2*S.Area();Kept.Add(S);
        }
        break;
    }
    Shops=MoveTemp(Kept);return Area;
}

// The lower half of the arena minus the open ground, cut on the grid of every rectangle edge into
// runs that merge across, then down: 1 mass, 2 under a raised room, 3 over a shop; open ground and
// the yards behind shops stay out. The half-turn gives the upper half.
struct FRun{FVector2D Min,Max;int32 Kind;};
// A closed lot can give ground back to a junction with a bevel, or project a tapered
// frontage into a long street. Every piece has the same volume in rendering and collision.
bool ShapeAlleyLot(FERProceduralLayout& L,const FRun& Run,const TArray<FRect>& Ways,
    double Height,double AlleyWidth,FRandomStream& Stream,const FTransform& Turn,bool Irregular,bool Pair)
{
    const FVector2D Size=Run.Max-Run.Min;
    if(FMath::Min(Size.X,Size.Y)<240)return false;
    auto OnWay=[&](FVector2D P)
    {
        return Ways.ContainsByPredicate([&](const FRect& R)
        {return P.X>R.Min.X && P.X<R.Max.X && P.Y>R.Min.Y && P.Y<R.Max.Y;});
    };
    auto Box=[&](FVector2D Center,FVector2D Extent,double Yaw)
    {
        FERLayoutFixedPiece Piece;
        Piece.Material=EERBlockMaterial::Brick;
        Piece.Transform=FTransform(FRotator(0,Yaw,0),FVector(Center,Height*.5),FVector(Extent,Height)/100);
        L.FixedPieces.Add(Piece);
        if(Pair){Piece.Transform=Piece.Transform*Turn;L.FixedPieces.Add(Piece);}
    };
    auto Footprint=[&](TArray<FVector> Points)
    {
        L.InaccessibleGroundPolygons.Add(Points);
        if(Pair)
        {
            for(auto& P:Points)P=Turn.TransformPosition(P);
            L.InaccessibleGroundPolygons.Add(MoveTemp(Points));
        }
    };
    const int32 First=Stream.RandRange(0,3);
    for(int32 K=0;K<4;++K)
    {
        const int32 Corner=(First+K)%4;
        const double SX=(Corner&1) ? -1.:1.,SY=(Corner&2) ? -1.:1.;
        const FVector2D O(SX>0 ? Run.Min.X:Run.Max.X,SY>0 ? Run.Min.Y:Run.Max.Y);
        auto XY=[&](double X,double Y){return O+FVector2D(SX*X,SY*Y);};
        const bool OpenX=OnWay(XY(-10,80)),OpenY=OnWay(XY(80,-10));
        if(!OpenX && !OpenY)continue;
        // The narrow end of a skewed frontage stays within the guaranteed through-width.
        const bool AlongX=OpenY && (!OpenX || Size.X>=Size.Y);
        const double Length=AlongX ? Size.X:Size.Y;
        const double Depth=AlongX ? Size.Y:Size.X;
        auto UV=[&](double U,double V){return AlongX ? XY(U,V):XY(V,U);};
        if(!(OpenX && OpenY) && Length>=750 && OnWay(UV(Length*.5,-12)) && OnWay(UV(Length*.8,-12)))
        {
            // Reserve the largest turns for broad straight streets. A single rectangle
            // must contain the whole approach and leave room on the other side.
            const bool WideStreet=Irregular && Length>=1500 && Ways.ContainsByPredicate([&](const FRect& Way)
            {
                const FBox2D Bounds(Way.Min,Way.Max);
                return Bounds.IsInside(UV(Length*.10,-750)) && Bounds.IsInside(UV(Length*.90,-12)) &&
                    Bounds.IsInside(UV(Length*.90,-750)) && Bounds.IsInside(UV(Length*.10,-12));
            });
            const double Nose=FMath::Min3(AlleyWidth*(WideStreet ? .62:Irregular ? .34:.25),Length*.12,Depth*.35);
            // A rotated rectangle buried in the existing mass presents two slanted faces.
            const double Angle=WideStreet ? Stream.FRandRange(17.f,29.f):Irregular ? Stream.FRandRange(11.f,29.f):15.;
            const double Lead=Nose/FMath::Tan(FMath::DegreesToRadians(Angle));
            const FVector2D A=UV(Length*.5-Lead*.5,0),B=UV(Length*.5+Lead*.5,-Nose);
            const FVector2D End=UV(Length*.5+Lead*.5+Nose*Nose/Lead,0);
            const FVector2D AB=B-A,BE=End-B;
            Box((Run.Min+Run.Max)*.5,Size,0);
            Box((A+End)*.5,{AB.Size(),BE.Size()},FMath::RadiansToDegrees(FMath::Atan2(AB.Y,AB.X)));
            const FBox Base(FVector(Run.Min,0),FVector(Run.Max,Height));
            L.InaccessibleGround.Add(Base);
            if(Pair)L.InaccessibleGround.Add(Base.TransformBy(Turn));
            Footprint({FVector(A,0),FVector(B,0),FVector(End,0)});
            return true;
        }
        // Cut one exposed corner. Two rectangular cores and the diagonal box exactly
        // fill the five-sided footprint; the diagonal box overlaps only the cores.
        const double Cut=FMath::Min3(Irregular ? 950.:550.,Size.X*.45,Size.Y*.45);
        // Different setbacks on the two streets make the diagonal face follow the lot's
        // proportions. Keep a continuous masonry core to avoid opening unplanned ways.
        const bool LongX=(Corner&1)==0;
        const double DX=Irregular ? FMath::Min(Size.X*.46,Cut*(LongX ? 1.65:.70)):Cut;
        const double DY=Irregular ? FMath::Min(Size.Y*.46,Cut*(LongX ? .70:1.65)):Cut;
        Box(XY((Size.X+DX)*.5,Size.Y*.5),{Size.X-DX,Size.Y},0);
        Box(XY(DX*.5,(Size.Y+DY)*.5),{DX,Size.Y-DY},0);
        const FVector2D A=XY(DX,0),B=XY(0,DY),Tangent=B-A;
        const FVector2D Inward(SX*DY,SY*DX);
        const double Thick=DX*DY/Tangent.Size();
        Box((A+B+Inward.GetSafeNormal()*Thick)*.5,{Tangent.Size(),Thick},
            FMath::RadiansToDegrees(FMath::Atan2(Tangent.Y,Tangent.X)));
        Footprint({FVector(A,0),FVector(XY(Size.X,0),0),FVector(XY(Size.X,Size.Y),0),
            FVector(XY(0,Size.Y),0),FVector(B,0)});
        return true;
    }
    return false;
}

TArray<FRun> MassRuns(const TArray<FRect>& Open,const TArray<FRect>& Rooms,const TArray<FShop>& Kept,double HX,double HY)
{
    TArray<double> Xs{-HX,HX},Ys{-HY,0};
    for(const auto& Q:Open)
    {
        for(double X:{Q.Min.X,Q.Max.X})Xs.AddUnique(FMath::Clamp(X,-HX,HX));
        for(double Y:{Q.Min.Y,Q.Max.Y})Ys.AddUnique(FMath::Clamp(Y,-HY,0.));
    }
    TArray<FRect> Cuts=Rooms;
    for(const auto& Shop:Kept){Cuts.Add(Shop.Floor);Cuts.Add(Shop.Part(Shop.Front,Shop.Back()));}
    for(const auto& Q:Cuts)
    {
        for(double X:{Q.Min.X,Q.Max.X})Xs.AddUnique(X);
        for(double Y:{Q.Min.Y,Q.Max.Y})Ys.AddUnique(FMath::Clamp(Y,-HY,0.));
    }
    Xs.Sort();Ys.Sort();
    // 0 open, 1 mass, 2 under a raised room, 3 over a shop, 4 a yard or an alcove.
    auto Kind=[&](int32 I,int32 J)
    {
        const FVector2D P((Xs[I]+Xs[I+1])*.5,(Ys[J]+Ys[J+1])*.5);
        auto In=[&](const FRect& Q){return P.X>Q.Min.X && P.X<Q.Max.X && P.Y>Q.Min.Y && P.Y<Q.Max.Y;};
        for(const auto& Q:Open)if(In(Q))return 0;
        for(const auto& Q:Rooms)if(In(Q))return 2;
        for(const auto& Shop:Kept)if(In(Shop.Floor))return Shop.Alcove || (Shop.Yard && ((Shop.AlongX ? P.Y:P.X)-Shop.Front)*Shop.Side>ShopMaxDepth) ? 4:3;
        return 1;
    };
    struct FSpan{int32 X0,X1,Y0,Y1,Kind;};TArray<FSpan> Done,Live;
    for(int32 J=0;J+1<Ys.Num();++J)
    {
        TArray<FSpan> Row;
        for(int32 I=0;I+1<Xs.Num();)
        {
            const int32 K=Kind(I,J);int32 E=I+1;
            while(E+1<Xs.Num() && Kind(E,J)==K)++E;
            if(K && K!=4)Row.Add({I,E,J,J+1,K});
            I=E;
        }
        TArray<FSpan> Next;
        for(auto& Run:Row)
        {
            const int32 Same=Live.IndexOfByPredicate([&](const FSpan& U){return U.X0==Run.X0 && U.X1==Run.X1 && U.Kind==Run.Kind;});
            if(Same!=INDEX_NONE){FSpan Grown=Live[Same];Grown.Y1=J+1;Next.Add(Grown);Live.RemoveAt(Same);}
            else Next.Add(Run);
        }
        Done.Append(Live);Live=MoveTemp(Next);
    }
    Done.Append(Live);
    TArray<FRun> Out;
    for(const auto& S:Done)Out.Add({FVector2D(Xs[S.X0],Ys[S.Y0]),FVector2D(Xs[S.X1],Ys[S.Y1]),S.Kind});
    return Out;
}

// Yards: the solid mass left in front of every side of a way, opened up from that way. Shops only
// line the long straight runs of the plan, so the blocks between short ways would stay walled in.
// Each side is cut where anything else reaches it; on each piece the opening goes as deep as the
// block allows, sharing it with a way behind and keeping WayGap to everything else, as a shop does.
// Deep enough, it is a shop (a yard behind it when deeper still); thinner, an alcove: open ground
// that widens the way. Then every shop with mass behind it reaches back into it, so no strip stays
// between two rows of shops. Mass the envelope closes stays: it is the district's outline.
void BlockShops(const FPlannedGrid& G,const TArray<FRect>& Open,const TArray<FRect>& Blocked,TArray<FShop>& Found,double HX,double HY)
{
    const double Gap=G.Style.WayGap;const FRect Courts[]={G.Base(0),G.Base(1)};
    auto Court=[&](const FRect& Q){for(const FRect& C:Courts)if(Q.Min.Equals(C.Min,1) && Q.Max.Equals(C.Max,1))return true;return false;};
    // Everything an opening keeps clear of, with its share of the gap between: a way that opens
    // towards this one takes half.
    struct FObstacle{FRect R;double Share;};TArray<FObstacle> Obstacles;
    for(const FRect& Q:Open)Obstacles.Add({Q,Court(Q) ? 1.:2.});
    for(const FRect& Q:Blocked)Obstacles.Add({Q,1.});
    for(const FShop& S:Found){Obstacles.Add({S.Floor,1.});Obstacles.Add({Turned(S.Floor),1.});}
    struct FPiece{double U0,U1,Depth;};
    // The mass in front of a face (P=Front, U0..U1, opening towards Side across AlongX), cut where
    // anything else reaches it, each piece with the depth it can open to; Self is left out.
    auto Pieces=[&](double Front,double U0,double U1,bool AlongX,int32 Side,int32 Self)
    {
        TArray<FPiece> Out;
        // Room to the envelope (or the axis); reaching it means the mass is the outline. The axis
        // is no outline: the mate opens the mass beyond it.
        const double Room=AlongX ? (Side>0 ? -Gap*.5-Front:Front+HY-Gap):(Side>0 ? HX-Gap-Front:Front+HX-Gap);
        const bool Outline=Room<=YardMaxDepth && !(AlongX && Side>0);
        TArray<FVector2D> Spans{FVector2D(FMath::Max(U0,(AlongX ? -HX:-HY)+Gap),FMath::Min(U1,AlongX ? HX-Gap:-Gap*.5))};
        auto Reach=[&](const FRect& O,double& O0,double& O1,double& Near)
        {
            O0=(AlongX ? O.Min.X:O.Min.Y)-Gap;O1=(AlongX ? O.Max.X:O.Max.Y)+Gap;
            const double P0=AlongX ? O.Min.Y:O.Min.X,P1=AlongX ? O.Max.Y:O.Max.X;
            Near=Side>0 ? P0-Front:Front-P1;
            return (Side>0 ? P1-Front:Front-P0)>1; // Past the front, not on the way's side of it.
        };
        for(int32 J=0;J<Obstacles.Num();++J)
        {
            double O0,O1,Near;if(J==Self || !Reach(Obstacles[J].R,O0,O1,Near) || Near>=AlcoveMinDepth+Gap)continue;
            // It reaches the front: cut its stretch out of every span.
            TArray<FVector2D> Next;
            for(const FVector2D& P:Spans)
            {
                if(O1<=P.X || O0>=P.Y){Next.Add(P);continue;}
                if(O0>P.X)Next.Emplace(P.X,O0);
                if(O1<P.Y)Next.Emplace(O1,P.Y);
            }
            Spans=MoveTemp(Next);
        }
        for(const FVector2D& P:Spans)
        {
            if(P.Y-P.X<AlcoveMinLen)continue;
            double Deep=FMath::Min(Room,YardMaxDepth);bool Closed=!Outline;
            for(int32 J=0;J<Obstacles.Num();++J)
            {
                double O0,O1,Near;if(J==Self || !Reach(Obstacles[J].R,O0,O1,Near) || O1<=P.X || O0>=P.Y)continue;
                const double Limit=(Near-Gap)/Obstacles[J].Share;
                if(Limit<Deep){Deep=Limit;Closed=true;}
            }
            Deep=FMath::FloorToDouble(Deep/10)*10;
            if(Closed && Deep>=AlcoveMinDepth)Out.Add({P.X,P.Y,Deep});
        }
        return Out;
    };
    auto Shape=[&](FShop& S,double U0,double U1,double Depth)
    {
        const double Back=S.Front+S.Side*Depth;
        S.Floor={S.Point(U0,FMath::Min(S.Front,Back)),S.Point(U1,FMath::Max(S.Front,Back))};
        S.Yard=!S.Alcove && Depth>=ShopMaxDepth+ShopMinDepth;
    };
    for(int32 I=0;I<Open.Num();++I)
    {
        const FRect& Q=Open[I];if(Court(Q))continue;
        for(const bool AlongX:{true,false})for(const int32 Side:{-1,1})
        {
            const double Front=AlongX ? (Side>0 ? Q.Max.Y:Q.Min.Y):(Side>0 ? Q.Max.X:Q.Min.X);
            // The lower half's own sides; the half-turn gives the rest.
            if(AlongX && Front>-Gap*.5)continue;
            for(const FPiece& P:Pieces(Front,AlongX ? Q.Min.X:Q.Min.Y,AlongX ? Q.Max.X:Q.Max.Y,AlongX,Side,I))
            {
                FShop S;S.AlongX=AlongX;S.Side=Side;S.Front=Front;S.Centre=AlongX ? (Q.Min.Y+Q.Max.Y)*.5:(Q.Min.X+Q.Max.X)*.5;
                S.Alcove=P.Depth<ShopMinDepth || P.U1-P.U0<ShopMinLen;
                Shape(S,P.U0,P.U1,P.Depth);
                Found.Add(S);Obstacles.Add({S.Floor,1.});Obstacles.Add({Turned(S.Floor),1.});
            }
        }
    }
    // Shops reach back into the mass behind them when nothing else reaches it first.
    for(int32 K=0;K<Found.Num();++K)
    {
        FShop& S=Found[K];if(S.Alcove)continue;
        const int32 Self=Obstacles.IndexOfByPredicate([&](const FObstacle& O){return O.R.Min.Equals(S.Floor.Min,.1) && O.R.Max.Equals(S.Floor.Max,.1);});
        const double Depth=S.Depth(),Back=S.Front+S.Side*Depth;
        const TArray<FPiece> Behind=Pieces(Back,S.U0(),S.U1(),S.AlongX,S.Side,Self);
        if(Behind.Num()!=1 || Behind[0].U0>S.U0()+1 || Behind[0].U1<S.U1()-1)continue;
        Shape(S,S.U0(),S.U1(),FMath::Min(Depth+Behind[0].Depth+Gap,YardMaxDepth));
        if(Self!=INDEX_NONE){Obstacles[Self].R=S.Floor;Obstacles[Self+1].R=Turned(S.Floor);}
    }
}

// Fields: an outcrop on each point of one lattice Lattice apart that the run holds whole. Its
// size and height follow from its position, so the budget solve measures the outcrops the builder
// places.
template<typename TVisit>
void Outcrops(FVector2D Min,FVector2D Max,double Lattice,TVisit Visit)
{
    for(double X=FMath::CeilToDouble(Min.X/Lattice)*Lattice;X<=Max.X;X+=Lattice)
        for(double Y=FMath::CeilToDouble(Min.Y/Lattice)*Lattice;Y<=Max.Y;Y+=Lattice)
        {
            const uint32 Hash=HashCombine(GetTypeHash(FMath::RoundToInt32(X)),GetTypeHash(FMath::RoundToInt32(Y)));
            const double Half=FieldRockSide*.5*(.7+.3*double(Hash%1000u)/999.);
            if(X-Half<Min.X || X+Half>Max.X || Y-Half<Min.Y || Y+Half>Max.Y)continue;
            Visit(FVector2D(X,Y),Half,Hash);
        }
}

// Fields: the shape the budget solve picks: the outline's power, the ring's reach round a base
// court and the outcrop lattice.
struct FFieldShape{double Power=2,Ring=400,Lattice=550;};

// Fields: where a point lies against the outline, 1 on it.
double FieldOutline(FVector2D P,double HX,double HY,double Power)
{
    return FMath::Pow(FMath::Pow(FMath::Abs(P.X)/HX,Power)+FMath::Pow(FMath::Abs(P.Y)/HY,Power),1./Power);
}

// Fields: every rock of the lower half, as Visit(Min,Max,Kind): 0 solid (the ring round the sides
// and back of the base court, reaching back to the envelope, a screen FieldScreen thick along the
// court's front, and the steps outside the outline), 1 a tall fin of rock, 2 a crouch rock; one
// outcrop in two is a fin. Thin and tall, fins screen sight like the old outcrops and leave the
// ground open. Only the ring's own box of a run stays solid; the rest of it is field.
template<typename TVisit>
void FieldRocks(const TArray<FRun>& Runs,const TArray<FRect>& Open,const TArray<FRect>& Rooms,const FRect& Court,double HX,double HY,const FFieldShape& Shape,TVisit Visit)
{
    const double Power=Shape.Power,Lattice=Shape.Lattice;
    const FVector2D RingMin(Court.Min.X-Shape.Ring,-HY),RingMax(Court.Max.X+Shape.Ring,Court.Max.Y+FieldScreen);
    for(const FRun& Run:Runs)
        if(Run.Kind==1 && Run.Min.X<RingMax.X && Run.Max.X>RingMin.X && Run.Min.Y<RingMax.Y && Run.Max.Y>RingMin.Y)
            Visit(FVector2D(FMath::Max(Run.Min.X,RingMin.X),FMath::Max(Run.Min.Y,RingMin.Y)),FVector2D(FMath::Min(Run.Max.X,RingMax.X),FMath::Min(Run.Max.Y,RingMax.Y)),0);
    // Outcrops on the lattice over the whole field: clear of the open ground, the raised rooms'
    // blocks and the ring, inside the outline and the lower half.
    auto Clear=[&](FVector2D Min,FVector2D Max)
    {
        auto Meets=[&](const FVector2D& QMin,const FVector2D& QMax){return Min.X<QMax.X && Max.X>QMin.X && Min.Y<QMax.Y && Max.Y>QMin.Y;};
        if(Meets(RingMin,RingMax))return false;
        for(const FRect& Q:Open)if(Meets(Q.Min,Q.Max))return false;
        for(const FRect& Q:Rooms)if(Meets(Q.Min,Q.Max))return false;
        for(const FVector2D Corner:{Min,Max,FVector2D(Min.X,Max.Y),FVector2D(Max.X,Min.Y)})if(FieldOutline(Corner,HX,HY,Power)>1)return false;
        return true;
    };
    Outcrops(FVector2D(-HX,-HY),FVector2D(HX,0),Lattice,[&](FVector2D C,double Half,uint32 Hash)
    {
        if(!Clear(C-FVector2D(Half),C+FVector2D(Half)))return;
        // A fin: as long as the rock, FieldScreen thick, along X or Y.
        const FVector2D Fin=(Hash/2u)%2u ? FVector2D(Half,FieldScreen*.5):FVector2D(FieldScreen*.5,Half);
        if(Hash%2u==0u)Visit(C-Fin,C+Fin,1);
        else Visit(C-FVector2D(Half),C+FVector2D(Half),2);
    });
    // Steps outside the outline, each from where the outline crosses the step's edge nearer the axis.
    for(int32 K=0;K<FieldSteps;++K)
    {
        const double Y0=-HY+HY*K/FieldSteps,Y1=-HY+HY*(K+1)/FieldSteps;
        const double X=HX*FMath::Pow(FMath::Max(0.,1-FMath::Pow(FMath::Abs(Y1)/HY,Power)),1./Power);
        if(HX-X<50)continue;
        Visit(FVector2D(X,Y0),FVector2D(HX,Y1),0);Visit(FVector2D(-HX,Y0),FVector2D(-X,Y1),0);
    }
}

// Fields: the ground left between the rocks and the raised rooms' blocks, both halves.
double FieldArea(const TArray<FRun>& Runs,const TArray<FRect>& Open,const TArray<FRect>& Rooms,const FRect& Court,double HX,double HY,const FFieldShape& Shape)
{
    TArray<FRect> Closed;
    for(const FRun& Run:Runs)if(Run.Kind==2)Closed.Add({Run.Min,Run.Max});
    FieldRocks(Runs,Open,Rooms,Court,HX,HY,Shape,[&](FVector2D Min,FVector2D Max,int32){Closed.Add({Min,Max});});
    return 4*HX*HY-2*UnionArea(Closed);
}
}

bool ERProcedural::PlannedArchetype(EERMapArchetype Archetype)
{
    // Every generated template; the legacy assembly is a fixed layout. StyleFor gives each its district.
    return Archetype!=EERMapArchetype::LegacyAssembly;
}

bool ERProcedural::PlannedSeed(const UERMapTemplate& T,int32 MatchSeed)
{
    return T.PlannedFamily && PlannedArchetype(T.Archetype) && !T.ReflectionBuild;
}

FERUrbanTownRecipe ERProcedural::PlannedKit(const UERMapTemplate& T)
{
    return T.Archetype==EERMapArchetype::UrbanTown ? T.UrbanTown:FERUrbanTownRecipe();
}

bool ERProcedural::PlannedConforms(const FERProceduralLayout& L,EERMapArchetype Archetype,int32 Team)
{
    if(!L.FeatureNames.Contains(TEXT("Planned")))return true;
    const bool Fields=L.FeatureNames.Contains(TEXT("Planned.Fields"));
    for(const EERMapArchetype Reading:{EERMapArchetype::UrbanTown,Archetype})
    {
        const auto Policy=ERPlayability::PolicyFor(Reading,Team);
        const auto Graph=ERPlayability::BuildGraph(L,Reading,Policy);
        if(!ERTacticalPlan::Conformance(L.TacticalPlan,L.PlanNodePositions,L.PlanNodeAreas,Graph,Policy.MergeRadius*2).Conforms(Fields))return false;
    }
    return true;
}

// The plan comes from the map lab's archive (ERPlanArchive) for the template's family and team
// size: the seed picks an elite, and a plan whose budget does not fit the arena is replaced by the
// next elite, up to PlanTries; the pitch solve rejects it before any geometry exists, so a try
// costs little. Without an archive at that size, the grammar draws the plan from the seed itself.
bool ERProcedural::BuildPlanned(const FERProceduralConfig& C,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    constexpr int32 PlanTries=4;
    for(int32 Try=0;Try<PlanTries;++Try)if(BuildPlannedTry(C,Try,Out,Cells))return true;
    return false;
}

bool ERProcedural::BuildPlannedTry(const FERProceduralConfig& C,int32 PlanTry,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    const auto* T=C.TemplateAsset.Get();if(!T)return false;
    const FERUrbanTownRecipe R=PlannedKit(*T);const EERMapArchetype Archetype=T->Archetype;
    const int32 Team=FMath::Clamp(T->SizingTeamSize>0 ? T->SizingTeamSize:2,1,16);
    const auto Profile=ERTacticalPlan::ProfileFor(Archetype,Team,ERTacticalPlan::PlannedGrammar);
    FERTacticalPlan Plan;FERPlanEmbedding Routes;
    auto Reject=[&](const TCHAR* Why){UE_LOG(LogTemp,Log,TEXT("ER_PLANNED_REJECT template=%s seed=%d try=%d team=%d reason=%s"),*T->TemplateId,C.Seed,PlanTry,Team,Why);return false;};
    const auto Elites=ERPlanArchive::Elites(ERPlanArchive::FamilyFor(Archetype),Team);
    if(C.AlleysArchive)
    {
        if(PlanTry || Archetype!=EERMapArchetype::MiddleEasternAlleys || Team!=ERPlanArchive::OfflineAlleyTeamSize ||
            C.AlleysArchive<1 || C.AlleysArchive>UE_ARRAY_COUNT(ERPlanArchive::OfflineAlleys))return false;
        const auto& Entry=ERPlanArchive::OfflineAlleys[C.AlleysArchive-1];
        FERPlanGenome Genome;
        Genome.GameSeed=Entry.Seed;
        if(Entry.VantageGene!=INDEX_NONE)Genome.Genes.Emplace(FName(TEXT("AttachVantage")),uint32(Entry.VantageGene));
        if(!ERTacticalPlan::Decode(Genome,Profile,EERTemplateSymmetry::HalfTurn,Plan))return Reject(TEXT("offline archive"));
        Plan.Seed=C.Seed;
    }
    else if(!Elites.IsEmpty())
    {
        // A forced elite (the Archive test) gets no second try.
        if(T->PlannedElite!=INDEX_NONE && PlanTry>0)return false;
        const int32 Index=T->PlannedElite!=INDEX_NONE ? T->PlannedElite:ERPlanArchive::Pick(Elites.Num(),C.Seed,PlanTry);
        if(!Elites.IsValidIndex(Index))return Reject(TEXT("elite"));
        if(!ERTacticalPlan::Decode(ERPlanArchive::Genome(Elites[Index]),Profile,EERTemplateSymmetry::HalfTurn,Plan) || Plan.Signature!=Elites[Index].Signature)
            return Reject(TEXT("elite decode"));
        Plan.Seed=C.Seed;Plan.Elite=Index;
    }
    else
    {
        const int32 PlanSeed=PlanTry==0 ? C.Seed:int32(HashCombine(uint32(C.Seed),0x504c5452u+uint32(PlanTry)));
        if(!ERTacticalPlan::Generate(PlanSeed,Profile,EERTemplateSymmetry::HalfTurn,Plan))return Reject(TEXT("plan"));
    }
    if(!ERTacticalPlan::Embed(Plan,Routes))return Reject(TEXT("embedding"));
    const FPlannedStyle Style=StyleFor(Archetype);
    const bool UpperDistrict=Plan.Nodes.ContainsByPredicate([](const FERPlanNode& N){return N.Level==EERPlanLevel::Upper;});
    const bool OfflinePreview = C.AlleysArchive == ERPlanArchive::OfflineAlleyPreview;
    const float Street=C.AlleysArchive ? (UpperDistrict ? (OfflinePreview ? 840.f:800.f):1040.f):R.StreetWidth*Style.WayScale;
    const float Alley=C.AlleysArchive ? (UpperDistrict ? (OfflinePreview ? 390.f:360.f):500.f):R.AlleyWidth*Style.WayScale;
    FPlannedGrid Grid{Plan,Routes,Style,Street,Alley,FMath::Max(R.DoorWidth+200.f,420.f)};

    // Raised rooms: the block between the two lane nodes they join, one storey up.
    struct FRoom{int32 Node,West,East;FRect Floor;};TArray<FRoom> Rooms;
    for(int32 I=0;I<Plan.Nodes.Num();++I)
    {
        const auto& N=Plan.Nodes[I];if(N.Level!=EERPlanLevel::Upper || N.Team!=0)continue;
        FRoom Room{I,INDEX_NONE,INDEX_NONE,{}};
        for(const auto& E:Plan.Edges)if(E.Kind==EERPlanEdgeKind::Climb && (E.A==I || E.B==I))
        {
            const int32 Other=E.A==I ? E.B:E.A;
            (Plan.Nodes[Other].Col<N.Col ? Room.West:Room.East)=Other;
        }
        if(Room.West==INDEX_NONE || Room.East==INDEX_NONE)return Reject(TEXT("room access"));
        Rooms.Add(Room);
    }

    // Pitch: the smallest base gap between grid lines whose ways and shops can hold the budget, with
    // Fit keeping solid mass between ways. Shops are then taken in seeded order up to the budget.
    const double Target=ERProcedural::PlannedAreaM2(Team)*10000.;
    // Row pitch over column pitch: the district comes out a little deeper than wide whatever the
    // plan's grid, so deep plans for large teams do not stretch the walk between the bases.
    int32 Cols=1,Rows=1;for(const auto& N:Plan.Nodes){Cols=FMath::Max(Cols,FMath::Abs(N.Col));Rows=FMath::Max(Rows,FMath::Abs(N.Row));}
    // Fields stretch the rows further from 3v3 up, so the bases sit near the ends of the round field;
    // smaller arenas could not hold the stretched field inside the budget.
    const double Aspect=FMath::Clamp(1.15*Cols/Rows,.6,1.35)*(Style.Fields && Team>=3 ? FieldRowStretch:1.);
    // Fit widens the gaps that need it; a raised room needs its whole block, so a plan with rooms
    // keeps every gap as wide as the room and its lanes.
    const double Smallest=Rooms.IsEmpty() ? double(Street):FMath::Max(double(Street)+Style.MassMin,2.*RoomHalf+Street);
    const uint32 ShopSeed=HashCombine(uint32(C.Seed),0x53484f50u);
    TArray<FShop> Found;
    // Fields: the smallest outline, by area, that holds all the open ground FieldEdge clear and is no
    // more than FieldOutlineAspect longer than wide, so the ground reads as one round field with the
    // bases near its ends. The depth is tried a step at a time, up to FieldDepthMost past the open
    // ground, and the width follows from it.
    FFieldShape Field;
    auto Envelope=[&]()
    {
        if(!Style.Fields)return FVector2D(FMath::GridSnap(Grid.HalfX(),50.),FMath::GridSnap(Grid.HalfY(),50.));
        TArray<FVector2D> Points;
        for(const FRect& Q:Grid.Open())for(const double X:{Q.Min.X-FieldEdge,Q.Max.X+FieldEdge})for(const double Y:{Q.Min.Y-FieldEdge,Q.Max.Y+FieldEdge})
            Points.Emplace(FMath::Abs(X),FMath::Abs(Y));
        double Deepest=0,Widest=0;for(const FVector2D& P:Points){Deepest=FMath::Max(Deepest,P.Y);Widest=FMath::Max(Widest,P.X);}
        FVector2D Best(1e9,1e9);
        for(double Depth=Deepest*1.02;Depth<=Deepest*FieldDepthMost;Depth+=Deepest*.02)
        {
            double Width=FMath::Max(Widest,Depth/FieldOutlineAspect);
            for(const FVector2D& P:Points)Width=FMath::Max(Width,P.X/FMath::Pow(1-FMath::Pow(P.Y/Depth,Field.Power),1./Field.Power));
            const FVector2D Half(Width,FMath::Max(Depth,Width/FieldOutlineAspect));
            if(Half.X*Half.Y<Best.X*Best.Y)Best=Half;
        }
        return FVector2D(FMath::CeilToDouble(Best.X/50.)*50.,FMath::CeilToDouble(Best.Y/50.)*50.);
    };
    // Ways only; Found receives every shop that fits.
    auto LayOut=[&](double Pitch)
    {
        Grid.PX=Pitch;Grid.PY=Pitch*Aspect;Found.Reset();if(!Grid.Fit())return 0.;
        TArray<bool> Shared;const auto Ways=Grid.Open(&Shared);const FVector2D Half=Envelope();
        TArray<FRect> Blocked;
        for(auto& Room:Rooms){Room.Floor=Grid.RoomFloor(Room.Node,Room.West,Room.East);Blocked.Add(Room.Floor);Blocked.Add(Turned(Room.Floor));}
        Found=Shops(Grid,Ways,Shared,Blocked,Half.X,Half.Y,ShopSeed);
        if(Style.FillBlocks)
        {
            BlockShops(Grid,Ways,Blocked,Found,Half.X,Half.Y);
            // The budget keeps the inner floor first: what it leaves out is mass at the outline.
            auto Outer=[&](const FShop& S){const FVector2D C=(S.Floor.Min+S.Floor.Max)*.5;return FMath::Max(FMath::Abs(C.X)/Half.X,FMath::Abs(C.Y)/Half.Y);};
            Found.StableSort([&](const FShop& A,const FShop& B){return Outer(A)<Outer(B);});
        }
        return UnionArea(Ways);
    };
    // Fields: the ground inside the outline but the rocks and the raised rooms' blocks, in the shape
    // (Field) the solve below picks.
    auto Fields=[&]()
    {
        const FVector2D Half=Envelope();TArray<FRect> Floors;for(const auto& Room:Rooms)Floors.Add(Room.Floor);
        const TArray<FRect> Ground=Grid.Open();
        return FieldArea(MassRuns(Ground,Floors,{},Half.X,Half.Y),Ground,Floors,Grid.Base(0),Half.X,Half.Y,Field);
    };
    auto Full=[&](double Pitch){double Area=LayOut(Pitch);if(Style.Fields)return Fields();for(const auto& S:Found)Area+=2*S.Area();return Area;};
    // The smallest pitch that holds the budget, along both axes. When that arena is past 240m, the
    // junction squares grow and the pitch is solved again; once a larger square fails for another
    // reason, the arena was the limit.
    const TCHAR* Failure=TEXT("arena above 240m");
    double Ways=0,HX=0,HY=0;TArray<FShop> Kept;
    for(const float Square:{.22f,.28f,.34f,.40f})
    {
        const bool First=Square<.25f;Grid.Square=Square;
        auto Fail=[&](const TCHAR* Why){Failure=First ? Why:TEXT("arena above 240m");};
        double Lo=Smallest/FMath::Min(1.,Aspect),Hi=Lo;
        // Fields: the roundest outline, then the narrowest ring, then the sparsest lattice, that keep
        // the smallest arena in budget.
        if(Style.Fields)
        {
            bool Holds=false;
            for(const double Power:FieldOutlinePowers)
            {
                for(const double Ring:FieldRings)
                {
                    for(const double Step:FieldLattices){Field={Power,Ring,Step};if(Full(Lo)<=Target*1.08){Holds=true;break;}}
                    if(Holds)break;
                }
                if(Holds)break;
            }
        }
        while(Hi<12000 && Full(Hi)<Target)Hi*=1.25;
        if(Full(Hi)<Target*.92){Fail(TEXT("open ground below budget at the largest pitch"));break;}
        if(Full(Lo)>=Target)Hi=Lo;
        else for(int32 I=0;I<40;++I){const double Mid=(Lo+Hi)*.5;(Full(Mid)<Target ? Lo:Hi)=Mid;}
        Ways=LayOut(FMath::CeilToDouble(Hi/10.)*10.);
        Kept=Found;const double Area=Style.Fields ? Fields():Fill(Kept,Ways,Target);
        if((Style.Fields ? Area:Ways)>Target*1.08){Fail(TEXT("open ground above budget at the smallest pitch"));break;}
        if(Area<Target*.92){Fail(TEXT("open ground below budget"));break;}
        if(Rooms.ContainsByPredicate([](const FRoom& Room){return Room.Floor.Max.X-Room.Floor.Min.X<300;})){Fail(TEXT("room too short"));break;}
        HX=Envelope().X;HY=Envelope().Y;
        if(HX*2>24000 || HY*2>24000)
        {
            UE_LOG(LogTemp,Log,TEXT("ER_PLANNED_ARENA seed=%d team=%d square=%.2f pitch=%.0f arena_m=%.0fx%.0f ways_m2=%.0f target_m2=%.0f shops=%d cols=%d rows=%d"),
                C.Seed,Team,Square,Grid.PX,HX/50,HY/50,Ways/10000,Target/10000,Kept.Num(),Cols,Rows);
            continue;
        }
        Failure=nullptr;break;
    }
    if(Failure)return Reject(Failure);

    FERProceduralLayout L;L.LayoutSymmetry=OfflinePreview ? EERTemplateSymmetry::None:EERTemplateSymmetry::HalfTurn;
    L.ArenaSize={HX*2,HY*2,1400};
    L.Corridors.Add({FVector2D(-HX,-HY),FVector2D(HX,HY)});
    const FTransform Turn(FRotator(0,180,0));FRandomStream Random(int32(HashCombine(uint32(C.Seed),0x504c4e44u)));int32 Id=0;
    auto Fixed=[&](FVector Center,FVector Size,EERBlockMaterial Material,bool Pair,bool Construction=false)
    {
        FERLayoutFixedPiece P;P.Transform=FTransform(FQuat::Identity,Center,Size/100);P.Material=Material;P.TownConstruction=Construction;
        L.FixedPieces.Add(P);if(Pair){P.Transform=P.Transform*Turn;L.FixedPieces.Add(P);}
    };
    // A cell wall from Start along Yaw, and its mate. Holes are panel-local X/Z rectangles; a glazing
    // span along the wall is split into storefront panes of at most 180cm between 20cm piers.
    auto Wall=[&](FVector Start,float Length,float Yaw,float Height,EERBlockMaterial Material,const TArray<FBox2D>& Holes,FVector2D Glazing=FVector2D::ZeroVector)
    {
        const int32 First=L.Panels.Num();
        FERCellWorld::AddConstruction(0,Material,FTransform(FRotator(0,Yaw,0),Start),FVector(Length,5,Height),Cells,L.Panels);
        const int32 Panes=Glazing.Y-Glazing.X>=120 ? FMath::CeilToInt32((Glazing.Y-Glazing.X+20)/200):0;
        const float Pane=Panes ? (Glazing.Y-Glazing.X-(Panes-1)*20)/Panes:0;
        for(int32 I=First;I<L.Panels.Num();++I)
        {
            auto& P=L.Panels[I];P.Id=Id++;P.bAnchorBottom=true;P.Holes=Holes;
            for(int32 J=0;J<Panes;++J)P.Holes.Add(FBox2D(FVector2D(Glazing.X+J*(Pane+20),95),FVector2D(Glazing.X+J*(Pane+20)+Pane,255)));
        }
        for(int32 J=0;J<Panes;++J)
        {
            const int32 Glass=L.Panels.Num();
            FERCellWorld::AddConstruction(0,EERBlockMaterial::Glass,FTransform(FRotator(0,Yaw,0),Start+FRotator(0,Yaw,0).RotateVector(FVector(Glazing.X+J*(Pane+20),0,95))),FVector(Pane,5,160),Cells,L.Panels);
            for(int32 I=Glass;I<L.Panels.Num();++I){L.Panels[I].Id=Id++;L.Panels[I].bAnchorBottom=true;}
        }
        const int32 End=L.Panels.Num();
        for(int32 I=First;I<End;++I){auto P=L.Panels[I];P.Id=Id++;P.Transform=P.Transform*Turn;L.Panels.Add(MoveTemp(P));}
    };
    auto Route=[&](const TArray<FVector>& Points,TArray<TArray<FVector>>* Family=nullptr)
    {
        L.RoomAccessRoutes.Add(Points);TArray<FVector> Mate;for(const auto& P:Points)Mate.Add(Turn.TransformPosition(P));
        L.RoomAccessRoutes.Add(MoveTemp(Mate));
        if(Family){Family->Add(L.RoomAccessRoutes.Last(1));Family->Add(L.RoomAccessRoutes.Last());}
        return L.RoomAccessRoutes.Num()-2;
    };
    auto Space=[&](FVector2D Center,FVector2D Half,float Yaw,EERInteriorKind Kind,uint8 Walls,float Height,const TArray<FVector>& Doors,float Floor=0)
    {
        if(Half.X<140 || Half.Y<140)return;
        FERLayoutInterior S;S.Frame=FTransform(FRotator(0,Yaw,0),FVector(Center,Floor));S.Half=Half;S.Kind=Kind;S.Walls=Walls;S.Height=Height;S.Doors=Doors;
        AddInteriorPair(L,MoveTemp(S));
    };

    const float Deck=R.StoreyHeight,ShopHeight=R.StoreyHeight;

    // Solid mass (MassRuns); fields keep only their outcrops.
    const auto Open=Grid.Open();
    TArray<FRect> Floors;for(const auto& Room:Rooms)Floors.Add(Room.Floor);
    const FRect Court=Grid.Base(0);
    FRandomStream LotStream(int32(HashCombine(uint32(C.Seed),0x4c4f5453u)));
    FRandomStream OtherLotStream(int32(HashCombine(uint32(C.Seed),0x4d415353u)));
    for(const FRun& Run:MassRuns(Open,Floors,Kept,HX,HY))
    {
        const FVector Min(Run.Min,0),Max(Run.Max,0);
        if(Style.Fields && Run.Kind==1)continue; // FieldRocks below.
        // Yards: a strip between ways is a wall, a wider block a closed building.
        const bool Thin=Style.ThinMass<=0 || FMath::Min(Max.X-Min.X,Max.Y-Min.Y)<=Style.ThinMass;
        const float H=Run.Kind==2 ? Deck:(Run.Kind==1 && Style.MassHeight>0 && Thin ? Style.MassHeight:
            R.StoreyHeight*float(Run.Kind==1 && Style.MassHeight>0 ? Random.RandRange(1,2):Random.RandRange(2,3)));
        if (OfflinePreview && Run.Kind==1)
        {
            // Both sides use their own street fronts, with a solid core even when a lot
            // has no exposed corner. Building collision follows the fronts on each side.
            const FRun Other{-Run.Max,-Run.Min,Run.Kind};
            for (const FRun& Lot : {Run,Other})
            {
                auto& Stream=Lot.Min.Y<0 ? LotStream:OtherLotStream;
                if (ShapeAlleyLot(L,Lot,Open,H,Alley,Stream,Turn,true,false)) continue;
                Fixed(FVector((Lot.Min+Lot.Max)*.5,H*.5),FVector(Lot.Max-Lot.Min,H),Style.Mass,false);
                L.InaccessibleGround.Emplace(FVector(Lot.Min,0),FVector(Lot.Max,H));
            }
            continue;
        }
        if(C.AlleysArchive && Run.Kind==1 && ShapeAlleyLot(L,Run,Open,H,Alley,LotStream,Turn,false,true))continue;
        // A shop keeps the building over it: the mass starts at its ceiling and the floor stays open.
        const float Z0=Run.Kind==3 ? ShopHeight:0.f;
        Fixed(FVector((Min+Max)*.5)+FVector(0,0,(Z0+H)*.5),FVector(Max-Min)+FVector(0,0,H-Z0),Run.Kind==1 ? Style.Mass:EERBlockMaterial::Brick,true);
        if(Run.Kind==3)continue;
        const FBox Box(Min,Max+FVector(0,0,H));L.InaccessibleGround.Add(Box);L.InaccessibleGround.Add(Box.TransformBy(Turn));
    }
    if(Style.Fields)FieldRocks(MassRuns(Open,Floors,Kept,HX,HY),Open,Floors,Court,HX,HY,Field,[&](FVector2D Min,FVector2D Max,int32 Kind)
    {
        const float H=Kind==2 ? FieldLowRock*Random.FRandRange(.9f,1.f):Style.MassHeight*Random.FRandRange(.8f,1.f);
        Fixed(FVector((Min+Max)*.5,H*.5),FVector(Max-Min,H),Style.Mass,true);
        const FBox Box(FVector(Min,0),FVector(Max,H));L.InaccessibleGround.Add(Box);L.InaccessibleGround.Add(Box.TransformBy(Turn));
    });
    // Perimeter walls like the other Town families: the backdrop stands behind them.
    Fixed({-HX-20,0,700},{40,HY*2+80,1400},Style.Envelope,true);
    Fixed({0,-HY-20,700},{HX*2,40,1400},Style.Envelope==EERBlockMaterial::Brick ? EERBlockMaterial::Concrete:Style.Envelope,true);

    if(C.AlleysArchive)
    {
        FVector2D GradeA=FVector2D::ZeroVector,GradeB=GradeA;
        float GradeWidth=0;
        struct FStreetRun { FVector2D A, B; float Width; };
        TArray<FStreetRun> StreetRuns;
        for(int32 I=0;I<Plan.Edges.Num();++I)
        {
            const auto& Edge=Plan.Edges[I];
            if((Edge.Kind!=EERPlanEdgeKind::Street && Edge.Kind!=EERPlanEdgeKind::Alley) || Plan.Nodes[Edge.A].Role==EERPlanRole::Base ||
                Plan.Nodes[Edge.B].Role==EERPlanRole::Base || Plan.MateEdge(I)<I)continue;
            const auto& Path=Routes.Routes[I];
            for(int32 First=0;First+1<Path.Num();)
            {
                int32 Last=First+1;
                const FIntPoint Step=Path[Last]-Path[First];
                while(Last+1<Path.Num() && Path[Last+1]-Path[Last]==Step)++Last;
                const FVector2D A=Grid.At(Path[First]),B=Grid.At(Path[Last]);
                First=Last;
                const float Width=Grid.Width(Edge.Kind);
                if (OfflinePreview && Width >= 800 && FVector2D::DistSquared(A,B) >= FMath::Square(1650.))
                    StreetRuns.Add({A,B,Width});
                if(Width>GradeWidth || (Width==GradeWidth && FVector2D::DistSquared(A,B)>FVector2D::DistSquared(GradeA,GradeB)))
                {GradeA=A;GradeB=B;GradeWidth=Width;}
            }
        }
        if(GradeWidth<=0)return Reject(TEXT("no open approach for street grade"));
        const FVector2D Axis=(GradeB-GradeA).GetSafeNormal();
        const double HalfRun=FVector2D::Distance(GradeA,GradeB)*.5;
        const FVector2D Middle=(GradeA+GradeB)*.5;
        L.TerrainCell=50;
        const int32 HalfColumns=FMath::CeilToInt32((HX+20)/L.TerrainCell),HalfRows=FMath::CeilToInt32((HY+20)/L.TerrainCell);
        L.TerrainColumns=2*HalfColumns+1;L.TerrainOrigin=FVector2D(-HalfColumns,-HalfRows)*L.TerrainCell;
        L.TerrainHeights.Init(0,L.TerrainColumns*(2*HalfRows+1));
        // A flat margin keeps junctions and shop thresholds at the surrounding floor height.
        auto Height=[&](FVector2D Offset)
        {
            const double Along=HalfRun-200.-FMath::Abs(FVector2D::DotProduct(Offset,Axis));
            const double Across=GradeWidth*.5-45-FMath::Abs(FVector2D::CrossProduct(Offset,Axis));
            return FMath::Clamp(FMath::Min(Along*.25,Across*(OfflinePreview ? .55 : .36)),0.,OfflinePreview ? 240. : 135.);
        };
        // Recess a separate pair of streets. Keeping the approaches apart leaves the
        // doors, spawn courts and ladder junctions on their own level foundations.
        StreetRuns.StableSort([](const FStreetRun& A,const FStreetRun& B)
        {
            return FVector2D::DistSquared(A.A,A.B)>FVector2D::DistSquared(B.A,B.B);
        });
        auto GradeBounds=[](FVector2D A,FVector2D B,double EndInset,double HalfWidth)
        {
            const FVector2D Axis=(B-A).GetSafeNormal();
            const FVector2D Side=FVector2D(FMath::Abs(Axis.Y),FMath::Abs(Axis.X))*HalfWidth;
            A+=Axis*EndInset;
            B-=Axis*EndInset;
            return FBox2D(FVector2D::Min(A,B)-Side,FVector2D::Max(A,B)+Side);
        };
        const FBox2D RaisedBounds=GradeBounds(GradeA,GradeB,200,GradeWidth*.5-45);
        const double RecessEndInset=GradeWidth*.5+25;
        TOptional<FStreetRun> Lower;
        for (const FStreetRun& Run : StreetRuns)
        {
            const FBox2D Limits=GradeBounds(Run.A,Run.B,RecessEndInset,Run.Width*.5-100);
            if (!Limits.Intersect(RaisedBounds) &&
                !Limits.Intersect(FBox2D(-RaisedBounds.Max,-RaisedBounds.Min)) &&
                !Limits.Intersect(FBox2D(-Limits.Max,-Limits.Min)))
            {
                Lower=Run;
                break;
            }
        }
        if (OfflinePreview && !Lower.IsSet()) return Reject(TEXT("no separate street for recessed grade"));
        auto Depth=[&](FVector2D P)
        {
            if (!Lower.IsSet()) return 0.;
            const FVector2D Run=Lower->B-Lower->A;
            const FVector2D Along=Run.GetSafeNormal();
            const FVector2D Offset=P-(Lower->A+Lower->B)*.5;
            const double EndClearance=Run.Size()*.5-RecessEndInset-FMath::Abs(Offset|Along);
            const double SideClearance=Lower->Width*.5-100-FMath::Abs(FVector2D::CrossProduct(Along,Offset));
            return FMath::Clamp(FMath::Min(EndClearance*.29,SideClearance*.45),0.,185.);
        };
        for(int32 J=0;J<L.TerrainHeights.Num();++J)
        {
            const FVector2D P=L.TerrainOrigin+FVector2D(J%L.TerrainColumns,J/L.TerrainColumns)*L.TerrainCell;
            const double Raised=FMath::Max(Height(P-Middle),Height(-P-Middle));
            L.TerrainHeights[J]=int16(FMath::RoundToInt32(Raised-FMath::Max(Depth(P),Depth(-P))));
        }
        L.GradedTerrain=true;
        if (OfflinePreview)
        {
            // Place a walking stair beside the graded street. Its caps cover the local
            // grade while keeping each riser below the default 30 cm automatic step.
            constexpr double Tread = 50;
            constexpr double Width = 140;
            const FVector2D Side(-Axis.Y, Axis.X);
            const FVector2D Foot = GradeA + Axis * 200 + Side * 135;
            const int32 Count = FMath::FloorToInt32(FMath::Min(600., HalfRun - 300.) / Tread);
            TArray<FVector> Flight{FVector(Foot - Axis * 70, 100)};
            for (int32 Step = 0; Step < Count; ++Step)
            {
                const FVector2D Center = Foot + Axis * ((Step + .5) * Tread);
                const double Top = (Step + 1) * Tread * .25 + 2;
                const FVector Size = FMath::Abs(Axis.X) > .5 ? FVector(Tread, Width, Top) : FVector(Width, Tread, Top);
                Fixed(FVector(Center, Top * .5), Size, EERBlockMaterial::Concrete, true, true);
                Flight.Emplace(Center, Top + 100);
            }
            if (Count > 0)
            {
                const FVector2D Exit = Foot + Axis * (Count * Tread + 80);
                Flight.Emplace(Exit, GroundHeight(L, Exit) + 100);
                L.StairRoutes.Add(Flight);
                TArray<FVector> Mate;
                for (const FVector& Point : Flight) Mate.Add(Turn.TransformPosition(Point));
                L.StairRoutes.Add(MoveTemp(Mate));
            }
        }

    }

    // A cut corner opens a junction to one side. Bring its approaches together toward
    // that opening, leaving the base courts and the feet of vertical links in place.
    TArray<FVector2D> Junctions;
    for(const auto& N:Plan.Nodes)Junctions.Add(Grid.At(N));
    if(C.AlleysArchive)for(int32 I=0;I<Plan.Nodes.Num();++I)
    {
        const auto& N=Plan.Nodes[I];
        if((!OfflinePreview && N.Mate<=I) || N.Level!=EERPlanLevel::Ground || N.Role==EERPlanRole::Base || N.Role==EERPlanRole::Exit)continue;
        int32 WaysIn=0;
        bool Climb=false;
        for(const auto& Edge:Plan.Edges)if(Edge.A==I || Edge.B==I)
        {
            if(Plan.Walkable(Edge))++WaysIn;
            Climb|=Edge.Kind==EERPlanEdgeKind::Climb;
        }
        if(WaysIn<2 || Climb)continue;
        const double H=Grid.NodeHalf(I);
        double Nearest=2.5*H+300.;
        FVector2D Toward=FVector2D::ZeroVector;
        for(const auto& Lot:L.InaccessibleGroundPolygons)
        {
            if(Lot.Num()!=5)continue;
            const FVector2D Lip((Lot[0]+Lot.Last())*.5);
            const FVector2D Delta=Lip-Grid.At(N);
            const double Dist=Delta.Size();
            if(Dist<Nearest){Nearest=Dist;Toward=Delta.GetSafeNormal();}
        }
        Junctions[I]+=Toward*FMath::Min(OfflinePreview ? 340.:220.,H*(OfflinePreview ? .48:.38));
        if(!OfflinePreview)Junctions[N.Mate]=-Junctions[I];
    }
    TOptional<ERLayoutQueries::FLayoutSolids> Frontages;
    if(OfflinePreview)Frontages.Emplace(L);
    // Shop doors, both halves: street furniture keeps clear of them.
    TArray<FVector> ShopDoors;
    for(const auto& Shop:Kept)if(!Shop.Alcove){const FVector Door(Shop.Point((Shop.U0()+Shop.U1())*.5,Shop.Front),0);ShopDoors.Add(Door);ShopDoors.Add(Turn.TransformPosition(Door));}
    // Ground edges: routes, roofs over covered passages, boards across breaches, furnished streets.
    L.PlanEdgeRoutes.Init(INDEX_NONE,Plan.Edges.Num());
    for(int32 I=0;I<Plan.Edges.Num();++I)
    {
        const auto& E=Plan.Edges[I];const auto& Path=Routes.Routes[I];
        const int32 M=Plan.MateEdge(I);
        if(Path.Num()<2 || (!OfflinePreview && M!=INDEX_NONE && M<I))continue;
        const float W=Grid.Width(E.Kind),Z=E.Kind==EERPlanEdgeKind::Covered ? 112.f:100.f;
        if(E.Kind==EERPlanEdgeKind::Breach)
        {
            // Boards across the middle of the passage: closed on the intact map, shot open in play.
            const FVector2D A=Grid.At(Path[0]),B=Grid.At(Path.Last()),Mid=(A+B)*.5;
            const bool AlongX=FMath::Abs(B.X-A.X)>FMath::Abs(B.Y-A.Y);
            const FVector Start=AlongX ? FVector(Mid.X,Mid.Y-W*.5,0):FVector(Mid.X-W*.5,Mid.Y,0);
            Wall(Start,W,AlongX ? 90.f:0.f,R.StoreyHeight,EERBlockMaterial::Wood,{});
            L.FeatureNames.AddUnique(TEXT("Planned.Breach"));
            continue;
        }
        // Every grid point of the run, so each street has a middle that Town keeps hidden from the
        // starts; streets out of a base court are its exits and stay out of that set.
        TArray<FVector> Points;
        for(int32 J=0;J<Path.Num();++J)
        {
            if(J>0 && Path.Num()==2)Points.Emplace((Grid.At(Path[0])+Grid.At(Path[1]))*.5,Z);
            Points.Emplace(Grid.At(Path[J]),Z);
        }
        if(C.AlleysArchive && (E.Kind==EERPlanEdgeKind::Alley || E.Kind==EERPlanEdgeKind::Street))
        {
            TArray<FVector> Rounded;
            Rounded.Add(Points[0]);
            for(int32 J=1;J+1<Points.Num();++J)
            {
                const FVector In=Points[J]-Points[J-1],Outward=Points[J+1]-Points[J];
                const FVector U=In.GetSafeNormal(),V=Outward.GetSafeNormal();
                if(FMath::Abs(U|V)>.01){Rounded.Add(Points[J]);continue;}
                const double Reach=FMath::Min3(double(W)*.55,In.Size()*.37,Outward.Size()*.37);
                Rounded.Add(Points[J]-U*Reach);
                Rounded.Add(Points[J]+(V-U)*Reach*.25);
                Rounded.Add(Points[J]+V*Reach);
            }
            Rounded.Add(Points.Last());
            Points=MoveTemp(Rounded);
        }
        if(C.AlleysArchive)
        {
            // Leave the straight frontage before the square. A fixed outer point on
            // each approach keeps doors and the through-width along the street intact.
            const int32 FirstNode=FVector2D(Points[0]).Equals(Grid.At(Plan.Nodes[E.A]),1) ? E.A:E.B;
            const int32 LastNode=FirstNode==E.A ? E.B:E.A;
            const FVector OldFirst=Points[0],OldLast=Points.Last();
            if(!Junctions[FirstNode].Equals(FVector2D(OldFirst),1))
            {
                const FVector Leg=Points[1]-OldFirst;
                Points.Insert(OldFirst+Leg.GetSafeNormal()*FMath::Min(600.,Leg.Size()*.36),1);
                Points[0]=FVector(Junctions[FirstNode],Z);
            }
            if(!Junctions[LastNode].Equals(FVector2D(OldLast),1))
            {
                const FVector Leg=Points[Points.Num()-2]-OldLast;
                Points.Insert(OldLast+Leg.GetSafeNormal()*FMath::Min(600.,Leg.Size()*.36),Points.Num()-1);
                Points.Last()=FVector(Junctions[LastNode],Z);
            }
        }
        const bool FromBase=Plan.Nodes[E.A].Role==EERPlanRole::Base || Plan.Nodes[E.B].Role==EERPlanRole::Base;
        if (OfflinePreview && !FromBase && E.Kind!=EERPlanEdgeKind::Covered)
        {
            // Follow the open cross-section of each frontage. Leave the graded spans
            // and stair approaches on their authored axes.
            TArray<FVector> StreetLine{Points[0]};
            for(int32 J=1;J<Points.Num();++J)
            {
                const FVector A=Points[J-1],B=Points[J];
                const FVector Mid=(A+B)*.5;
                const FVector Side=FVector::CrossProduct(FVector::UpVector,B-A).GetSafeNormal();
                if(FVector::Dist2D(A,B)>=950 && FMath::Abs(GroundHeight(L,FVector2D(Mid)))<1)
                {
                    auto Clearance=[&](const FVector& Direction)
                    {
                        double Distance=0;
                        for(double D=50;D<=W*.75;D+=50)
                        {
                            if(!Frontages->PawnClear(Mid,Mid+Direction*D))break;
                            Distance=D;
                        }
                        return Distance;
                    };
                    const double Offset=FMath::Clamp((Clearance(Side)-Clearance(-Side))*.5,-165.,165.);
                    const FVector Bend=Mid+Side*Offset;
                    if(FMath::Abs(Offset)>=50 && Frontages->PawnClear(A,Bend) && Frontages->PawnClear(Bend,B))
                        StreetLine.Add(Bend);
                }
                StreetLine.Add(B);
            }
            Points=MoveTemp(StreetLine);
        }

        auto* Family=E.Kind==EERPlanEdgeKind::Covered ? &L.TownInteriorRoutes:(FromBase ? nullptr:&L.TownStreetRoutes);
        if (OfflinePreview)
        {
            L.PlanEdgeRoutes[I]=L.RoomAccessRoutes.Add(Points);
            if(Family)Family->Add(Points);
            if(M!=INDEX_NONE && M<I)continue; // Roofs and furnishings still use the original paired kits.
        }
        else
        {
            const int32 Index=Route(Points,Family);
            L.PlanEdgeRoutes[I]=Index;if(M!=INDEX_NONE)L.PlanEdgeRoutes[M]=Index+1;
        }
        for(int32 J=1;J<Path.Num();++J)
        {
            const FVector2D A=Grid.At(Path[J-1]),B=Grid.At(Path[J]),Mid=(A+B)*.5;
            const double Run=FVector2D::Distance(A,B);const float Yaw=FMath::Abs(B.X-A.X)>FMath::Abs(B.Y-A.Y) ? 0.f:90.f;
            TArray<FVector> Doors{FVector(A,0),FVector(B,0)};
            const FBox2D Lane=FBox2D(FVector2D::Min(A,B),FVector2D::Max(A,B)).ExpandBy(W*.5+50);
            for(const auto& Door:ShopDoors)if(Lane.IsInside(FVector2D(Door)))Doors.Add(Door);
            if(E.Kind==EERPlanEdgeKind::Covered)
            {
                Fixed(FVector(Mid,R.StoreyHeight+10),Yaw==0 ? FVector(Run+W,W,20):FVector(W,Run+W,20),EERBlockMaterial::Concrete,M!=I,true);
                Space(Mid,FVector2D(Run*.5-W*.5-20,W*.5-15),Yaw,Random.RandRange(0,1) ? EERInteriorKind::Shop:EERInteriorKind::Home,1|4,R.StoreyHeight-10,Doors);
            }
            else if(E.Kind==EERPlanEdgeKind::Street && !(C.AlleysArchive && FMath::Abs(GroundHeight(L,Mid))>1))Space(Mid,FVector2D(Run*.5-W*.5-40,W*.5-10),Yaw,EERInteriorKind::Street,1|4,400,Doors);
        }
        L.FeatureNames.AddUnique(E.Kind==EERPlanEdgeKind::Covered ? TEXT("Planned.Covered"):(E.Kind==EERPlanEdgeKind::Alley ? TEXT("Planned.Alley"):TEXT("Planned.Street")));
    }
    // Nodes: a lintel marks each choke, the middle is a furnished court.
    for(int32 I=0;I<Plan.Nodes.Num();++I)
    {
        const auto& N=Plan.Nodes[I];
        if(N.Level!=EERPlanLevel::Ground || (N.Team!=0 && !(N.Team==INDEX_NONE && N.Mate>=I)))continue;
        const FVector2D P=Grid.At(N);const float H=Grid.NodeHalf(I);const bool Pair=N.Mate!=I;
        if(N.Role==EERPlanRole::Choke)
        {
            // A climb meets the edge of this square at storey height. Its doorway
            // already marks the choke; a second lintel would roof over the ladder.
            const bool HasClimb=Plan.Edges.ContainsByPredicate([&](const FERPlanEdge& E)
                {return E.Kind==EERPlanEdgeKind::Climb && (E.A==I || E.B==I);});
            if(!HasClimb)Fixed(FVector(P,R.StoreyHeight-20),FVector(H*2,H*2,40),EERBlockMaterial::Brick,Pair);
            L.FeatureNames.AddUnique(TEXT("Planned.Choke"));
        }
        if(N.Role==EERPlanRole::Mid)
        {
            Space(P,FVector2D(H-40),0,EERInteriorKind::Court,0,400,{FVector(P+FVector2D(H,0),0),FVector(P-FVector2D(H,0),0),FVector(P+FVector2D(0,H),0),FVector(P-FVector2D(0,H),0)});
            L.FeatureNames.AddUnique(TEXT("Planned.Mid"));
        }
        if(N.Role==EERPlanRole::Plaza)
        {
            Space(P,FVector2D(H-40),0,EERInteriorKind::Court,0,400,{FVector(P+FVector2D(H,0),0),FVector(P-FVector2D(H,0),0),FVector(P+FVector2D(0,H),0),FVector(P-FVector2D(0,H),0)});
            L.FeatureNames.AddUnique(TEXT("Planned.Plaza"));
        }
    }
    // Where each plan node's routes meet: ground nodes on their square, a raised room at the
    // west end of its floor route, where its ladder lands; the mate room by the half-turn.
    // A ground node owns its square, a base its whole court, up to head height.
    L.PlanNodePositions.Init(FVector::ZeroVector,Plan.Nodes.Num());L.PlanNodeAreas.Init(FBox(ForceInit),Plan.Nodes.Num());
    for(int32 I=0;I<Plan.Nodes.Num();++I)
    {
        const auto& N=Plan.Nodes[I];if(N.Level!=EERPlanLevel::Ground)continue;
        L.PlanNodePositions[I]=FVector(Junctions[I],100);
        const FRect Owned=N.Role==EERPlanRole::Base ? Grid.Base(N.Team):FRect{Grid.At(N)-FVector2D(Grid.NodeHalf(I)),Grid.At(N)+FVector2D(Grid.NodeHalf(I))};
        L.PlanNodeAreas[I]=FBox(FVector(Owned.Min,0),FVector(Owned.Max,250));
    }
    for(const auto& Room:Rooms)
    {
        const FVector Landing(Room.Floor.Min.X+60,(Room.Floor.Min.Y+Room.Floor.Max.Y)*.5,Deck+100);
        L.PlanNodePositions[Room.Node]=Landing;
        if(Plan.Nodes[Room.Node].Mate!=INDEX_NONE)L.PlanNodePositions[Plan.Nodes[Room.Node].Mate]=Turn.TransformPosition(Landing);
    }
    // Raised rooms: walls with a doorway over each ladder, a roof, a route across the floor.
    for(const auto& Room:Rooms)
    {
        const FRect& F=Room.Floor;const double Y=(F.Min.Y+F.Max.Y)*.5;
        Fixed(FVector((F.Min+F.Max)*.5,Deck+310),FVector(F.Max.X-F.Min.X,F.Max.Y-F.Min.Y,20),EERBlockMaterial::Concrete,true,true);
        for(const bool West:{true,false})
        {
            const double X=West ? F.Min.X:F.Max.X;
            const FBox2D Door(FVector2D(RoomHalf-R.DoorWidth*.5,0),FVector2D(RoomHalf+R.DoorWidth*.5,230));
            Wall(FVector(X,F.Min.Y,Deck),float(F.Max.Y-F.Min.Y),90,300,EERBlockMaterial::Brick,{Door});
            // The ladder stands on the lane's floor against the block, facing away from it.
            const FVector Outward(West ? -1:1,0,0);
            const FTransform Frame(FRotator(0,West ? 180:0,0),FVector(X,Y,0)+Outward*16);
            for(const float Side:{-42.f,42.f})
                Fixed(Frame.TransformPositionNoScale(FVector(0,Side,(Deck+110)*.5)),FVector(8,8,Deck+110),EERBlockMaterial::Metal,true);
            for(double Z=25;Z<Deck;Z+=25)Fixed(Frame.TransformPositionNoScale(FVector(0,0,Z)),FVector(6,82,6),EERBlockMaterial::Metal,true);
            L.Ladders.Add({Frame,Deck+5,Deck});L.Ladders.Add({Frame*Turn,Deck+5,Deck});
        }
        Route({FVector(F.Min.X+60,Y,Deck+100),FVector(F.Max.X-60,Y,Deck+100)});
        Space((F.Min+F.Max)*.5,FVector2D((F.Max.X-F.Min.X)*.5-80,RoomHalf-20),0,EERInteriorKind::Home,1|4,280,
            {FVector(F.Min.X,Y,Deck),FVector(F.Max.X,Y,Deck)},Deck);
        L.FeatureNames.AddUnique(TEXT("Planned.Vantage"));
    }

    // Shops: a front with a door and a storefront on the street, a short way in, a furnished floor.
    // A yard behind a shop is entered through a door in the shop's back wall.
    for(const auto& Shop:Kept)
    {
        if(Shop.Alcove)continue;
        const double Length=Shop.U1()-Shop.U0(),Middle=(Shop.U0()+Shop.U1())*.5,Back=Shop.Back();
        const double Inside=(Back-Shop.Front)*Shop.Side,Yard=Shop.Depth()-Inside;
        const float Yaw=Shop.AlongX ? 0.f:90.f;
        // The panel grows along local +Y: world +Y at yaw 0, world -X at yaw 90. Keep each wall inside the shop.
        auto Face=[&](double At,bool Front)
        {
            const bool Ahead=(Shop.Side>0)==Front;
            return Shop.AlongX ? (Ahead ? At:At-5):(Ahead ? At+5:At);
        };
        const float DoorAt=float(Length*.5);
        const FBox2D Door(FVector2D(DoorAt-R.DoorWidth*.5,0),FVector2D(DoorAt+R.DoorWidth*.5,260));
        Wall(FVector(Shop.Point(Shop.U0(),Face(Shop.Front,true)),0),float(Length),Yaw,ShopHeight,EERBlockMaterial::Brick,{Door},
            FVector2D(DoorAt+R.DoorWidth*.5+40,float(Length)-40));
        const FVector FrontDoor(Shop.Point(Middle,Shop.Front),0),BackDoor(Shop.Point(Middle,Back),0);
        TArray<FVector> Way{FVector(Shop.Point(Middle,Shop.Centre),100),FVector(Shop.Point(Middle,Shop.Front+Shop.Side*60),100)};
        if(Shop.Yard)
        {
            Wall(FVector(Shop.Point(Shop.U0(),Face(Back,false)),0),float(Length),Yaw,ShopHeight,EERBlockMaterial::Brick,{Door});
            Way.Emplace(Shop.Point(Middle,Back+Shop.Side*60),100);Way.Emplace(Shop.Point(Middle,Back+Shop.Side*Yard*.5),100);
        }
        else Way.Emplace(Shop.Point(Middle,Shop.Front+Shop.Side*Inside*.5),100);
        Route(Way);
        // Local walls that back furniture: every side but those with a door.
        const bool FrontAtMinusY=Shop.AlongX ? Shop.Side>0:Shop.Side<0;
        const uint8 Closed=FrontAtMinusY ? (2|4|8):(1|2|8);
        auto Centre=[&](const FRect& Q){return (Q.Min+Q.Max)*.5;};
        Space(Centre(Shop.Part(Shop.Front,Back)),FVector2D(Length*.5-30,Inside*.5-30),Yaw,Random.RandRange(0,1) ? EERInteriorKind::Shop:EERInteriorKind::Home,
            Shop.Yard ? (2|8):Closed,ShopHeight-10,Shop.Yard ? TArray<FVector>{FrontDoor,BackDoor}:TArray<FVector>{FrontDoor});
        L.FeatureNames.AddUnique(TEXT("Planned.Shop"));
        if(!Shop.Yard)continue;
        Space(Centre(Shop.Part(Back,Shop.Front+Shop.Side*Shop.Depth())),FVector2D(Length*.5-30,Yard*.5-30),Yaw,EERInteriorKind::Court,Closed,400,{BackDoor});
        L.FeatureNames.AddUnique(TEXT("Planned.Yard"));
    }
    // Secondary spawn pockets stay out of shops and yards and near their own base.
    for(const auto& Shop:Kept)
    {
        if(Shop.Alcove)continue;
        const FBox Pocket(FVector(Shop.Floor.Min,0),FVector(Shop.Floor.Max,ShopHeight));
        L.SpawnPocketExcluded.Add(Pocket);L.SpawnPocketExcluded.Add(Pocket.TransformBy(Turn));
    }
    L.SpawnPocketReach=.25;L.SpawnPocketJoinReach=.30;

    // Base courts: ten starts against the back, a screen in front, a way round each end.
    const FVector2D Base=Grid.At(Plan.Nodes[Plan.Base(0)]);
    for(int32 I=0;I<10;++I)
    {
        const FVector P(Base.X-200+(I%5)*100,Base.Y-700+(I/5)*120,100);
        L.AlphaSpawns.Emplace(FRotator(0,90,0),P);L.OmegaSpawns.Emplace(FRotator(0,-90,0),Turn.TransformPosition(P));
    }
    L.Spawn=L.AlphaSpawns[0].GetLocation();
    Wall(FVector(Base.X-350,Base.Y-330,0),700,0,R.StoreyHeight,EERBlockMaterial::Brick,{});
    // An open field sees into the court through the ways that leave it by its sides: wings run
    // back from both ends of the screen, so a view across the field past an end meets a wing
    // before the starts. The walks round each end stay outside them.
    if(Style.Fields)for(const double X:{-350.,350.})Wall(FVector(Base.X+X,Base.Y-650,0),320,90,R.StoreyHeight,EERBlockMaterial::Brick,{});
    // With wings the walks leave the starts behind the wings' ends.
    const TArray<FVector> Exit=Style.Fields ? TArray<FVector>{L.Spawn,{Base.X-500,Base.Y-740,100},{Base.X-500,Base.Y,100},{Base.X,Base.Y,100}}
        :TArray<FVector>{L.Spawn,{Base.X-500,Base.Y-640,100},{Base.X-500,Base.Y,100},{Base.X,Base.Y,100}};
    const TArray<FVector> OtherExit=Style.Fields ? TArray<FVector>{L.Spawn,{Base.X+500,Base.Y-740,100},{Base.X+500,Base.Y,100},{Base.X,Base.Y,100}}
        :TArray<FVector>{L.Spawn,{Base.X,Base.Y-460,100},{Base.X+500,Base.Y-460,100},{Base.X+500,Base.Y,100},{Base.X,Base.Y,100}};
    Route(Exit);Route(OtherExit);
    L.SpawnExitRoutes={Exit,L.RoomAccessRoutes[L.RoomAccessRoutes.Num()-3],OtherExit,L.RoomAccessRoutes.Last()};

    // Patrol: the direct walk between the bases along the plan.
    TArray<int32> Parent;Parent.Init(INDEX_NONE,Plan.Nodes.Num());
    const int32 Alpha=Plan.Base(0),Omega=Plan.Base(1);Parent[Alpha]=Alpha;TArray<int32> Queue{Alpha};
    for(int32 Q=0;Q<Queue.Num();++Q)for(int32 I=0;I<Plan.Edges.Num();++I)
    {
        const auto& E=Plan.Edges[I];if(!Plan.Walkable(E) || !Plan.OnGround(E) || (E.A!=Queue[Q] && E.B!=Queue[Q]))continue;
        const int32 Other=E.A==Queue[Q] ? E.B:E.A;if(Parent[Other]==INDEX_NONE){Parent[Other]=Queue[Q];Queue.Add(Other);}
    }
    if(Parent[Omega]==INDEX_NONE)return Reject(TEXT("bases apart"));
    TArray<FVector> Patrol;
    for(int32 At=Omega;At!=Alpha;At=Parent[At])
    {
        const int32 From=Parent[At];
        const int32 Edge=Plan.Edges.IndexOfByPredicate([&](const FERPlanEdge& E){return Plan.Walkable(E) && Plan.OnGround(E) && ((E.A==From && E.B==At) || (E.B==From && E.A==At));});
        if(C.AlleysArchive)
        {
            const auto& Way=L.RoomAccessRoutes[L.PlanEdgeRoutes[Edge]];
            const bool Forward=FVector2D(Way[0]).Equals(Junctions[At],1);
            for(int32 J=0;J<Way.Num();++J)
            {
                const FVector P=Forward ? Way[J]:Way[Way.Num()-1-J];
                if(Patrol.IsEmpty() || !FVector2D(Patrol.Last()).Equals(FVector2D(P),1))Patrol.Emplace(P.X,P.Y,100);
            }
            continue;
        }
        TArray<FIntPoint> Path=Routes.Routes[Edge];if(Plan.Edges[Edge].A!=At)Algo::Reverse(Path);
        for(const auto& P:Path)if(Patrol.IsEmpty() || FVector2D(Patrol.Last())!=Grid.At(P))Patrol.Emplace(Grid.At(P),100);
    }
    Algo::Reverse(Patrol);
    if(C.AlleysArchive)
    {
        DrapeRoute(L,Patrol,100);
        // Shop connectors begin at the street centre, even when their doors are level.
        for(auto* Paths:{&L.RoomAccessRoutes,&L.TownStreetRoutes,&L.TownInteriorRoutes})
            for(auto& Path:*Paths)if(!Path.IsEmpty() && Path[0].Z<Deck)
                DrapeRoute(L,Path,Path[0].Z);
    }
    // Town reads the patrol as a closed loop: walk back the same way so the loop closes on itself.
    {TArray<FVector> Back=Patrol;Back.Pop();Algo::Reverse(Back);Patrol.Append(Back);}
    L.Routes={Exit,Patrol,L.RoomAccessRoutes[L.RoomAccessRoutes.Num()-3]};

    ERLayoutQueries::FLayoutSolids Solids(L);
    auto Clear=[&](const TArray<TArray<FVector>>& Paths)
    {
        for(const auto& Path:Paths)for(int32 I=1;I<Path.Num();++I)if(!Solids.PawnClear(Path[I-1],Path[I]))
        {UE_LOG(LogTemp,Warning,TEXT("ER_TOWN_ROUTE_REJECT planned seed=%d from=%s to=%s"),C.Seed,*Path[I-1].ToString(),*Path[I].ToString());return false;}
        return true;
    };
    if(!Clear(L.RoomAccessRoutes) || !Clear({Patrol}))return Reject(TEXT("route blocked"));
    // The walkable ground must be the plan: every way realized, no unplanned join but across fields,
    // read both as a street district and as the template's own layout report reads it.
    if(Style.Fields)L.FeatureNames.AddUnique(TEXT("Planned.Fields"));
    for(const EERMapArchetype Reading:{EERMapArchetype::UrbanTown,Archetype})
    {
        if(Reading==Archetype && Archetype==EERMapArchetype::UrbanTown)continue;
        const auto Policy=ERPlayability::PolicyFor(Reading,Team);
        const auto Graph=ERPlayability::BuildGraph(L,Reading,Policy);
        const auto Fit=ERTacticalPlan::Conformance(Plan,L.PlanNodePositions,L.PlanNodeAreas,Graph,Policy.MergeRadius*2);
        if(!Fit.Conforms(Style.Fields))
        {
            FString Pairs;
            for(int32 I=0;I<Fit.Extra.Num();++I)
            {
                const FIntPoint Pair=Fit.Extra[I];
                Pairs+=FString::Printf(TEXT(" %s%d(%d,%d)-%s%d(%d,%d)"),ERTacticalPlan::RoleName(Plan.Nodes[Pair.X].Role),Pair.X,Plan.Nodes[Pair.X].Col,Plan.Nodes[Pair.X].Row,
                ERTacticalPlan::RoleName(Plan.Nodes[Pair.Y].Role),Pair.Y,Plan.Nodes[Pair.Y].Col,Plan.Nodes[Pair.Y].Row);
                Pairs+=TEXT(" via");
                for(int32 E:Fit.ExtraWalks[I])Pairs+=FString::Printf(TEXT(" %s[%s>%s]"),*Graph.Edges[E].Source,*Graph.Nodes[Graph.Edges[E].A].Position.ToCompactString(),*Graph.Nodes[Graph.Edges[E].B].Position.ToCompactString());
            }
            UE_LOG(LogTemp,Log,TEXT("ER_PLANNED_CONFORMANCE seed=%d team=%d unmatched=%d missing=%d unplanned=%d ways=%d/%d extra=%s"),
                C.Seed,Team,Fit.Unmatched.Num(),Fit.Missing.Num(),Fit.Extra.Num(),Fit.RealizedWays,Fit.PlannedWays,*Pairs);
            return Reject(TEXT("plan conformance"));
        }
    }
    L.FeatureNames.Insert(TEXT("Planned"),0);
    for(const FName& Rule:Plan.Rules)L.FeatureNames.AddUnique(*FString::Printf(TEXT("Plan.%s"),*Rule.ToString()));
    L.TacticalPlan=MoveTemp(Plan);
    Out=MoveTemp(L);return true;
}
