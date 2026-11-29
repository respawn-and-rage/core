#include "ERTacticalPlan.h"
#include "ERProceduralMap.h"
#include "Algo/Reverse.h"

namespace
{
constexpr int32 MaxRows=8,MaxColumns=4,MaxColumnsV2=8;
// Grammar 2 halves the column pitch up to this team size. Beyond it Planned Town cannot hold the
// open-ground budget inside 240m on narrow blocks: shops and yards need the coarse grid.
constexpr int32 FineGridMaxTeam=12;
constexpr float StepCm=500,UpperCm=350;

// Integer stream: plan choices never depend on floating point.
struct FPlanRng
{
    uint32 State;
    explicit FPlanRng(uint32 Seed):State(Seed ? Seed:0x9e3779b9u){}
    uint32 Next(){State^=State<<13;State^=State>>17;State^=State<<5;return State;}
    int32 Below(int32 N){return N>0 ? int32(Next()%uint32(N)):0;}
    bool Chance(int32 Num,int32 Den){return Below(Den)<Num;}
    template<typename T> const T& Pick(const TArray<T>& Items){return Items[Below(Items.Num())];}
};
uint32 Mix(uint32 H,uint32 V){return HashCombineFast(H,V*0x9e3779b1u+0x7f4a7c15u);}

bool Ground(const FERPlanNode& N){return N.Level==EERPlanLevel::Ground;}
bool Fixed(const FERPlanNode& N){return N.Role==EERPlanRole::Base || N.Role==EERPlanRole::Exit;}
FIntPoint Cell(const FERPlanNode& N){return FIntPoint(N.Col,N.Row);}
bool Linked(const FERTacticalPlan& P,int32 A,int32 B)
{
    return P.Edges.ContainsByPredicate([&](const FERPlanEdge& E){return (E.A==A && E.B==B) || (E.A==B && E.B==A);});
}
int32 Link(FERTacticalPlan& P,int32 A,int32 B,EERPlanEdgeKind Kind)
{
    if(A==B || !P.Nodes.IsValidIndex(A) || !P.Nodes.IsValidIndex(B) || Linked(P,A,B))return INDEX_NONE;
    auto& E=P.Edges.AddDefaulted_GetRef();E.A=A;E.B=B;E.Kind=Kind;
    return P.Edges.Num()-1;
}
int32 AddNode(FERTacticalPlan& P,EERPlanRole NodeRole,int32 Col,int32 Row,EERPlanLevel Level=EERPlanLevel::Ground)
{
    if(P.Find(Col,Row,Level)!=INDEX_NONE)return INDEX_NONE;
    auto& N=P.Nodes.AddDefaulted_GetRef();N.Role=NodeRole;N.Col=Col;N.Row=Row;N.Level=Level;N.Team=Row<0 ? 0:INDEX_NONE;
    return P.Nodes.Num()-1;
}
// An axis node at Col. Under a half-turn its mate sits at -Col and is made with it.
int32 Axis(FERTacticalPlan& Half,int32 Col)
{
    int32 At=Half.Find(Col,0);
    if(At==INDEX_NONE)At=AddNode(Half,EERPlanRole::Lane,Col,0);
    if(Half.Symmetry==EERTemplateSymmetry::HalfTurn && Col!=0 && Half.Find(-Col,0)==INDEX_NONE)AddNode(Half,EERPlanRole::Lane,-Col,0);
    return At;
}
TArray<int32> Degrees(const FERTacticalPlan& P,bool WalkableOnly)
{
    TArray<int32> Out;Out.Init(0,P.Nodes.Num());
    for(const auto& E:P.Edges)if(!WalkableOnly || P.Walkable(E)){++Out[E.A];++Out[E.B];}
    return Out;
}

// Alpha half and axis -> whole plan. Every alpha node gets an omega mate; axis nodes pair
// with themselves under a reflection, and with the node at -Col under a half-turn.
FERTacticalPlan Mirror(const FERTacticalPlan& Half)
{
    FERTacticalPlan P=Half;
    const bool Turn=Half.Symmetry==EERTemplateSymmetry::HalfTurn;
    const int32 Count=Half.Nodes.Num();
    for(int32 I=0;I<Count;++I)
    {
        auto& N=P.Nodes[I];
        if(N.Team==0)
        {
            FERPlanNode M=N;M.Team=1;M.Row=-N.Row;M.Col=Turn ? -N.Col:N.Col;M.Mate=I;
            N.Mate=P.Nodes.Num();P.Nodes.Add(M);
        }
        else N.Mate=Turn ? Half.Find(-N.Col,0,N.Level):I;
    }
    for(int32 I=0;I<Half.Edges.Num();++I)
    {
        const auto& E=Half.Edges[I];
        const int32 A=P.Nodes[E.A].Mate,B=P.Nodes[E.B].Mate;
        if(A==INDEX_NONE || B==INDEX_NONE)continue;
        if(!Linked(P,A,B)){FERPlanEdge M=E;M.A=A;M.B=B;P.Edges.Add(M);}
    }
    return P;
}

int64 Cross(FIntPoint O,FIntPoint A,FIntPoint B){return int64(A.X-O.X)*(B.Y-O.Y)-int64(A.Y-O.Y)*(B.X-O.X);}
bool Within(FIntPoint P,FIntPoint A,FIntPoint B)
{
    return P.X>=FMath::Min(A.X,B.X) && P.X<=FMath::Max(A.X,B.X) && P.Y>=FMath::Min(A.Y,B.Y) && P.Y<=FMath::Max(A.Y,B.Y);
}
bool Meet(FIntPoint A,FIntPoint B,FIntPoint C,FIntPoint D)
{
    const int64 D1=Cross(C,D,A),D2=Cross(C,D,B),D3=Cross(A,B,C),D4=Cross(A,B,D);
    if(((D1>0 && D2<0) || (D1<0 && D2>0)) && ((D3>0 && D4<0) || (D3<0 && D4>0)))return true;
    return (D1==0 && Within(A,C,D)) || (D2==0 && Within(B,C,D)) || (D3==0 && Within(C,A,B)) || (D4==0 && Within(D,A,B));
}
// Ground edges become streets, rooms and walls, so they must not cross or run through
// another node. Climbs, overlooks and anything raised pass over the ground plan.
bool PlanarGround(const FERTacticalPlan& P)
{
    TArray<int32> Ids;
    for(int32 I=0;I<P.Edges.Num();++I)
    {
        const auto& E=P.Edges[I];
        if(E.Kind!=EERPlanEdgeKind::Climb && E.Kind!=EERPlanEdgeKind::Overlook && Ground(P.Nodes[E.A]) && Ground(P.Nodes[E.B]))Ids.Add(I);
    }
    for(int32 I=0;I<Ids.Num();++I)
    {
        const auto& E=P.Edges[Ids[I]];const FIntPoint A=Cell(P.Nodes[E.A]),B=Cell(P.Nodes[E.B]);
        for(int32 V=0;V<P.Nodes.Num();++V)
            if(V!=E.A && V!=E.B && Ground(P.Nodes[V]) && Cross(A,B,Cell(P.Nodes[V]))==0 && Within(Cell(P.Nodes[V]),A,B))return false;
        for(int32 J=I+1;J<Ids.Num();++J)
        {
            const auto& F=P.Edges[Ids[J]];
            const int32 Shared=(E.A==F.A || E.A==F.B) ? E.A:((E.B==F.A || E.B==F.B) ? E.B:INDEX_NONE);
            if(Shared==INDEX_NONE){if(Meet(A,B,Cell(P.Nodes[F.A]),Cell(P.Nodes[F.B])))return false;continue;}
            const FIntPoint S=Cell(P.Nodes[Shared]);
            const FIntPoint U=Cell(P.Nodes[E.A==Shared ? E.B:E.A]),W=Cell(P.Nodes[F.A==Shared ? F.B:F.A]);
            const int64 Dot=int64(U.X-S.X)*(W.X-S.X)+int64(U.Y-S.Y)*(W.Y-S.Y);
            if(Cross(S,U,W)==0 && Dot>0)return false; // Two edges along the same line.
        }
    }
    return true;
}

void Finish(FERTacticalPlan& P,const FERPlanProfile& Pf)
{
    for(auto& E:P.Edges)
    {
        const auto& A=P.Nodes[E.A];const auto& B=P.Nodes[E.B];
        E.Steps=FMath::Max(1,Pf.Steps(FMath::Abs(A.Row-B.Row),FMath::Abs(A.Col-B.Col)));
        if(E.Kind==EERPlanEdgeKind::Climb)E.Steps=1;
        switch(E.Kind)
        {
        case EERPlanEdgeKind::Street:   E.Band=E.Steps>=6 ? EERPlanBand::Long:(E.Steps>=3 ? EERPlanBand::Mid:EERPlanBand::Close);break;
        case EERPlanEdgeKind::Alley:    E.Band=E.Steps>=4 ? EERPlanBand::Mid:EERPlanBand::Close;break;
        case EERPlanEdgeKind::Overlook: E.Band=E.Steps>=6 ? EERPlanBand::Long:EERPlanBand::Mid;break;
        default:                        E.Band=EERPlanBand::Close;break;
        }
    }
}

FString Check(const FERTacticalPlan& Plan,const FERPlanProfile& Pf,bool Final)
{
    const auto& N=Plan.Nodes;
    for(int32 I=0;I<N.Num();++I)
    {
        if(!N.IsValidIndex(N[I].Mate) || N[N[I].Mate].Mate!=I)return TEXT("symmetry");
        for(int32 J=I+1;J<N.Num();++J)if(N[I].Col==N[J].Col && N[I].Row==N[J].Row && N[I].Level==N[J].Level)return TEXT("overlap");
    }
    for(const auto& E:Plan.Edges)
    {
        const int32 A=N[E.A].Mate,B=N[E.B].Mate;
        if(!Plan.Edges.ContainsByPredicate([&](const FERPlanEdge& F){return F.Kind==E.Kind && ((F.A==A && F.B==B) || (F.A==B && F.B==A));}))
            return TEXT("symmetry");
    }
    if(!PlanarGround(Plan))return TEXT("crossing");
    FERPlanEmbedding Routed;
    if(Pf.bRequireEmbedding && !ERTacticalPlan::Embed(Plan,Routed))return TEXT("embedding");
    const int32 Alpha=Plan.Base(0),Omega=Plan.Base(1);
    if(Alpha==INDEX_NONE || Omega==INDEX_NONE)return TEXT("bases");
    const auto Degree=Degrees(Plan,true);
    if(Degree[Alpha]<2)return TEXT("exits");
    for(int32 I=0;I<N.Num();++I)if(Degree[I]<2)return TEXT("dead end");
    for(const auto& E:Plan.Edges)
    {
        const auto& A=N[E.A];const auto& B=N[E.B];
        if(E.Kind==EERPlanEdgeKind::Overlook && (Fixed(A) || Fixed(B)))return TEXT("overlook on a base exit");
        // A breach joins two ways away from the bases: rows near the spawns stay sealed.
        if(E.Kind==EERPlanEdgeKind::Breach && (Fixed(A) || Fixed(B) || FMath::Abs(A.Row)>Pf.Rows-2 || FMath::Abs(B.Row)>Pf.Rows-2))return TEXT("breach near a base");
        if(E.Kind!=EERPlanEdgeKind::Overlook && ((A.Role==EERPlanRole::Vantage && Fixed(B)) || (B.Role==EERPlanRole::Vantage && Fixed(A))))return TEXT("vantage at a base exit");
    }
    const auto G=ERTacticalPlan::ToGraph(Plan,Pf);
    const float Direct=ERPlayability::PathLength(G,{Alpha},{Omega});
    if(Direct<0)return TEXT("connected");
    if(ERPlayability::DisjointPaths(G,{Alpha},{Omega},8)<Pf.MinDisjointPaths)return TEXT("disjoint paths");
    const float Lateral=ERPlayability::LateralPathLength(G,{Alpha},{Omega});
    if(Lateral<0 || Lateral>Direct*Pf.MaxLateralRatio)return TEXT("lateral ratio");
    if(Final)
    {
        bool Close=false,Long=false;
        for(const auto& E:Plan.Edges)if(E.Kind!=EERPlanEdgeKind::Breach){Close|=E.Band==EERPlanBand::Close;Long|=E.Band==EERPlanBand::Long;}
        if(!Close)return TEXT("no close fight");
        if(Pf.bRequireLong && !Long)return TEXT("no long line");
    }
    return FString();
}

// ---- Rewrites on the alpha half. Each returns false when it does not apply. ----

// Cuts a walkable ground edge where it crosses Row; the new node takes the nearest column.
int32 Split(FERTacticalPlan& H,int32 EdgeIndex,int32 Row,EERPlanRole NodeRole)
{
    const FERPlanEdge E=H.Edges[EdgeIndex];
    const auto& A=H.Nodes[E.A];const auto& B=H.Nodes[E.B];
    if(!(FMath::Min(A.Row,B.Row)<Row && Row<FMath::Max(A.Row,B.Row)))return INDEX_NONE;
    const int32 Col=A.Col+((B.Col-A.Col)*(Row-A.Row))/(B.Row-A.Row);
    const int32 W=AddNode(H,NodeRole,Col,Row);
    if(W==INDEX_NONE)return INDEX_NONE;
    H.Edges.RemoveAt(EdgeIndex);
    Link(H,E.A,W,E.Kind);Link(H,W,E.B,E.Kind);
    return W;
}
TArray<int32> LaneEdges(const FERTacticalPlan& H,int32 MinSpan)
{
    TArray<int32> Out;
    for(int32 I=0;I<H.Edges.Num();++I)
    {
        const auto& E=H.Edges[I];const auto& A=H.Nodes[E.A];const auto& B=H.Nodes[E.B];
        if(!H.Walkable(E) || E.Kind==EERPlanEdgeKind::Climb || !Ground(A) || !Ground(B))continue;
        if(A.Role==EERPlanRole::Base || B.Role==EERPlanRole::Base)continue;
        // An edge along the axis is its own mate's twin: changing it alone breaks the pairing.
        if(A.Team==INDEX_NONE && B.Team==INDEX_NONE)continue;
        if(FMath::Abs(A.Row-B.Row)>=MinSpan)Out.Add(I);
    }
    return Out;
}
EERPlanEdgeKind LaneKind(FPlanRng& R){const int32 Roll=R.Below(6);return Roll<3 ? EERPlanEdgeKind::Street:(Roll<5 ? EERPlanEdgeKind::Covered:EERPlanEdgeKind::Alley);}

bool SplitLane(FERTacticalPlan& H,const FERPlanProfile& Pf,FPlanRng& R)
{
    const int32 Base=H.Base(0),ExitRow=-Pf.Rows+1;
    TArray<int32> Free;
    int32 Exits=0;for(const auto& N:H.Nodes)Exits+=N.Role==EERPlanRole::Exit;
    if(Exits>=Pf.MaxExits)return false;
    for(int32 C=-Pf.Columns;C<=Pf.Columns;++C)if(H.Find(C,ExitRow)==INDEX_NONE)Free.Add(C);
    if(Free.IsEmpty())return false;
    const int32 Col=R.Pick(Free);
    const int32 Exit=AddNode(H,EERPlanRole::Exit,Col,ExitRow);
    Link(H,Base,Exit,EERPlanEdgeKind::Street);
    // A new crossing on the centre line adds an independent way under either symmetry;
    // otherwise the lane joins the nearest crossing.
    int32 Target=INDEX_NONE;
    if(H.Find(0,0)==INDEX_NONE && R.Chance(1,2))Target=Axis(H,0);
    else if(H.Symmetry==EERTemplateSymmetry::Mirror && H.Find(Col,0)==INDEX_NONE)Target=Axis(H,Col);
    else
    {
        int32 Best=INDEX_NONE;
        for(int32 I=0;I<H.Nodes.Num();++I)if(H.Nodes[I].Row==0 && Ground(H.Nodes[I]) &&
            (Best==INDEX_NONE || FMath::Abs(H.Nodes[I].Col-Col)<FMath::Abs(H.Nodes[Best].Col-Col)))Best=I;
        Target=Best;
    }
    return Link(H,Exit,Target,LaneKind(R))!=INDEX_NONE;
}
bool ForkLane(FERTacticalPlan& H,const FERPlanProfile& Pf,FPlanRng& R)
{
    const auto Edges=LaneEdges(H,1);if(Edges.IsEmpty())return false;
    const int32 Pick=R.Pick(Edges);
    const FERPlanEdge E=H.Edges[Pick];
    int32 From=H.Nodes[E.A].Row<H.Nodes[E.B].Row ? E.A:E.B,To=From==E.A ? E.B:E.A;
    // Branch one row after the start when the edge is long enough, so the loop has room.
    if(H.Nodes[To].Row-H.Nodes[From].Row>=3){const int32 W=Split(H,Pick,H.Nodes[From].Row+1,EERPlanRole::Lane);if(W!=INDEX_NONE)From=W;}
    const auto& F=H.Nodes[From];const auto& T=H.Nodes[To];
    const int32 Side=R.Chance(1,2) ? 1:-1,Col=F.Col+Side;
    const int32 Row=T.Row-F.Row>=2 ? F.Row+1:F.Row;
    if(FMath::Abs(Col)>Pf.Columns || Row>=0)return false;
    const int32 X=AddNode(H,EERPlanRole::Lane,Col,Row);
    if(X==INDEX_NONE)return false;
    Link(H,From,X,EERPlanEdgeKind::Alley);
    return Link(H,X,To,R.Chance(1,2) ? EERPlanEdgeKind::Covered:EERPlanEdgeKind::Alley)!=INDEX_NONE;
}
bool InsertChoke(FERTacticalPlan& H,const FERPlanProfile&,FPlanRng& R)
{
    const auto Edges=LaneEdges(H,2);
    if(!Edges.IsEmpty())
    {
        const int32 Pick=R.Pick(Edges);const auto& A=H.Nodes[H.Edges[Pick].A];const auto& B=H.Nodes[H.Edges[Pick].B];
        const int32 Lo=FMath::Min(A.Row,B.Row),Hi=FMath::Max(A.Row,B.Row);
        const int32 W=Split(H,Pick,Lo+1+R.Below(Hi-Lo-1),EERPlanRole::Choke);
        if(W==INDEX_NONE)return false;
        for(auto& E:H.Edges)if(E.A==W || E.B==W){E.Kind=EERPlanEdgeKind::Alley;break;}
        return true;
    }
    TArray<int32> Plain;const auto Degree=Degrees(H,true);
    for(int32 I=0;I<H.Nodes.Num();++I)if(H.Nodes[I].Team==0 && H.Nodes[I].Role==EERPlanRole::Lane && Ground(H.Nodes[I]) && Degree[I]==2)Plain.Add(I);
    if(Plain.IsEmpty())return false;
    const int32 W=R.Pick(Plain);H.Nodes[W].Role=EERPlanRole::Choke;
    for(auto& E:H.Edges)if((E.A==W || E.B==W) && H.Walkable(E)){E.Kind=EERPlanEdgeKind::Alley;break;}
    return true;
}
// A lateral link between two neighbouring lanes at one row: a rotation that is not a lane.
bool AddConnector(FERTacticalPlan& H,const FERPlanProfile& Pf,FPlanRng& R,EERPlanEdgeKind Kind,EERPlanRole Mark)
{
    const int32 Deepest=Kind==EERPlanEdgeKind::Breach ? -(Pf.Rows-2):-Pf.Rows+2;
    if(Deepest>-1)return false;
    const int32 Row=Deepest+R.Below(-Deepest);
    struct FCut{int32 Col,Node,Edge;};
    TArray<FCut> Cuts;
    for(int32 I=0;I<H.Nodes.Num();++I)
    {
        const auto& N=H.Nodes[I];
        if(N.Row==Row && N.Team==0 && Ground(N) && !Fixed(N))Cuts.Add({N.Col,I,INDEX_NONE});
    }
    for(int32 I=0;I<H.Edges.Num();++I)
    {
        const auto& E=H.Edges[I];const auto& A=H.Nodes[E.A];const auto& B=H.Nodes[E.B];
        if(!H.Walkable(E) || E.Kind==EERPlanEdgeKind::Climb || !Ground(A) || !Ground(B))continue;
        if(FMath::Min(A.Row,B.Row)<Row && Row<FMath::Max(A.Row,B.Row))
            Cuts.Add({A.Col+((B.Col-A.Col)*(Row-A.Row))/(B.Row-A.Row),INDEX_NONE,I});
    }
    Cuts.Sort([](const FCut& X,const FCut& Y){return X.Col<Y.Col;});
    TArray<int32> Pairs;
    for(int32 I=1;I<Cuts.Num();++I)if(Cuts[I].Col>Cuts[I-1].Col && Cuts[I].Col-Cuts[I-1].Col<=2)Pairs.Add(I);
    if(Pairs.IsEmpty())return false;
    const int32 I=R.Pick(Pairs);
    FCut Left=Cuts[I-1],Right=Cuts[I];
    // Splitting the left edge shifts the right edge index when it came later.
    auto Materialize=[&](FCut& Cut,FCut* Other)
    {
        if(Cut.Node!=INDEX_NONE)return Cut.Node;
        const int32 W=Split(H,Cut.Edge,Row,Mark);
        if(Other && Other->Edge!=INDEX_NONE && Other->Edge>Cut.Edge)--Other->Edge;
        return W;
    };
    const int32 A=Materialize(Left,&Right);if(A==INDEX_NONE)return false;
    const int32 B=Materialize(Right,nullptr);if(B==INDEX_NONE)return false;
    if(Kind!=EERPlanEdgeKind::Breach)for(int32 V:{A,B})if(H.Nodes[V].Role==EERPlanRole::Lane)H.Nodes[V].Role=Mark;
    return Link(H,A,B,Kind)!=INDEX_NONE;
}
// A raised room inside the block between two neighbouring lane nodes on one row, with a ladder up
// from each: a crossing above the street that looks down both lanes. The cell under it stays solid.
bool AttachVantage(FERTacticalPlan& H,const FERPlanProfile& Pf,FPlanRng& R)
{
    int32 Count=0;for(const auto& N:H.Nodes)Count+=N.Role==EERPlanRole::Vantage;
    if(Count>=Pf.MaxVantages)return false;
    struct FPair{int32 A,B;};TArray<FPair> Pairs;
    for(int32 I=0;I<H.Nodes.Num();++I)
    {
        const auto& N=H.Nodes[I];
        if(N.Team!=0 || !Ground(N) || Fixed(N) || N.Row<-Pf.Rows+2)continue;
        const int32 Far=H.Find(N.Col+2,N.Row);
        if(Far!=INDEX_NONE && !Fixed(H.Nodes[Far]) && H.Find(N.Col+1,N.Row)==INDEX_NONE &&
           H.Find(N.Col+1,N.Row,EERPlanLevel::Upper)==INDEX_NONE)Pairs.Add({I,Far});
    }
    if(Pairs.IsEmpty())return false;
    const FPair Pick=R.Pick(Pairs);
    const auto& A=H.Nodes[Pick.A];
    const int32 V=AddNode(H,EERPlanRole::Vantage,A.Col+1,A.Row,EERPlanLevel::Upper);
    if(V==INDEX_NONE)return false;
    Link(H,Pick.A,V,EERPlanEdgeKind::Climb);
    return Link(H,Pick.B,V,EERPlanEdgeKind::Climb)!=INDEX_NONE;
}
// The centre line becomes a held position with lateral entrances.
bool ExpandMid(FERTacticalPlan& H,const FERPlanProfile&,FPlanRng& R)
{
    for(const auto& N:H.Nodes)if(N.Role==EERPlanRole::Mid)return false;
    const int32 M=Axis(H,0);H.Nodes[M].Role=EERPlanRole::Mid;
    int32 Left=INDEX_NONE,Right=INDEX_NONE;
    for(int32 I=0;I<H.Nodes.Num();++I)
    {
        const auto& N=H.Nodes[I];if(N.Row!=0 || !Ground(N) || I==M)continue;
        if(N.Col<0 && (Left==INDEX_NONE || N.Col>H.Nodes[Left].Col))Left=I;
        if(N.Col>0 && (Right==INDEX_NONE || N.Col<H.Nodes[Right].Col))Right=I;
    }
    if(Left==INDEX_NONE || Right==INDEX_NONE)return false;
    const EERPlanEdgeKind Kind=R.Chance(1,2) ? EERPlanEdgeKind::Street:EERPlanEdgeKind::Covered;
    Link(H,M,Left,Kind);Link(H,M,Right,Kind);
    return true;
}
bool RetypeEdge(FERTacticalPlan& H,const FERPlanProfile&,FPlanRng& R)
{
    const auto Edges=LaneEdges(H,0);if(Edges.IsEmpty())return false;
    auto& E=H.Edges[R.Pick(Edges)];
    const EERPlanEdgeKind Was=E.Kind;
    while(E.Kind==Was)E.Kind=LaneKind(R);
    return true;
}

// A junction halfway between base and axis opens into a plaza: an open court with cover, where
// fights for a site happen. Not next to a base exit, never a choke.
bool AddPlaza(FERTacticalPlan& H,const FERPlanProfile& Pf,FPlanRng& R)
{
    int32 Count=0;for(const auto& N:H.Nodes)Count+=N.Role==EERPlanRole::Plaza;
    if(Count>=Pf.MaxPlazas)return false;
    const auto Degree=Degrees(H,true);TArray<int32> Spots;
    for(int32 I=0;I<H.Nodes.Num();++I)
    {
        const auto& N=H.Nodes[I];
        if(N.Team==0 && Ground(N) && (N.Role==EERPlanRole::Lane || N.Role==EERPlanRole::Connector) &&
           N.Row>=-Pf.Rows+2 && N.Row<=-1 && Degree[I]>=3)Spots.Add(I);
    }
    if(Spots.IsEmpty())return false;
    H.Nodes[R.Pick(Spots)].Role=EERPlanRole::Plaza;
    return true;
}
// An exit straight ahead of the base and a street from it to the centre of the axis.
bool StraightLane(FERTacticalPlan& H,const FERPlanProfile& Pf,FPlanRng& R)
{
    int32 Exits=0;for(const auto& N:H.Nodes)Exits+=N.Role==EERPlanRole::Exit;
    const int32 ExitRow=-Pf.Rows+1;
    if(Exits>=Pf.MaxExits || H.Find(0,ExitRow)!=INDEX_NONE)return false;
    const int32 Exit=AddNode(H,EERPlanRole::Exit,0,ExitRow);
    Link(H,H.Base(0),Exit,EERPlanEdgeKind::Street);
    const EERPlanEdgeKind Kind=R.Chance(2,3) ? EERPlanEdgeKind::Street:EERPlanEdgeKind::Covered;
    const int32 Centre=Axis(H,0);
    return Link(H,Exit,Centre,Kind)!=INDEX_NONE;
}

struct FRule{const TCHAR* Name;int32 Weight;TFunction<bool(FERTacticalPlan&,const FERPlanProfile&,FPlanRng&)> Apply;};
const TArray<FRule>& Rules()
{
    static const TArray<FRule> All={
        {TEXT("SplitLane"),3,SplitLane},
        {TEXT("ForkLane"),3,ForkLane},
        {TEXT("InsertChoke"),2,InsertChoke},
        {TEXT("AddConnector"),3,[](FERTacticalPlan& H,const FERPlanProfile& P,FPlanRng& R){return AddConnector(H,P,R,R.Chance(1,2) ? EERPlanEdgeKind::Covered:EERPlanEdgeKind::Alley,EERPlanRole::Connector);}},
        {TEXT("AttachVantage"),3,AttachVantage},
        {TEXT("AddBreach"),2,[](FERTacticalPlan& H,const FERPlanProfile& P,FPlanRng& R)
            {
                int32 Count=0;for(const auto& E:H.Edges)Count+=E.Kind==EERPlanEdgeKind::Breach;
                return Count<P.MaxBreaches && AddConnector(H,P,R,EERPlanEdgeKind::Breach,EERPlanRole::Lane);
            }},
        {TEXT("ExpandMid"),2,ExpandMid},
        {TEXT("RetypeEdge"),2,RetypeEdge},
    };
    return All;
}
// Grammar 2 appends its rules, so grammar 1 keeps its weights and its stream.
const TArray<FRule>& RulesFor(const FERPlanProfile& Pf)
{
    static const TArray<FRule> Second=[]
    {
        TArray<FRule> All=Rules();
        All.Add({TEXT("AddPlaza"),3,AddPlaza});
        All.Add({TEXT("StraightLane"),2,StraightLane});
        return All;
    }();
    return Pf.Grammar>=2 ? Second:Rules();
}

// Base, two exits on either side of the centre line, two lanes to two crossings.
FERTacticalPlan Axiom(const FERPlanProfile& Pf,EERTemplateSymmetry Symmetry,FPlanRng& R)
{
    FERTacticalPlan H;H.Symmetry=Symmetry;
    const int32 Base=AddNode(H,EERPlanRole::Base,0,-Pf.Rows);
    const int32 Left=-(1+R.Below(Pf.Columns)),Right=1+R.Below(Pf.Columns);
    const int32 Reach=1+R.Below(FMath::Min(-Left,Right));
    for(const int32 Col:{Left,Right})
    {
        const int32 Exit=AddNode(H,EERPlanRole::Exit,Col,-Pf.Rows+1);
        Link(H,Base,Exit,EERPlanEdgeKind::Street);
        // Under a half-turn the crossings pair at +-Reach; a reflection keeps each lane's column.
        const int32 Cross=Axis(H,Symmetry==EERTemplateSymmetry::HalfTurn ? (Col<0 ? -Reach:Reach):Col);
        Link(H,Exit,Cross,LaneKind(R));
    }
    return H;
}

uint32 WeisfeilerLehman(const TArray<uint32>& Labels,const TArray<TArray<TPair<int32,uint32>>>& Near)
{
    TArray<uint32> L=Labels;
    for(int32 Round=0;Round<3;++Round)
    {
        TArray<uint32> Next;Next.SetNum(L.Num());
        for(int32 I=0;I<L.Num();++I)
        {
            TArray<uint32> Around;for(const auto& P:Near[I])Around.Add(Mix(P.Value,L[P.Key]));
            Around.Sort();
            uint32 H=Mix(0x57a3u,L[I]);for(uint32 V:Around)H=Mix(H,V);
            Next[I]=H;
        }
        L=MoveTemp(Next);
    }
    L.Sort();
    uint32 H=Mix(0x91e1u,uint32(L.Num()));for(uint32 V:L)H=Mix(H,V);
    return H;
}
}

