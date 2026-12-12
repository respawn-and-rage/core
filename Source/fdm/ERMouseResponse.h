#pragma once

#include "CoreMinimal.h"

namespace ERMouseResponse
{
// IA_Look scales by 0.18. Keep the 0.16 midpoint and the logarithmic slider.
inline float Multiplier(float Sensitivity)
{
    return (0.16f / 0.18f) * FMath::Pow(4.f, 2.f * Sensitivity - 1.f);
}

inline FVector2D Apply(const FVector2D& LookDelta, float Sensitivity, float ZoomGain)
{
    return LookDelta * Multiplier(Sensitivity) * ZoomGain;
}
}
