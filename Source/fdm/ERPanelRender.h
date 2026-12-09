#pragma once
#include "ERBlockWorld.h"

namespace ERPanelRender
{
    // One deterministic outer plane per block material, in centimetres.
    inline double Margin(EERBlockMaterial Material)
    {
        return .01*(1+int32(Material));
    }

    // Fixed boxes use the 100 cm cube. Preserve mirrored axes and the centre.
    inline FTransform Box(FTransform Transform,EERBlockMaterial Material)
    {
        FVector Scale=Transform.GetScale3D();
        const double Extra=2.*Margin(Material)/100.;
        for(int32 Axis=0;Axis<3;++Axis)
            Scale[Axis]+=Scale[Axis]<0 ? -Extra:Extra;
        Transform.SetScale3D(Scale);
        return Transform;
    }
}