bool FERTacticalPlan::OnGround(const FERPlanEdge& E) const
{
    return E.Kind!=EERPlanEdgeKind::Climb && E.Kind!=EERPlanEdgeKind::Overlook &&
        Nodes[E.A].Level==EERPlanLevel::Ground && Nodes[E.B].Level==EERPlanLevel::Ground;
}
int32 FERTacticalPlan::MateEdge(int32 Index) const
{
    const auto& E=Edges[Index];
    if(!Nodes.IsValidIndex(E.A) || !Nodes.IsValidIndex(E.B))return INDEX_NONE;
    const int32 A=Nodes[E.A].Mate,B=Nodes[E.B].Mate;
    for(int32 I=0;I<Edges.Num();++I)
    {
        const auto& F=Edges[I];
        if(F.Kind==E.Kind && ((F.A==A && F.B==B) || (F.A==B && F.B==A)))return I;
    }
    return INDEX_NONE;
}

bool ERTacticalPlan::Embed(const FERTacticalPlan& Plan,FERPlanEmbedding& Out)
{
    Out.Routes.Reset();Out.Routes.SetNum(Plan.Edges.Num());
    const bool Turn=Plan.Symmetry==EERTemplateSymmetry::HalfTurn;
    auto Twin=[&](FIntPoint P){return Turn ? FIntPoint(-P.X,-P.Y):FIntPoint(P.X,-P.Y);};
    auto Key=[](FIntPoint A,FIntPoint B)
    {
        if(B.X<A.X || (B.X==A.X && B.Y<A.Y))Swap(A,B);
        return (uint64(uint16(A.X))<<48)|(uint64(uint16(A.Y))<<32)|(uint64(uint16(B.X))<<16)|uint64(uint16(B.Y));
    };
    TSet<FIntPoint> Points,Solid;TSet<uint64> Segments;
    for(const auto& N:Plan.Nodes)(N.Level==EERPlanLevel::Ground ? Points:Solid).Add(Cell(N));
    for(const FIntPoint& P:Solid)if(Points.Contains(P))return false;
    auto Line=[](FIntPoint A,FIntPoint Corner,FIntPoint B)
    {
        TArray<FIntPoint> Path{A};
        for(const FIntPoint To:{Corner,B})
        {
            const FIntPoint Step(FMath::Sign(To.X-Path.Last().X),FMath::Sign(To.Y-Path.Last().Y));
            while(Path.Last()!=To)Path.Add(Path.Last()+Step);
        }
        return Path;
    };
    // Interior points are free of nodes, solid cells and other routes; no unit segment is shared.
    auto Free=[&](const TArray<FIntPoint>& Path,const TSet<FIntPoint>& MorePoints,const TSet<uint64>& MoreSegments)
    {
        for(int32 I=1;I+1<Path.Num();++I)if(Points.Contains(Path[I]) || Solid.Contains(Path[I]) || MorePoints.Contains(Path[I]))return false;
        for(int32 I=1;I<Path.Num();++I){const uint64 K=Key(Path[I-1],Path[I]);if(Segments.Contains(K) || MoreSegments.Contains(K))return false;}
        return true;
    };
    auto Claim=[&](const TArray<FIntPoint>& Path)
    {
        for(int32 I=1;I+1<Path.Num();++I)Points.Add(Path[I]);
        for(int32 I=1;I<Path.Num();++I)Segments.Add(Key(Path[I-1],Path[I]));
    };
    for(int32 I=0;I<Plan.Edges.Num();++I)
    {
        const auto& E=Plan.Edges[I];
        if(!Plan.OnGround(E) || !Out.Routes[I].IsEmpty())continue;
        const FIntPoint A=Cell(Plan.Nodes[E.A]),B=Cell(Plan.Nodes[E.B]);
        // Leave a base sideways first, so the court opens to the side; lanes run forward first.
        const bool Sideways=Plan.Nodes[E.A].Role==EERPlanRole::Base || Plan.Nodes[E.B].Role==EERPlanRole::Base;
        TArray<FIntPoint> Corners;
        if(A.X==B.X || A.Y==B.Y)Corners.Add(A);
        else if(Sideways){Corners.Add(FIntPoint(B.X,A.Y));Corners.Add(FIntPoint(A.X,B.Y));}
        else{Corners.Add(FIntPoint(A.X,B.Y));Corners.Add(FIntPoint(B.X,A.Y));}
        const int32 M=Plan.MateEdge(I);
        bool Routed=false;
        for(const FIntPoint& Corner:Corners)
        {
            const auto Path=Line(A,Corner,B);
            TArray<FIntPoint> Mirror;for(const FIntPoint& P:Path)Mirror.Add(Twin(P));
            if(M==I)
            {
                // A self-mated edge must be its own mirror image.
                TArray<FIntPoint> Back=Mirror;Algo::Reverse(Back);
                if(Back!=Path && Mirror!=Path)continue;
                if(!Free(Path,{},{}))continue;
                Claim(Path);Out.Routes[I]=Path;Routed=true;break;
            }
            TSet<FIntPoint> Own;for(int32 J=1;J+1<Path.Num();++J)Own.Add(Path[J]);
            TSet<uint64> OwnSegments;for(int32 J=1;J<Path.Num();++J)OwnSegments.Add(Key(Path[J-1],Path[J]));
            if(!Free(Path,{},{}) || (M!=INDEX_NONE && !Free(Mirror,Own,OwnSegments)))continue;
            Claim(Path);Out.Routes[I]=Path;
            if(M!=INDEX_NONE)
            {
                Claim(Mirror);
                const auto& F=Plan.Edges[M];
                if(Cell(Plan.Nodes[F.A])!=Mirror[0])Algo::Reverse(Mirror);
                Out.Routes[M]=MoveTemp(Mirror);
            }
            Routed=true;break;
        }
        if(!Routed)return false;
    }
    return true;
}

