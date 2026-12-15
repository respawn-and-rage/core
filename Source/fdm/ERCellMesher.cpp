#include "ERCellMesher.h"

void ERCellMesh::BuildFaces(const FERCellWorld& World, int32 ChunkIndex, TArray<FQuad>& Quads,bool FracturesOnly)
{
    Quads.Reset();
    const auto& C = World.GetChunks()[ChunkIndex];
    const auto& P = World.GetPanels()[C.Panel];
    if (C.AliveCount == 0) return;
    const FIntVector Ext(C.SX, P.Dims.Y, C.SZ);
    auto Alive = [&](const FIntVector& L) { return World.IsAlive(C.Panel, C.X0 + L.X, L.Y, C.Z0 + L.Z); };
    // Only split faces touching a displaced corner. Intact stretches keep their
    // merged faces. Pin chunk seams so a neighbor can rebuild independently.
    TMap<FIntVector,FVector3f> Corners;
    if(P.bIrregularFracture && C.AliveCount<Ext.X*Ext.Y*Ext.Z)
    {
        for(int32 X=0;X<Ext.X;++X)
            for(int32 Y=0;Y<Ext.Y;++Y)
                for(int32 Z=0;Z<Ext.Z;++Z)
                {
                    if(Alive({X,Y,Z}) || !World.WasInitiallyAlive({C.Panel,C.X0+X,Y,C.Z0+Z}))continue;
                    for(int32 DX=0;DX<=1;++DX)
                        for(int32 DY=0;DY<=1;++DY)
                            for(int32 DZ=0;DZ<=1;++DZ)
                            {
                                const FIntVector Key(X+DX,Y+DY,Z+DZ);
                                if(Key.X==0 || Key.X==Ext.X || (Key.Z==0 && C.Z0>0) ||
                                    (Key.Z==Ext.Z && C.Z0+Ext.Z<P.Dims.Z) || Corners.Contains(Key))continue;
                                const FIntVector Grid=Key+FIntVector(C.X0,0,C.Z0);
                                // A thin board shares its fracture outline on both skins.
                                FIntVector Seed=Grid;
                                if(P.Dims.Y==1)Seed.Y=0;
                                // A broken floor keeps a jagged outline in plan, but the
                                // upper course cannot project over the lower riser.
                                if(P.bVerticalFractureEdges)Seed.Z=0;
                                FRandomStream Random(static_cast<int32>(GetTypeHash(Seed)));
                                FVector Position(Grid.X,Grid.Y,Grid.Z);
                                for(int32 Axis=0;Axis<3;++Axis)
                                    if(Grid[Axis]>0 && Grid[Axis]<P.Dims[Axis])
                                        Position[Axis]+=Random.FRandRange(-.26f,.26f);
                                Corners.Add(Key,FVector3f(Position*P.Cell));
                            }
                }
    }
    TArray<uint8> Mask;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        const int32 U = (Axis + 1) % 3, V = (Axis + 2) % 3;
        for (int32 Sign : {-1, 1})
            for (int32 D = 0; D < Ext[Axis]; ++D)
            {
                Mask.SetNumZeroed(Ext[U] * Ext[V]);
                bool bAny = false;
                for (int32 B = 0; B < Ext[V]; ++B)
                    for (int32 A = 0; A < Ext[U]; ++A)
                    {
                        FIntVector L; L[Axis] = D; L[U] = A; L[V] = B;
                        FIntVector N = L; N[Axis] += Sign;
                        const bool bFace = Alive(L) && !Alive(N) && (!FracturesOnly || World.WasInitiallyAlive({C.Panel,C.X0+N.X,N.Y,C.Z0+N.Z}));
                        uint8 Face=bFace ? 1:0;
                        if(bFace && !Corners.IsEmpty())
                        {
                            FIntVector Key=L;
                            if(Sign>0)++Key[Axis];
                            for(int32 DU=0;DU<=1;++DU)
                                for(int32 DV=0;DV<=1;++DV)
                                {
                                    Key[U]=A+DU;
                                    Key[V]=B+DV;
                                    if(Corners.Contains(Key))Face=2;
                                }
                        }
                        Mask[A + Ext[U] * B] = Face; bAny |= bFace;
                    }
                if (!bAny) continue;
                for (int32 B = 0; B < Ext[V]; ++B)
                    for (int32 A = 0; A < Ext[U]; ++A)
                    {
                        if (!Mask[A + Ext[U] * B]) continue;
                        int32 A1 = A + 1;
                        const bool Merge=Mask[A + Ext[U]*B]==1;
                        while (Merge && A1 < Ext[U] && Mask[A1 + Ext[U] * B]==1) ++A1;
                        int32 B1 = B + 1;
                        for (; Merge && B1 < Ext[V]; ++B1)
                        {
                            bool bRow = true;
                            for (int32 K = A; K < A1 && bRow; ++K) bRow = Mask[K + Ext[U] * B1] == 1;
                            if (!bRow) break;
                        }
                        for (int32 Y = B; Y < B1; ++Y) for (int32 X = A; X < A1; ++X) Mask[X + Ext[U] * Y] = 0;
                        auto Corner = [&](int32 CU, int32 CV)
                        {
                            FIntVector Key;
                            Key[Axis]=D+(Sign>0 ? 1:0);Key[U]=CU;Key[V]=CV;
                            if(const auto* Moved=Corners.Find(Key))return *Moved;
                            FVector Cell; Cell[Axis] = D + (Sign > 0 ? 1 : 0); Cell[U] = CU; Cell[V] = CV;
                            Cell.X += C.X0; Cell.Z += C.Z0;
                            return FVector3f(Cell * P.Cell);
                        };
                        FQuad& Q = Quads.AddDefaulted_GetRef();
                        Q.Corner[0] = Corner(A, B); Q.Corner[1] = Corner(A1, B); Q.Corner[2] = Corner(A1, B1); Q.Corner[3] = Corner(A, B1);
                        Q.Normal = FVector3f::ZeroVector; Q.Normal[Axis] = Sign;
                        // Unreal front faces wind clockwise seen from the normal side:
                        // (c1-c0) x (c2-c0) points away from it, as in FRectangleMeshGenerator.
                        if (FVector3f::DotProduct((Q.Corner[1] - Q.Corner[0]) ^ (Q.Corner[2] - Q.Corner[0]), Q.Normal) > 0) Swap(Q.Corner[1], Q.Corner[3]);
                        if(!Merge)Q.Normal=((Q.Corner[3]-Q.Corner[1])^(Q.Corner[2]-Q.Corner[0])).GetSafeNormal();
                    }
            }
    }
}

