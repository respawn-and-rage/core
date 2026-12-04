#pragma once
#include "ERCellMesher.h"

namespace ERCellVoronoi
{
    FVector Site(const FERCellPanel& P, const FERCellId& Id);
    // Every point has a site within this distance (the site of its own bin).
    inline double Radius(const FERCellPanel& P) { return .86 * P.Cell.Size(); }
    void Build(const FERCellWorld& World, int32 Chunk, TArray<ERCellMesh::FQuad>& Out);
}