int32 FERPlanProfile::Steps(int32 DRows,int32 DCols) const
{
    const int32 R=FMath::Max(1,Rows),C=FMath::Max(1,Columns);
    return (DRows*HalfDepthSteps*C+DCols*HalfWidthSteps*R+R*C/2)/(R*C);
}
int32 FERTacticalPlan::Find(int32 Col,int32 Row,EERPlanLevel Level) const
{
    for(int32 I=0;I<Nodes.Num();++I)if(Nodes[I].Col==Col && Nodes[I].Row==Row && Nodes[I].Level==Level)return I;
    return INDEX_NONE;
}
int32 FERTacticalPlan::Base(int32 Team) const
{
    for(int32 I=0;I<Nodes.Num();++I)if(Nodes[I].Role==EERPlanRole::Base && Nodes[I].Team==Team)return I;
    return INDEX_NONE;
}
uint32 FERPlanStats::Coarse() const
{
    uint32 H=Mix(0xc0a5u,uint32(FMath::Min(DisjointPaths,4)));
    H=Mix(H,uint32(FMath::Min(Cycles,12)));H=Mix(H,uint32(FMath::Min(Upper,3)));
    return Mix(H,uint32(FMath::Min(Exits,4)));
}

FERPlanProfile ERTacticalPlan::ProfileFor(EERMapArchetype Archetype,int32 ExpectedTeamSize,int32 Grammar)
{
    FERPlanProfile P;
    const int32 Team=FMath::Clamp(ExpectedTeamSize,1,16);
    P.Name=FString::Printf(TEXT("%s-%dv%d"),ERPlayability::ArchetypeName(Archetype),Team,Team);
    // The plan walks the budgeted area of ERProcedural::TargetAreaM2, deeper than wide. Grammar 2 is
    // the Planned family's, a street district whatever the template: ERProcedural::PlannedAreaM2.
    const double Area=Grammar>=2 ? ERProcedural::PlannedAreaM2(Team):ERProcedural::TargetAreaM2(Team,Archetype);
    const double Deep=FMath::Sqrt(Area*1.25),Wide=Area/Deep;
    P.HalfDepthSteps=FMath::Max(3,FMath::RoundToInt32(Deep*.5/(StepCm/100)));
    P.HalfWidthSteps=FMath::Max(2,FMath::RoundToInt32(Wide*.5/(StepCm/100)));
    // Larger teams get a finer grid and more rewrites: more ways, not only longer ones.
    P.Rows=FMath::Clamp(P.HalfDepthSteps*2/5,3,MaxRows);
    P.Columns=FMath::Clamp(P.HalfWidthSteps*2/5,2,MaxColumns);
    // A third lane from 2v2 up: today's Town already realizes three independent ways there.
    P.MaxExits=FMath::Min(Team>=2 ? FMath::Clamp(3+Team/8,3,4):2,2*P.Columns);
    P.MaxVantages=1+Team/4;
    P.MaxBreaches=FMath::Clamp(1+Team/4,1,3);
    P.MinRewrites=FMath::Min(2+Team/3,8);
    P.MaxRewrites=FMath::Min(4+Team*3/4,16);
    P.bRequireLong=P.HalfDepthSteps>=8;
    if(Grammar>=2)
    {
        // Half the column pitch: lanes a block apart, as the reference radars' corridor networks.
        P.Grammar=2;
        if(Team<=FineGridMaxTeam)P.Columns=FMath::Clamp(P.HalfWidthSteps*4/5,2,MaxColumnsV2);
        P.MaxExits=FMath::Min(P.MaxExits+1,2*P.Columns);
        P.MaxPlazas=1+Team/6;
    }
    return P;
}