void ERCellMesh::BuildBoxes(const FERCellWorld& World, int32 ChunkIndex, TArray<FBox>& Boxes)
{
    Boxes.Reset();
    const auto& C = World.GetChunks()[ChunkIndex];
    const auto& P = World.GetPanels()[C.Panel];
    if (C.AliveCount == 0) return;
    const int32 NY = P.Dims.Y;
    TBitArray<> Used(false, C.SX * C.SZ * NY);
    auto Free = [&](int32 X, int32 Y, int32 Z)
    {
        const int32 I = FERCellWorld::CellIndex(C, X, Y, Z);
        return !Used[I] && ((C.Alive[I >> 6] >> (I & 63)) & 1);
    };
    for (int32 Y = 0; Y < NY; ++Y)
        for (int32 Z = 0; Z < C.SZ; ++Z)
            for (int32 X = 0; X < C.SX; ++X)
            {
                if (!Free(X, Y, Z)) continue;
                int32 X1 = X + 1, Z1 = Z + 1, Y1 = Y + 1;
                while (X1 < C.SX && Free(X1, Y, Z)) ++X1;
                for (bool bGrow = true; bGrow && Z1 < C.SZ; )
                {
                    for (int32 K = X; K < X1 && bGrow; ++K) bGrow = Free(K, Y, Z1);
                    if (bGrow) ++Z1;
                }
                for (bool bGrow = true; bGrow && Y1 < NY; )
                {
                    for (int32 KZ = Z; KZ < Z1 && bGrow; ++KZ) for (int32 KX = X; KX < X1 && bGrow; ++KX) bGrow = Free(KX, Y1, KZ);
                    if (bGrow) ++Y1;
                }
                for (int32 KY = Y; KY < Y1; ++KY) for (int32 KZ = Z; KZ < Z1; ++KZ) for (int32 KX = X; KX < X1; ++KX) Used[FERCellWorld::CellIndex(C, KX, KY, KZ)] = true;
                Boxes.Add(FBox(FVector(C.X0 + X, Y, C.Z0 + Z) * P.Cell, FVector(C.X0 + X1, Y1, C.Z0 + Z1) * P.Cell));
            }
}
