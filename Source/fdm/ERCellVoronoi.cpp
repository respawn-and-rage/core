#include "ERCellVoronoi.h"

FVector ERCellVoronoi::Site(const FERCellPanel& P,const FERCellId& Id)
{
    FRandomStream R(static_cast<int32>(GetTypeHash(Id)));
    FVector S(Id.X,Id.Y,Id.Z);
    for(int32 A=0;A<3;++A)S[A]+=.14+.72*R.GetFraction();
    return S*P.Cell;
}

namespace ERCellVoronoi
{
using FPolygon=TArray<FVector,TInlineAllocator<16>>;
struct FSeed { FVector Position; bool Solid; };

// Clip a convex face to the half space containing the owning site.
static void Clip(FPolygon& Poly,const FVector& Origin,const FVector& N)
{
    if(Poly.IsEmpty())return;
    // Most bisectors miss an already clipped face. Avoid rebuilding it.
    bool Outside=false,Inside=false;
    for(const FVector& V:Poly)
    {
        if(((V-Origin)|N)>0)Outside=true;
        else Inside=true;
        if(Outside && Inside)break;
    }
    if(!Outside)return;
    if(!Inside){Poly.Reset();return;}
    FPolygon Next;
    FVector A=Poly.Last();
    double DA=(A-Origin)|N;
    for(const FVector& B:Poly)
    {
        const double DB=(B-Origin)|N;
        if((DA>0)!=(DB>0))Next.Add(A+(B-A)*(DA/(DA-DB)));
        if(DB<=0)Next.Add(B);
        A=B;
        DA=DB;
    }
    Poly=MoveTemp(Next);
}

static FPolygon Rectangle(const FBox& Box,int32 Axis,int32 Side)
{
    const int32 U=(Axis+1)%3,V=(Axis+2)%3;
    FVector A=Box.Min;
    if(Side>0)A[Axis]=Box.Max[Axis];
    FVector B=A,D=A;
    B[U]=Box.Max[U];
    D[V]=Box.Max[V];
    return {A,B,B+D-A,D};
}

static void Emit(const FPolygon& Poly,const FVector& N,TArray<ERCellMesh::FQuad>& Out)
{
    for(int32 I=2;I<Poly.Num();++I)
    {
        FVector3f A(Poly[0]),B(Poly[I-1]),C(Poly[I]),Normal(N);
        const float Area=((B-A)^(C-A))|Normal;
        if(FMath::Abs(Area)<1.e-6f)continue;
        if(Area>0)Swap(B,C);
        // A repeated final corner denotes a single triangle in the face cache.
        Out.Add(ERCellMesh::FQuad{{A,B,C,C},Normal});
    }
}

void Build(const FERCellWorld& World,int32 Chunk,TArray<ERCellMesh::FQuad>& Out)
{
    const auto& C=World.GetChunks()[Chunk];
    const auto& P=World.GetPanels()[C.Panel];
    const double R=Radius(P);
    const FVector End=FVector(P.Dims)*P.Cell;
    // Tiles only bound the work. Sites across tile and chunk seams compete on
    // equal terms. No tile wall is emitted inside the slab.
    auto Tile=[&](auto&& Self,FIntVector Lo,FIntVector Hi)->void
    {
        const FBox Box(FVector(Lo)*P.Cell,FVector(Hi)*P.Cell);
        FIntVector L,H;
        for(int32 A=0;A<3;++A)
        {
            const int32 Pad=FMath::CeilToInt32(R/P.Cell[A]);
            L[A]=FMath::Max(0,Lo[A]-Pad);
            H[A]=FMath::Min(P.Dims[A],Hi[A]+Pad);
        }
        bool Solid=false,Empty=false;
        for(int32 X=L.X;X<H.X && !(Solid && Empty);++X)
            for(int32 Y=L.Y;Y<H.Y;++Y)
                for(int32 Z=L.Z;Z<H.Z;++Z)
                {
                    const bool Alive=World.IsAlive(C.Panel,X,Y,Z);
                    Solid|=Alive;
                    Empty|=!Alive;
                }
        if(!Solid)return;
        const int32 Split=Hi.X-Lo.X>Hi.Y-Lo.Y ? 0:1;
        if(Empty && Hi[Split]-Lo[Split]>5)
        {
            FIntVector MidLo=Lo,MidHi=Hi;
            MidLo[Split]=MidHi[Split]=(Lo[Split]+Hi[Split])/2;
            Self(Self,Lo,MidHi);
            Self(Self,MidLo,Hi);
            return;
        }
        TArray<FSeed> Seeds;
        if(Empty)
            for(int32 X=L.X;X<H.X;++X)
                for(int32 Y=L.Y;Y<H.Y;++Y)
                    for(int32 Z=L.Z;Z<H.Z;++Z)
                    {
                        const FERCellId Id{C.Panel,X,Y,Z};
                        const FVector S=Site(P,Id);
                        if(Box.ComputeSquaredDistanceToPoint(S)<=R*R)Seeds.Add(FSeed{S,World.IsAlive(Id)});
                    }
        auto Exterior=[&](auto&& Visit)
        {
            for(int32 A=0;A<3;++A)for(int32 Sign:{-1,1})
            {
                if(Sign<0 ? Box.Min[A]!=0:Box.Max[A]!=End[A])continue;
                FVector N=FVector::ZeroVector;
                N[A]=Sign;
                Visit(Rectangle(Box,A,Sign),N);
            }
        };
        if(!Empty)
        {
            Exterior([&](const FPolygon& Face,const FVector& N){Emit(Face,N,Out);});
            return;
        }
        for(const FSeed& S:Seeds)
        {
            if(!S.Solid)continue;
            TArray<const FSeed*,TInlineAllocator<96>> Near;
            for(const FSeed& T:Seeds)
                if(&T!=&S && FVector::DistSquared(S.Position,T.Position)<=4*R*R)Near.Add(&T);
            auto Finish=[&](FPolygon Face,const FVector& N,const FSeed* Across)
            {
                for(const FSeed* T:Near)
                {
                    if(T==Across)continue;
                    if(Face.Num()<3)return;
                    Clip(Face,(S.Position+T->Position)*.5,T->Position-S.Position);
                }
                Emit(Face,N,Out);
            };
            Exterior([&](const FPolygon& Face,const FVector& N){Finish(Face,N,nullptr);});
            for(const FSeed* T:Near)
            {
                if(T->Solid)continue;
                const FVector M=(S.Position+T->Position)*.5;
                const FVector N=(T->Position-S.Position).GetSafeNormal();
                FVector U,V;
                N.FindBestAxisVectors(U,V);
                U*=R;
                V*=R;
                FPolygon Face{M-U-V,M+U-V,M+U+V,M-U+V};
                for(int32 A=0;A<3;++A)
                {
                    FVector Axis=FVector::ZeroVector;
                    Axis[A]=1;
                    Clip(Face,Box.Max,Axis);
                    Clip(Face,Box.Min,-Axis);
                }
                Finish(MoveTemp(Face),N,T);
            }
        }
    };
    Tile(Tile,{C.X0,0,C.Z0},{C.X0+C.SX,P.Dims.Y,C.Z0+C.SZ});
}
}