namespace
{
// The alpha half Generate accepts for a seed, with the rules it applied and the attempt.
bool GenerateHalf(int32 Seed,const FERPlanProfile& Pf,EERTemplateSymmetry Symmetry,FERTacticalPlan& Out,TArray<FName>& Applied,int32& OutAttempt)
{
    const auto& All=RulesFor(Pf);
    for(int32 Attempt=0;Attempt<Pf.Attempts;++Attempt)
    {
        FPlanRng R(HashCombine(HashCombine(uint32(Seed),0x504c414eu),uint32(Attempt)));
        FERTacticalPlan Half=Axiom(Pf,Symmetry,R);Applied.Reset();
        const int32 Target=Pf.MinRewrites+R.Below(Pf.MaxRewrites-Pf.MinRewrites+1);
        for(int32 Try=0;Try<Target*6 && Applied.Num()<Target;++Try)
        {
            int32 Total=0;for(const auto& Rule:All)Total+=Rule.Weight;
            int32 Roll=R.Below(Total),Pick=0;
            while(Roll>=All[Pick].Weight){Roll-=All[Pick].Weight;++Pick;}
            FERTacticalPlan Next=Half;
            if(!All[Pick].Apply(Next,Pf,R))continue;
            FERTacticalPlan Whole=Mirror(Next);Finish(Whole,Pf);
            if(!Check(Whole,Pf,false).IsEmpty())continue;
            Half=MoveTemp(Next);Applied.Add(All[Pick].Name);
        }
        if(Applied.Num()<Pf.MinRewrites)continue;
        FERTacticalPlan Whole=Mirror(Half);Finish(Whole,Pf);
        if(!Check(Whole,Pf,true).IsEmpty())continue;
        Out=MoveTemp(Half);OutAttempt=Attempt;
        return true;
    }
    return false;
}
}

