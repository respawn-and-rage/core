#pragma once

#include "CoreMinimal.h"

// Local presentation only. Preserve the authored 60 Hz response over elapsed
// time, including on frames longer than the old interpolation time constant.
namespace ERViewMotion
{
inline float Retention(float Speed, float Seconds)
{
    return FMath::Pow(1.f - Speed / 60.f, 60.f * Seconds);
}

inline void AdvanceStep(float& Phase, FVector& Offset, float Seconds, float GroundSpeed, bool Crouched)
{
    if (Seconds <= 0) return;
    if (GroundSpeed <= 5.f)
    {
        Offset *= Retention(14.f, Seconds);
        if (Offset.IsNearlyZero(.001f)) { Offset = FVector::ZeroVector; Phase = 0; }
        return;
    }

    // Integrate the low-pass response to a moving sine, not a single sample
    // at the end of the frame. The lateral cycle lasts two vertical steps.
    static const double Rate = -60.0 * FMath::Loge(1.0 - 14.0 / 60.0);
    const double Keep = FMath::Exp(-Rate * Seconds);
    const double Omega = GroundSpeed * (2.0 * UE_DOUBLE_PI / 140.0);
    const double Next = Phase + Omega * Seconds;
    const double Strength = FMath::Min(GroundSpeed / (1500.0 / 3.6), 1.0) * (Crouched ? .5 : 1.0);
    const auto Follow = [&](double Current, double Frequency, double Amplitude)
    {
        const double Ratio = Omega * Frequency / Rate;
        const auto Wave = [Ratio](double Angle) { return FMath::Sin(Angle) - Ratio * FMath::Cos(Angle); };
        return Current * Keep + Strength * Amplitude * (Wave(Next * Frequency) - Keep * Wave(Phase * Frequency)) / (1.0 + Ratio * Ratio);
    };
    Offset.Y = Follow(Offset.Y, .5, .25);
    Offset.Z = Follow(Offset.Z, 1, .70);
    Phase = float(FMath::Fmod(Next, 4.0 * UE_DOUBLE_PI));
}
}
