#pragma once
#include "CoreMinimal.h"
#include "ERCellWorld.h"
#include "ERPanelRender.h"

// Aggregated geometry for one chunk, in panel-local centimetres. Faces exist
// only between an alive cell and empty space (also across chunk borders);
// fully internal faces are never generated.
namespace ERCellMesh
{
    struct FQuad { FVector3f Corner[4]; FVector3f Normal; };
    // Separate coincident outer faces by fractions of a millimetre. Move shared
    // corners together, including after a rebuild. Interior cuts and UVs stay put.
    struct FRenderShell
    {
        FVector3f Extent;
        double Margin;
        explicit FRenderShell(const FERCellPanel& Panel)
            : Extent(FVector(Panel.Dims)*Panel.Cell),
              Margin(Panel.bIrregularFracture || Panel.bVoronoi ? 0. : ERPanelRender::Margin(Panel.Material)) {}
        FVector3d Position(const FVector3f& Corner) const
        {
            FVector3d Result(Corner);
            if(Margin>0.)
                for(int32 Axis=0;Axis<3;++Axis)
                {
                    if(Corner[Axis]==0.f) Result[Axis]-=Margin;
                    else if(FMath::IsNearlyEqual(Corner[Axis],Extent[Axis],.001f)) Result[Axis]+=Margin;
                }
            return Result;
        }
    };
    void BuildFaces(const FERCellWorld& World, int32 Chunk, TArray<FQuad>& Quads,bool FracturesOnly=false);
    // Greedy maximal boxes over the chunk's alive cells, deterministic order.
    void BuildBoxes(const FERCellWorld& World, int32 Chunk, TArray<FBox>& Boxes);
}