bool ERTacticalPlan::Generate(int32 Seed,const FERPlanProfile& Pf,EERTemplateSymmetry Symmetry,FERTacticalPlan& Out)
{
    if(Symmetry!=EERTemplateSymmetry::HalfTurn && Symmetry!=EERTemplateSymmetry::Mirror)return false;
    FERTacticalPlan Half;TArray<FName> Applied;int32 Attempt=0;
    if(!GenerateHalf(Seed,Pf,Symmetry,Half,Applied,Attempt))return false;
    FERTacticalPlan Whole=Mirror(Half);Finish(Whole,Pf);
    Whole.Seed=Seed;Whole.Attempt=Attempt;Whole.Rules=MoveTemp(Applied);
    Whole.Signature=Signature(Whole);
    Out=MoveTemp(Whole);
    return true;
}

bool ERTacticalPlan::Decode(const FERPlanGenome& Genome,const FERPlanProfile& Pf,EERTemplateSymmetry Symmetry,FERTacticalPlan& Out)
{
    if(Symmetry!=EERTemplateSymmetry::HalfTurn && Symmetry!=EERTemplateSymmetry::Mirror)return false;
    const auto& All=RulesFor(Pf);
    FERTacticalPlan Half;TArray<FName> Applied;int32 Attempt=0;
    if(Genome.GameSeed>=0){if(!GenerateHalf(Genome.GameSeed,Pf,Symmetry,Half,Applied,Attempt))return false;}
    else{FPlanRng R(Genome.Axiom);Half=Axiom(Pf,Symmetry,R);}
    for(const auto& Gene:Genome.Genes)
    {
        const FRule* Rule=All.FindByPredicate([&](const FRule& X){return Gene.Key==FName(X.Name);});
        if(!Rule)return false;
        FERTacticalPlan Next=Half;FPlanRng R(Gene.Value);
        if(!Rule->Apply(Next,Pf,R))continue;
        FERTacticalPlan Whole=Mirror(Next);Finish(Whole,Pf);
        if(!Check(Whole,Pf,false).IsEmpty())continue;
        Half=MoveTemp(Next);Applied.Add(Gene.Key);
    }
    FERTacticalPlan Whole=Mirror(Half);Finish(Whole,Pf);
    if(!Check(Whole,Pf,true).IsEmpty())return false;
    Whole.Seed=FMath::Max(Genome.GameSeed,0);Whole.Attempt=Attempt;Whole.Rules=MoveTemp(Applied);
    Whole.Signature=Signature(Whole);
    Out=MoveTemp(Whole);
    return true;
}

