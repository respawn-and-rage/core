#include "ERProceduralMap.h"
#include "ERLayoutSolids.h"
#include "ERTacticalPlan.h"
#include "Algo/Reverse.h"

// Town's Planned family. The tactical plan is routed on its grid, every ground edge and node is
// carved out of an otherwise solid district, and what stays is fixed building mass. The intact
// ground plan therefore walks exactly the planned graph: breaches are timber walls across their
// passage, raised rooms sit on the block between two lanes with a ladder up from each. Shops open
// off the streets into the blocks: dead ends with one door, so they add floor and places to hold
// but no way through, and the budget is met at a compact pitch. A slot deeper than a shop keeps an
// open yard behind it, entered through the shop, so large districts fill their blocks too.
namespace
{
struct FRect{FVector2D Min,Max;};
constexpr double BaseMargin=900,BaseCourtHalf=650,MassMin=400,RoomHalf=300;
// Shops: solid mass kept to any other way and between neighbours, slot sizes.
constexpr double WayGap=100,ShopGap=40,ShopMinLen=400,ShopMinDepth=400,ShopMaxDepth=1000,YardMaxDepth=3000,ShopSlot=900;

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
    const FERTacticalPlan& Plan;const FERPlanEmbedding& Routes;
    float Street,Alley,Covered;
    double PX=1000,PY=1000;
    FVector2D At(FIntPoint P) const { return FVector2D(P.X*PX,P.Y*PY); }
    FVector2D At(const FERPlanNode& N) const { return At(FIntPoint(N.Col,N.Row)); }
    float Width(EERPlanEdgeKind Kind) const { return Kind==EERPlanEdgeKind::Street ? Street:(Kind==EERPlanEdgeKind::Covered ? Covered:Alley); }
    float MidHalf() const { return Street*.75f; }
    // Half the side of a node's open square: its widest ground edge, a court for the middle.
    // Junctions open into small squares that grow with the blocks; a choke stays as narrow as its way.
    float NodeHalf(int32 Node) const
    {
        const auto& N=Plan.Nodes[Node];
        if(N.Role==EERPlanRole::Mid)return FMath::Max(MidHalf(),float(FMath::Min(PX,PY)*.32));
        float Half=Alley*.5f;
        for(const auto& E:Plan.Edges)if((E.A==Node || E.B==Node) && Plan.OnGround(E))Half=FMath::Max(Half,Width(E.Kind)*.5f);
        if(N.Role!=EERPlanRole::Choke)Half=FMath::Max(Half,float(FMath::Min(PX,PY)*.22));
        return Half;
    }
    FRect RoomFloor(int32 Node,int32 West,int32 East) const
    {
        const double X0=At(Plan.Nodes[West]).X+NodeHalf(West),X1=At(Plan.Nodes[East]).X-NodeHalf(East),Y=At(Plan.Nodes[Node]).Y;
        return {FVector2D(X0,Y-RoomHalf),FVector2D(X1,Y+RoomHalf)};
    }
    double HalfX() const { int32 C=1;for(const auto& N:Plan.Nodes)C=FMath::Max(C,FMath::Abs(N.Col));return C*PX+FMath::Max(PX*.5,Street*.5+MassMin); }
    double HalfY() const { int32 R=1;for(const auto& N:Plan.Nodes)R=FMath::Max(R,FMath::Abs(N.Row));return R*PY+BaseMargin; }
    FRect Base(int32 Team) const
    {
        const FVector2D B=At(Plan.Nodes[Plan.Base(Team)]);const double Side=Team==0 ? -1:1;
        const double Near=B.Y+Side*BaseMargin,Far=B.Y-Side*Street*.5;
        return {FVector2D(B.X-BaseCourtHalf,FMath::Min(Near,Far)),FVector2D(B.X+BaseCourtHalf,FMath::Max(Near,Far))};
    }
    // Streets and alleys that can front shops; not those out of a base.
    bool Fronted(int32 Edge) const
    {
        const auto& E=Plan.Edges[Edge];
        return (E.Kind==EERPlanEdgeKind::Street || E.Kind==EERPlanEdgeKind::Alley) &&
            Plan.Nodes[E.A].Role!=EERPlanRole::Base && Plan.Nodes[E.B].Role!=EERPlanRole::Base;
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
    double Back() const { return Front+Side*(Yard ? ShopMaxDepth:Depth()); } // Shop's back wall.
    FRect Part(double From,double To) const { return {Point(U0(),FMath::Min(From,To)),Point(U1(),FMath::Max(From,To))}; }
    double U0() const { return AlongX ? Floor.Min.X:Floor.Min.Y; }
    double U1() const { return AlongX ? Floor.Max.X:Floor.Max.Y; }
    double Depth() const { return AlongX ? Floor.Max.Y-Floor.Min.Y:Floor.Max.X-Floor.Min.X; }
    double Area() const { return (Floor.Max.X-Floor.Min.X)*(Floor.Max.Y-Floor.Min.Y); }
    FVector2D Point(double U,double P) const { return AlongX ? FVector2D(U,P):FVector2D(P,U); }
};

// Every shop the blocks can hold at this pitch, in a seeded order. Each street side is cut into
// slots between its junctions; a slot goes as deep as the block allows, sharing it with a way
// behind and keeping solid mass to rooms, other shops, the envelope and the axis.
TArray<FShop> Shops(const FPlannedGrid& G,const TArray<FRect>& Open,const TArray<bool>& Shared,const TArray<FRect>& Blocked,double HX,double HY,uint32 Seed)
{
    struct FSlot{bool AlongX;int32 Side;double Centre,Half,U0,U1;uint32 Key;int32 Order;};
    TArray<FSlot> Slots;const auto& Plan=G.Plan;
    for(int32 I=0;I<Plan.Edges.Num();++I)
    {
        const auto& E=Plan.Edges[I];if(!G.Fronted(I))continue;
        const auto& Path=G.Routes.Routes[I];const double H=G.Width(E.Kind)*.5;
        auto Inset=[&](FIntPoint P){const int32 N=Plan.Find(P.X,P.Y);return (N==INDEX_NONE ? H:double(G.NodeHalf(N)))+WayGap;};
        for(int32 J=1;J<Path.Num();++J)
        {
            const FVector2D A=G.At(Path[J-1]),B=G.At(Path[J]);
            const bool AlongX=FMath::Abs(B.X-A.X)>FMath::Abs(B.Y-A.Y);
            const double UA=AlongX ? A.X:A.Y,UB=AlongX ? B.X:B.Y;
            const FIntPoint Low=UB>UA ? Path[J-1]:Path[J],High=UB>UA ? Path[J]:Path[J-1];
            double U0=FMath::Min(UA,UB)+Inset(Low),U1=FMath::Max(UA,UB)-Inset(High);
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
        Depth=FMath::FloorToDouble(Depth/10)*10;
        if(Depth<ShopMinDepth)continue;
        // Too shallow for a yard behind the shop: the shop keeps its usual depth.
        if(Depth>ShopMaxDepth && Depth<ShopMaxDepth+ShopMinDepth)Depth=ShopMaxDepth;
        const double Back=Front+S.Side*Depth;
        FShop Shop;Shop.AlongX=S.AlongX;Shop.Side=S.Side;Shop.Centre=S.Centre;Shop.Front=Front;Shop.Yard=Depth>ShopMaxDepth;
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
}

bool ERProcedural::BuildPlannedTown(const FERProceduralConfig& C,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    const auto* T=C.TemplateAsset.Get();if(!T)return false;
    const auto& R=T->UrbanTown;
    const int32 Team=FMath::Clamp(T->SizingTeamSize>0 ? T->SizingTeamSize:2,1,16);
    const auto Profile=ERTacticalPlan::ProfileFor(EERMapArchetype::UrbanTown,Team);
    FERTacticalPlan Plan;FERPlanEmbedding Routes;
    auto Reject=[&](const TCHAR* Why){UE_LOG(LogTemp,Log,TEXT("ER_PLANNED_TOWN_REJECT seed=%d team=%d reason=%s"),C.Seed,Team,Why);return false;};
    if(!ERTacticalPlan::Generate(C.Seed,Profile,EERTemplateSymmetry::HalfTurn,Plan))return Reject(TEXT("plan"));
    if(!ERTacticalPlan::Embed(Plan,Routes))return Reject(TEXT("embedding"));
    FPlannedGrid Grid{Plan,Routes,R.StreetWidth,R.AlleyWidth,FMath::Max(R.DoorWidth+200.f,420.f)};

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

    // Pitch: the smallest grid that keeps solid mass between parallel ways, then the smallest one
    // whose ways and shops can hold the budget. Shops are then taken in seeded order up to it.
    const double Target=ERProcedural::TargetAreaM2(Team,EERMapArchetype::UrbanTown)*10000.;
    // Row pitch over column pitch: the district comes out a little deeper than wide whatever the
    // plan's grid, so deep plans for large teams do not stretch the walk between the bases.
    int32 Cols=1,Rows=1;for(const auto& N:Plan.Nodes){Cols=FMath::Max(Cols,FMath::Abs(N.Col));Rows=FMath::Max(Rows,FMath::Abs(N.Row));}
    const double Aspect=FMath::Clamp(1.15*Cols/Rows,.6,1.35);
    const bool HasMid=Plan.Nodes.ContainsByPredicate([](const FERPlanNode& N){return N.Role==EERPlanRole::Mid;});
    const double Smallest=FMath::Max3(double(R.StreetWidth)+MassMin,HasMid ? 2.*Grid.MidHalf()+MassMin:0.,Rooms.IsEmpty() ? 0.:2.*RoomHalf+R.StreetWidth);
    const uint32 ShopSeed=HashCombine(uint32(C.Seed),0x53484f50u);
    TArray<FShop> Found;
    auto Envelope=[&](){return FVector2D(FMath::GridSnap(Grid.HalfX(),50.),FMath::GridSnap(Grid.HalfY(),50.));};
    // Ways only; Found receives every shop that fits.
    auto LayOut=[&](double Pitch)
    {
        Grid.PX=Pitch;Grid.PY=Pitch*Aspect;TArray<bool> Shared;const auto Ways=Grid.Open(&Shared);const FVector2D Half=Envelope();
        TArray<FRect> Blocked;
        for(auto& Room:Rooms){Room.Floor=Grid.RoomFloor(Room.Node,Room.West,Room.East);Blocked.Add(Room.Floor);Blocked.Add(Turned(Room.Floor));}
        Found=Shops(Grid,Ways,Shared,Blocked,Half.X,Half.Y,ShopSeed);
        return UnionArea(Ways);
    };
    auto Full=[&](double Pitch){double Area=LayOut(Pitch);for(const auto& S:Found)Area+=2*S.Area();return Area;};
    // The smallest pitch holds along both axes.
    double Lo=Smallest/FMath::Min(1.,Aspect),Hi=Lo;
    while(Hi<12000 && Full(Hi)<Target)Hi*=1.25;
    if(Full(Hi)<Target*.92)return Reject(TEXT("open ground below budget at the largest pitch"));
    if(Full(Lo)>=Target)Hi=Lo;
    else for(int32 I=0;I<40;++I){const double Mid=(Lo+Hi)*.5;(Full(Mid)<Target ? Lo:Hi)=Mid;}
    const double Ways=LayOut(FMath::CeilToDouble(Hi/10.)*10.);
    TArray<FShop> Kept=Found;const double Area=Fill(Kept,Ways,Target);
    if(Ways>Target*1.08)return Reject(TEXT("open ground above budget at the smallest pitch"));
    if(Area<Target*.92)return Reject(TEXT("open ground below budget"));
    for(const auto& Room:Rooms)if(Room.Floor.Max.X-Room.Floor.Min.X<300)return Reject(TEXT("room too short"));
    const double HX=Envelope().X,HY=Envelope().Y;
    if(HX*2>24000 || HY*2>24000)return Reject(TEXT("arena above 240m"));

    FERProceduralLayout L;L.LayoutSymmetry=EERTemplateSymmetry::HalfTurn;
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

    // Solid mass: the lower half of the arena minus the open ground, on the grid of every
    // rectangle edge; runs merge across, then down. The half-turn gives the upper half.
    const auto Open=Grid.Open();
    TArray<double> Xs{-HX,HX},Ys{-HY,0};
    for(const auto& Q:Open)
    {
        for(double X:{Q.Min.X,Q.Max.X})Xs.AddUnique(FMath::Clamp(X,-HX,HX));
        for(double Y:{Q.Min.Y,Q.Max.Y})Ys.AddUnique(FMath::Clamp(Y,-HY,0.));
    }
    TArray<FRect> Cuts;for(const auto& Room:Rooms)Cuts.Add(Room.Floor);
    for(const auto& Shop:Kept){Cuts.Add(Shop.Floor);Cuts.Add(Shop.Part(Shop.Front,Shop.Back()));}
    for(const auto& Q:Cuts)
    {
        for(double X:{Q.Min.X,Q.Max.X})Xs.AddUnique(X);
        for(double Y:{Q.Min.Y,Q.Max.Y})Ys.AddUnique(FMath::Clamp(Y,-HY,0.));
    }
    Xs.Sort();Ys.Sort();
    // 0 open, 1 mass, 2 under a raised room, 3 over a shop, 4 a yard.
    auto Kind=[&](int32 I,int32 J)
    {
        const FVector2D P((Xs[I]+Xs[I+1])*.5,(Ys[J]+Ys[J+1])*.5);
        for(const auto& Q:Open)if(P.X>Q.Min.X && P.X<Q.Max.X && P.Y>Q.Min.Y && P.Y<Q.Max.Y)return 0;
        auto In=[&](const FRect& Q){return P.X>Q.Min.X && P.X<Q.Max.X && P.Y>Q.Min.Y && P.Y<Q.Max.Y;};
        for(const auto& Room:Rooms)if(In(Room.Floor))return 2;
        for(const auto& Shop:Kept)if(In(Shop.Floor))return Shop.Yard && ((Shop.AlongX ? P.Y:P.X)-Shop.Front)*Shop.Side>ShopMaxDepth ? 4:3;
        return 1;
    };
    struct FRun{int32 X0,X1,Y0,Y1,Kind;};TArray<FRun> Done,Live;
    for(int32 J=0;J+1<Ys.Num();++J)
    {
        TArray<FRun> Row;
        for(int32 I=0;I+1<Xs.Num();)
        {
            const int32 K=Kind(I,J);int32 E=I+1;
            while(E+1<Xs.Num() && Kind(E,J)==K)++E;
            if(K && K!=4)Row.Add({I,E,J,J+1,K});
            I=E;
        }
        TArray<FRun> Next;
        for(auto& Run:Row)
        {
            const int32 Same=Live.IndexOfByPredicate([&](const FRun& U){return U.X0==Run.X0 && U.X1==Run.X1 && U.Kind==Run.Kind;});
            if(Same!=INDEX_NONE){FRun Grown=Live[Same];Grown.Y1=J+1;Next.Add(Grown);Live.RemoveAt(Same);}
            else Next.Add(Run);
        }
        Done.Append(Live);Live=MoveTemp(Next);
    }
    Done.Append(Live);
    for(const auto& Run:Done)
    {
        const FVector Min(Xs[Run.X0],Ys[Run.Y0],0),Max(Xs[Run.X1],Ys[Run.Y1],0);
        const float H=Run.Kind==2 ? Deck:R.StoreyHeight*float(Random.RandRange(2,3));
        // A shop keeps the building over it: the mass starts at its ceiling and the floor stays open.
        const float Z0=Run.Kind==3 ? ShopHeight:0.f;
        Fixed(FVector((Min+Max)*.5)+FVector(0,0,(Z0+H)*.5),FVector(Max-Min)+FVector(0,0,H-Z0),EERBlockMaterial::Brick,true);
        if(Run.Kind==3)continue;
        const FBox Box(Min,Max+FVector(0,0,H));L.InaccessibleGround.Add(Box);L.InaccessibleGround.Add(Box.TransformBy(Turn));
    }
    // Perimeter walls like the other Town families: the backdrop stands behind them.
    Fixed({-HX-20,0,700},{40,HY*2+80,1400},EERBlockMaterial::Brick,true);
    Fixed({0,-HY-20,700},{HX*2,40,1400},EERBlockMaterial::Concrete,true);

    // Shop doors, both halves: street furniture keeps clear of them.
    TArray<FVector> ShopDoors;
    for(const auto& Shop:Kept){const FVector Door(Shop.Point((Shop.U0()+Shop.U1())*.5,Shop.Front),0);ShopDoors.Add(Door);ShopDoors.Add(Turn.TransformPosition(Door));}
    // Ground edges: routes, roofs over covered passages, boards across breaches, furnished streets.
    L.PlanEdgeRoutes.Init(INDEX_NONE,Plan.Edges.Num());
    for(int32 I=0;I<Plan.Edges.Num();++I)
    {
        const auto& E=Plan.Edges[I];const auto& Path=Routes.Routes[I];
        const int32 M=Plan.MateEdge(I);
        if(Path.Num()<2 || (M!=INDEX_NONE && M<I))continue;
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
        const bool FromBase=Plan.Nodes[E.A].Role==EERPlanRole::Base || Plan.Nodes[E.B].Role==EERPlanRole::Base;
        const int32 Index=Route(Points,E.Kind==EERPlanEdgeKind::Covered ? &L.TownInteriorRoutes:(FromBase ? nullptr:&L.TownStreetRoutes));
        L.PlanEdgeRoutes[I]=Index;if(M!=INDEX_NONE)L.PlanEdgeRoutes[M]=Index+1;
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
            else if(E.Kind==EERPlanEdgeKind::Street)Space(Mid,FVector2D(Run*.5-W*.5-40,W*.5-10),Yaw,EERInteriorKind::Street,1|4,400,Doors);
        }
        L.FeatureNames.AddUnique(E.Kind==EERPlanEdgeKind::Covered ? TEXT("Planned.Covered"):(E.Kind==EERPlanEdgeKind::Alley ? TEXT("Planned.Alley"):TEXT("Planned.Street")));
    }
    // Nodes: a lintel marks each choke, the middle is a furnished court.
    for(int32 I=0;I<Plan.Nodes.Num();++I)
    {
        const auto& N=Plan.Nodes[I];
        if(N.Level!=EERPlanLevel::Ground || (N.Team!=0 && !(N.Team==INDEX_NONE && N.Mate>=I)))continue;
        const FVector2D P=Grid.At(N);const float H=Grid.NodeHalf(I);const bool Pair=N.Mate!=I;
        if(N.Role==EERPlanRole::Choke){Fixed(FVector(P,R.StoreyHeight-20),FVector(H*2,H*2,40),EERBlockMaterial::Brick,Pair);L.FeatureNames.AddUnique(TEXT("Planned.Choke"));}
        if(N.Role==EERPlanRole::Mid)
        {
            Space(P,FVector2D(H-40),0,EERInteriorKind::Court,0,400,{FVector(P+FVector2D(H,0),0),FVector(P-FVector2D(H,0),0),FVector(P+FVector2D(0,H),0),FVector(P-FVector2D(0,H),0)});
            L.FeatureNames.AddUnique(TEXT("Planned.Mid"));
        }
    }
    // Where each plan node's routes meet: ground nodes on their square, a raised room at the
    // west end of its floor route, where its ladder lands; the mate room by the half-turn.
    // A ground node owns its square, a base its whole court, up to head height.
    L.PlanNodePositions.Init(FVector::ZeroVector,Plan.Nodes.Num());L.PlanNodeAreas.Init(FBox(ForceInit),Plan.Nodes.Num());
    for(int32 I=0;I<Plan.Nodes.Num();++I)
    {
        const auto& N=Plan.Nodes[I];if(N.Level!=EERPlanLevel::Ground)continue;
        L.PlanNodePositions[I]=FVector(Grid.At(N),100);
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
    const TArray<FVector> Exit{L.Spawn,{Base.X-500,Base.Y-640,100},{Base.X-500,Base.Y,100},{Base.X,Base.Y,100}};
    const TArray<FVector> OtherExit{L.Spawn,{Base.X,Base.Y-460,100},{Base.X+500,Base.Y-460,100},{Base.X+500,Base.Y,100},{Base.X,Base.Y,100}};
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
        TArray<FIntPoint> Path=Routes.Routes[Edge];if(Plan.Edges[Edge].A!=At)Algo::Reverse(Path);
        for(const auto& P:Path)if(Patrol.IsEmpty() || FVector2D(Patrol.Last())!=Grid.At(P))Patrol.Emplace(Grid.At(P),100);
    }
    Algo::Reverse(Patrol);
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
    // The walkable ground must be the plan: every way realized, no unplanned join.
    {
        const auto Policy=ERPlayability::PolicyFor(EERMapArchetype::UrbanTown,Team);
        const auto Graph=ERPlayability::BuildGraph(L,EERMapArchetype::UrbanTown,Policy);
        const auto Fit=ERTacticalPlan::Conformance(Plan,L.PlanNodePositions,L.PlanNodeAreas,Graph,Policy.MergeRadius*2);
        if(!Fit.Conforms())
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
            UE_LOG(LogTemp,Log,TEXT("ER_PLANNED_TOWN_CONFORMANCE seed=%d team=%d unmatched=%d missing=%d unplanned=%d ways=%d/%d extra=%s"),
                C.Seed,Team,Fit.Unmatched.Num(),Fit.Missing.Num(),Fit.Extra.Num(),Fit.RealizedWays,Fit.PlannedWays,*Pairs);
            return Reject(TEXT("plan conformance"));
        }
    }
    L.FeatureNames.Insert(TEXT("Planned"),0);
    for(const FName& Rule:Plan.Rules)L.FeatureNames.AddUnique(*FString::Printf(TEXT("Plan.%s"),*Rule.ToString()));
    L.TacticalPlan=MoveTemp(Plan);
    Out=MoveTemp(L);return true;
}
