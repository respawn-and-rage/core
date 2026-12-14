#pragma once
#include "CoreMinimal.h"

namespace ERGrenadeBallistics
{
inline FVector Throw(FRotator Aim,float Speed,float Range,FVector Movement,bool bOverhead=true)
{
    // Standard hand grenades use 11 m/s overarm and 6 m/s underhand before trajectory modifiers.
    const float EffectiveSpeed=Speed*(bOverhead ? 11.f/12.f : .5f);
    FVector Velocity=(Aim.Vector()+FVector(0,0,.35f)).GetSafeNormal()*EffectiveSpeed;
    const float HorizontalRange=FMath::Clamp(Range,1.f,2.f);
    Velocity.X*=HorizontalRange;Velocity.Y*=HorizontalRange;
    // Pitch controls effort, reaching +20% at +45 and -20% at -45 degrees.
    const float Effort=1.f+.2f*FMath::Clamp(FRotator::NormalizeAxis(Aim.Pitch)/45.f,-1.f,1.f);
    return Velocity*Effort+Movement;
}
}