FString ERTacticalPlan::Validate(const FERTacticalPlan& Plan,const FERPlanProfile& Profile){return Check(Plan,Profile,true);}

FERTacticalGraph ERTacticalPlan::ToGraph(const FERTacticalPlan& Plan,const FERPlanProfile& Pf)
{
    FERTacticalGraph G;G.Coverage=EERGraphCoverage::Exact;G.bExitsBounded=true;G.Symmetry=Plan.Symmetry;
    const float ColCm=StepCm*Pf.HalfWidthSteps/FMath::Max(1,Pf.Columns),RowCm=StepCm*Pf.HalfDepthSteps/FMath::Max(1,Pf.Rows);
    for(int32 I=0;I<Plan.Nodes.Num();++I)
    {
        const auto& N=Plan.Nodes[I];auto& V=G.Nodes.AddDefaulted_GetRef();
        V.Position=FVector(N.Col*ColCm,N.Row*RowCm,N.Level==EERPlanLevel::Upper ? UpperCm:0.f);
        V.Source=FString::Printf(TEXT("plan.%s.%d"),RoleName(N.Role),I);
        V.Team=N.Team;V.bBase=N.Role==EERPlanRole::Base;
        V.Kind=V.bBase ? EERTacticalNodeKind::Spawn:(N.Level==EERPlanLevel::Upper ? EERTacticalNodeKind::Upper:
            (N.Role==EERPlanRole::Lane ? EERTacticalNodeKind::Waypoint:
             ((N.Role==EERPlanRole::Mid || N.Role==EERPlanRole::Plaza) ? EERTacticalNodeKind::Room:EERTacticalNodeKind::Junction)));
    }
    for(const auto& E:Plan.Edges)
    {
        if(!Plan.Walkable(E))continue;
        const int32 Id=G.AddEdge(E.A,E.B,E.Kind==EERPlanEdgeKind::Climb ? EERTacticalMove::Ladder:EERTacticalMove::Walk,
            FString::Printf(TEXT("plan.%s"),KindName(E.Kind)),true);
        if(Id!=INDEX_NONE)G.Edges[Id].Length=E.Steps*StepCm;
    }
    return G;
}

FERPlanStats ERTacticalPlan::Stats(const FERTacticalPlan& Plan,const FERPlanProfile& Pf)
{
    FERPlanStats S=GraphStats(ToGraph(Plan,Pf));
    S.Upper=0;S.Lanes=0;
    for(const auto& N:Plan.Nodes)
    {
        S.Upper+=N.Level==EERPlanLevel::Upper;S.Chokes+=N.Role==EERPlanRole::Choke;S.Connectors+=N.Role==EERPlanRole::Connector;
        S.Mid|=N.Role==EERPlanRole::Mid;S.Lanes+=N.Role==EERPlanRole::Exit && N.Team==0;S.Plazas+=N.Role==EERPlanRole::Plaza;
    }
    for(const auto& E:Plan.Edges)
    {
        S.Breaches+=E.Kind==EERPlanEdgeKind::Breach;S.Overlooks+=E.Kind==EERPlanEdgeKind::Overlook;
        if(Plan.Walkable(E))++S.Bands[int32(E.Band)];
    }
    return S;
}

uint32 ERTacticalPlan::Signature(const FERTacticalPlan& Plan)
{
    TArray<uint32> Labels;TArray<TArray<TPair<int32,uint32>>> Near;Near.SetNum(Plan.Nodes.Num());
    for(const auto& N:Plan.Nodes)Labels.Add(Mix(uint32(N.Role)+1u,uint32(N.Level)+1u));
    for(const auto& E:Plan.Edges)
    {
        const uint32 Kind=uint32(E.Kind)+1u;
        Near[E.A].Emplace(E.B,Kind);Near[E.B].Emplace(E.A,Kind);
    }
    return WeisfeilerLehman(Labels,Near);
}

uint32 ERTacticalPlan::GraphSignature(const FERTacticalGraph& G)
{
    // Multigraph of open edges; plain waypoints of degree two are only bends in a route.
    TArray<TArray<TPair<int32,uint32>>> Near;Near.SetNum(G.Nodes.Num());
    for(const auto& E:G.Edges)if(!E.bBlocked && E.A!=E.B)
    {
        const uint32 Move=uint32(E.Move)+1u;
        Near[E.A].Emplace(E.B,Move);Near[E.B].Emplace(E.A,Move);
    }
    TArray<bool> Gone;Gone.Init(false,G.Nodes.Num());
    for(bool Changed=true;Changed;)
    {
        Changed=false;
        for(int32 I=0;I<G.Nodes.Num();++I)
        {
            const auto& V=G.Nodes[I];auto& Here=Near[I];
            if(Gone[I] || V.bBase || V.Kind!=EERTacticalNodeKind::Waypoint || Here.Num()!=2)continue;
            const int32 A=Here[0].Key,B=Here[1].Key;
            if(A==B || Here[0].Value!=Here[1].Value)continue;
            const uint32 Move=Here[0].Value;
            Near[A].RemoveAll([&](const TPair<int32,uint32>& P){return P.Key==I;});
            Near[B].RemoveAll([&](const TPair<int32,uint32>& P){return P.Key==I;});
            Near[A].Emplace(B,Move);Near[B].Emplace(A,Move);
            Here.Reset();Gone[I]=true;Changed=true;
        }
    }
    TArray<int32> Index;Index.Init(INDEX_NONE,G.Nodes.Num());
    TArray<uint32> Labels;
    for(int32 I=0;I<G.Nodes.Num();++I)if(!Gone[I]){Index[I]=Labels.Num();Labels.Add(Mix(uint32(G.Nodes[I].Kind)+1u,G.Nodes[I].bBase ? 2u:1u));}
    TArray<TArray<TPair<int32,uint32>>> Packed;Packed.SetNum(Labels.Num());
    for(int32 I=0;I<G.Nodes.Num();++I)if(!Gone[I])for(const auto& P:Near[I])Packed[Index[I]].Emplace(Index[P.Key],P.Value);
    return WeisfeilerLehman(Labels,Packed);
}

FERPlanStats ERTacticalPlan::GraphStats(const FERTacticalGraph& G)
{
    FERPlanStats S;S.Nodes=G.Nodes.Num();
    TArray<int32> Bases[2];
    for(int32 I=0;I<G.Nodes.Num();++I)
    {
        const auto& V=G.Nodes[I];
        if(V.bBase && (V.Team==0 || V.Team==1))Bases[V.Team].Add(I);
        S.Upper+=V.Kind==EERTacticalNodeKind::Upper;
    }
    for(const auto& E:G.Edges)if(!E.bBlocked)
    {
        ++S.Edges;
        S.Exits+=Bases[0].Contains(E.A)!=Bases[0].Contains(E.B);
    }
    const auto Ids=ERPlayability::Components(G);int32 Parts=0;for(int32 Id:Ids)Parts=FMath::Max(Parts,Id+1);
    S.Cycles=S.Edges-S.Nodes+Parts;
    if(!Bases[0].IsEmpty() && !Bases[1].IsEmpty())
    {
        S.DisjointPaths=ERPlayability::DisjointPaths(G,Bases[0],Bases[1],8);
        const float Direct=ERPlayability::PathLength(G,Bases[0],Bases[1]),Lateral=ERPlayability::LateralPathLength(G,Bases[0],Bases[1]);
        S.DirectM=Direct/100.f;S.LateralRatio=Direct>0 && Lateral>=0 ? Lateral/Direct:-1.f;
    }
    return S;
}

const TCHAR* ERTacticalPlan::RoleName(EERPlanRole R)
{
    switch(R)
    {
    case EERPlanRole::Base:return TEXT("base");case EERPlanRole::Exit:return TEXT("exit");case EERPlanRole::Lane:return TEXT("lane");
    case EERPlanRole::Mid:return TEXT("mid");case EERPlanRole::Choke:return TEXT("choke");case EERPlanRole::Vantage:return TEXT("vantage");
    case EERPlanRole::Plaza:return TEXT("plaza");
    default:return TEXT("connector");
    }
}
const TCHAR* ERTacticalPlan::KindName(EERPlanEdgeKind K)
{
    switch(K)
    {
    case EERPlanEdgeKind::Street:return TEXT("street");case EERPlanEdgeKind::Covered:return TEXT("covered");case EERPlanEdgeKind::Alley:return TEXT("alley");
    case EERPlanEdgeKind::Climb:return TEXT("climb");case EERPlanEdgeKind::Breach:return TEXT("breach");default:return TEXT("overlook");
    }
}

FString ERTacticalPlan::ToJson(const FERTacticalPlan& Plan,const FERPlanProfile& Pf)
{
    static const TCHAR* const Levels[]={TEXT("low"),TEXT("ground"),TEXT("upper")};
    static const TCHAR* const Bands[]={TEXT("close"),TEXT("mid"),TEXT("long")};
    FString Out=FString::Printf(TEXT("{\"profile\":\"%s\",\"grammar\":%d,\"seed\":%d,\"attempt\":%d,\"symmetry\":\"%s\",\"signature\":\"%08x\",\"rows\":%d,\"columns\":%d,\"rules\":["),
        *Pf.Name,Pf.Grammar,Plan.Seed,Plan.Attempt,Plan.Symmetry==EERTemplateSymmetry::Mirror ? TEXT("mirror"):TEXT("half_turn"),Plan.Signature,Pf.Rows,Pf.Columns);
    for(int32 I=0;I<Plan.Rules.Num();++I)Out+=FString::Printf(TEXT("%s\"%s\""),I ? TEXT(","):TEXT(""),*Plan.Rules[I].ToString());
    Out+=TEXT("],\"nodes\":[");
    for(int32 I=0;I<Plan.Nodes.Num();++I)
    {
        const auto& N=Plan.Nodes[I];
        Out+=FString::Printf(TEXT("%s{\"id\":%d,\"role\":\"%s\",\"level\":\"%s\",\"col\":%d,\"row\":%d,\"team\":%d,\"mate\":%d}"),
            I ? TEXT(","):TEXT(""),I,RoleName(N.Role),Levels[int32(N.Level)],N.Col,N.Row,N.Team,N.Mate);
    }
    Out+=TEXT("],\"edges\":[");
    for(int32 I=0;I<Plan.Edges.Num();++I)
    {
        const auto& E=Plan.Edges[I];
        Out+=FString::Printf(TEXT("%s{\"a\":%d,\"b\":%d,\"kind\":\"%s\",\"band\":\"%s\",\"steps\":%d}"),
            I ? TEXT(","):TEXT(""),E.A,E.B,KindName(E.Kind),Bands[int32(E.Band)],E.Steps);
    }
    return Out+TEXT("]}");
}

FERPlanConformance ERTacticalPlan::Conformance(const FERTacticalPlan& Plan,const TArray<FVector>& Positions,const TArray<FBox>& Areas,const FERTacticalGraph& G,float Radius)
{
    FERPlanConformance Out;const int32 N=Plan.Nodes.Num();
    Out.GraphNodes.Init(INDEX_NONE,N);
    TArray<int32> Owner;Owner.Init(INDEX_NONE,G.Nodes.Num());
    for(int32 I=0;I<N;++I)
    {
        double Best=FMath::Square(double(Radius))+1;
        if(Positions.IsValidIndex(I))for(int32 J=0;J<G.Nodes.Num();++J)
        {
            const FVector D=G.Nodes[J].Position-Positions[I];
            if(Owner[J]!=INDEX_NONE || FMath::Abs(D.Z)>Radius || D.SizeSquared2D()>=Best)continue;
            Best=D.SizeSquared2D();Out.GraphNodes[I]=J;
        }
        if(Out.GraphNodes[I]==INDEX_NONE)Out.Unmatched.Add(I);
        else Owner[Out.GraphNodes[I]]=I;
    }
    for(int32 J=0;J<G.Nodes.Num();++J)if(Owner[J]==INDEX_NONE)
        for(int32 I=0;I<FMath::Min(N,Areas.Num());++I)if(Areas[I].IsValid && Areas[I].IsInsideOrOn(G.Nodes[J].Position)){Owner[J]=I;break;}
    TArray<TArray<int32>> Near;Near.SetNum(G.Nodes.Num());
    for(const auto& E:G.Edges)if(!E.bBlocked){Near[E.A].Add(E.B);Near[E.B].Add(E.A);}
    auto Key=[](int32 A,int32 B){return FIntPoint(FMath::Min(A,B),FMath::Max(A,B));};
    // Walks out of each plan node stop at the first plan node they meet.
    TArray<TArray<int32>> Arcs;Arcs.SetNum(G.Nodes.Num());
    for(int32 E=0;E<G.Edges.Num();++E)if(!G.Edges[E].bBlocked){Arcs[G.Edges[E].A].Add(E);Arcs[G.Edges[E].B].Add(E);}
    // A long edge, such as a stitched link along a street, may cross a node's area with no graph
    // node inside it: it walks through that plan node. Areas crossed, by entry along A to B.
    TArray<TArray<TPair<double,int32>>> Crossed;Crossed.SetNum(G.Edges.Num());
    for(int32 E=0;E<G.Edges.Num();++E)
    {
        const auto& Edge=G.Edges[E];
        TArray<FVector> Line{G.Nodes[Edge.A].Position};Line.Append(Edge.Path);Line.Add(G.Nodes[Edge.B].Position);
        double Run=0,Total=0;for(int32 S=1;S<Line.Num();++S)Total+=FVector::Dist(Line[S-1],Line[S]);
        for(int32 S=1;S<Line.Num();++S)
        {
            const FVector A=Line[S-1],D=Line[S]-A;const double Length=D.Size();
            for(int32 I=0;I<FMath::Min(N,Areas.Num());++I)if(Areas[I].IsValid)
            {
                // Slab entry of the segment into the box.
                double Enter=0,Leave=1;
                for(int32 Axis=0;Axis<3 && Enter<=Leave;++Axis)
                {
                    if(FMath::Abs(D[Axis])<1e-6){if(A[Axis]<Areas[I].Min[Axis] || A[Axis]>Areas[I].Max[Axis])Leave=-1;continue;}
                    double T0=(Areas[I].Min[Axis]-A[Axis])/D[Axis],T1=(Areas[I].Max[Axis]-A[Axis])/D[Axis];
                    if(T0>T1)Swap(T0,T1);
                    Enter=FMath::Max(Enter,T0);Leave=FMath::Min(Leave,T1);
                }
                if(Enter<=Leave && !Crossed[E].ContainsByPredicate([&](const TPair<double,int32>& C){return C.Value==I;}))
                    Crossed[E].Emplace(Total>0 ? (Run+Enter*Length)/Total:0.,I);
            }
            Run+=Length;
        }
        Crossed[E].Sort([](const TPair<double,int32>& X,const TPair<double,int32>& Y){return X.Key<Y.Key;});
    }
    TMap<FIntPoint,TArray<int32>> Walked;TSet<FIntPoint> Planned;
    for(int32 I=0;I<N;++I)if(Out.GraphNodes[I]!=INDEX_NONE)
    {
        TArray<int32> Via;Via.Init(INDEX_NONE,G.Nodes.Num());TArray<bool> Seen;Seen.Init(false,G.Nodes.Num());
        TArray<int32> Queue{Out.GraphNodes[I]};Seen[Queue[0]]=true;
        for(int32 Q=0;Q<Queue.Num();++Q)for(const int32 E:Arcs[Queue[Q]])
        {
            const bool Forward=G.Edges[E].A==Queue[Q];
            const int32 Next=Forward ? G.Edges[E].B:G.Edges[E].A;
            // The first other plan area met along the edge ends the walk there.
            int32 Met=INDEX_NONE;
            const auto& Areas2=Crossed[E];
            for(int32 C=0;C<Areas2.Num() && Met==INDEX_NONE;++C){const int32 K=Areas2[Forward ? C:Areas2.Num()-1-C].Value;if(K!=I)Met=K;}
            if(Met==INDEX_NONE && Owner[Next]!=INDEX_NONE && Owner[Next]!=I)Met=Owner[Next];
            if(Met==INDEX_NONE)
            {
                if(!Seen[Next]){Seen[Next]=true;Via[Next]=E;Queue.Add(Next);}
                continue;
            }
            const FIntPoint Pair=Key(I,Met);if(Walked.Contains(Pair))continue;
            TArray<int32> Walk{E};
            for(int32 At=Queue[Q];Via[At]!=INDEX_NONE;At=G.Edges[Via[At]].A==At ? G.Edges[Via[At]].B:G.Edges[Via[At]].A)Walk.Insert(Via[At],0);
            Walked.Add(Pair,MoveTemp(Walk));
        }
    }
    FERTacticalGraph Abstract;Abstract.Nodes.SetNum(N);
    for(const auto& E:Plan.Edges)if(Plan.Walkable(E)){Planned.Add(Key(E.A,E.B));Abstract.AddEdge(E.A,E.B,EERTacticalMove::Walk,TEXT("plan"),true);}
    for(const FIntPoint& Pair:Planned)if(!Walked.Contains(Pair))Out.Missing.Add(Pair);
    for(const auto& Pair:Walked)if(!Planned.Contains(Pair.Key))Out.Extra.Add(Pair.Key);
    auto Order=[](const FIntPoint& A,const FIntPoint& B){return A.X!=B.X ? A.X<B.X:A.Y<B.Y;};
    Out.Missing.Sort(Order);Out.Extra.Sort(Order);
    for(const FIntPoint& Pair:Out.Extra)Out.ExtraWalks.Add(Walked[Pair]);
    const int32 Alpha=Plan.Base(0),Omega=Plan.Base(1);
    if(Alpha!=INDEX_NONE && Omega!=INDEX_NONE)
    {
        Out.PlannedWays=ERPlayability::DisjointPaths(Abstract,{Alpha},{Omega},8);
        if(Out.GraphNodes[Alpha]!=INDEX_NONE && Out.GraphNodes[Omega]!=INDEX_NONE)
            Out.RealizedWays=ERPlayability::DisjointPaths(G,{Out.GraphNodes[Alpha]},{Out.GraphNodes[Omega]},8);
    }
    return Out;
}
