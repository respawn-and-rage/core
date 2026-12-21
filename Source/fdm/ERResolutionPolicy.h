#pragma once
#include "CoreMinimal.h"

// Timing is expressed in seconds so adaptation rates are independent of frame rate.
struct FERResolutionPolicy
{
    // The hold is for a completed adjustment. A fresh scene has no change to protect.
    float Fraction=1, FilteredMs=0, PendingSeconds=0, StableSeconds=0, HoldSeconds=0;
    float SecondsSinceChange=0;
    float OutputScale=1, OutputPendingSeconds=0;
    int32 Direction=0, PendingDirection=0;
    void Reset() { *this=FERResolutionPolicy(); }
    void SetOutputScale(float Scale)
    {
        // Trade TSR output pixels for a higher primary percentage at the
        // same internal render size. Do not lower the existing pixel floor.
        Fraction*=OutputScale/Scale;
        OutputScale=Scale;
        OutputPendingSeconds=PendingSeconds=StableSeconds=SecondsSinceChange=0;
        Direction=PendingDirection=0;
        HoldSeconds=4;
    }
    void Update(float Delta,float GPUMs,float Min=.4f,float Max=1.f,float TargetFPS=60.f,float ReducedOutput=1.f)
    {
        if(!FMath::IsFinite(Delta) || !FMath::IsFinite(GPUMs) || Delta<=0 || GPUMs<=0 || GPUMs>250)return;
        Delta=FMath::Min(Delta,.1f);
        if(ReducedOutput*Max<=Min) ReducedOutput=1.f;
        if(OutputScale!=1.f && OutputScale!=ReducedOutput) SetOutputScale(1.f);
        Min/=OutputScale;
        Fraction=FMath::Clamp(Fraction,Min,Max);
        // Follow the cost of the new scale promptly while adapting. A long
        // filter here keeps dropping pixels after the GPU is already on budget.
        const float TimeConstant=Direction ? .22f:.6f;
        FilteredMs=FilteredMs>0 ? FMath::Lerp(FilteredMs,GPUMs,1-FMath::Exp(-Delta/TimeConstant)):GPUMs;
        // Keep the same relative tolerance, settling thresholds and response
        // to overload at either frame rate.
        const float RelativeMs=FilteredMs*(TargetFPS/60.f);
        // Only shrink the reconstruction after sustained overload at the
        // primary floor. Recover after primary detail and headroom return.
        const bool Reduce=OutputScale==1.f && ReducedOutput<1.f && Fraction<=Min+.001f && RelativeMs>1000.f/56;
        const bool Restore=OutputScale<1.f && Fraction>=.8f*Max && RelativeMs<1000.f/66;
        OutputPendingSeconds=Reduce || Restore ? OutputPendingSeconds+Delta : 0;
        if(OutputPendingSeconds>=3 && HoldSeconds<=0)
        {
            SetOutputScale(Reduce ? ReducedOutput : 1.f);
            return;
        }
        if(HoldSeconds>0){HoldSeconds=FMath::Max(0.f,HoldSeconds-Delta);return;}
        if(!Direction)
        {
            const int32 Want=RelativeMs>1000.f/56 && Fraction>Min+.001f ? -1:
                (RelativeMs<1000.f/66 && Fraction<Max-.001f ? 1:0);
            PendingSeconds=Want && Want==PendingDirection ? PendingSeconds+Delta:0;
            PendingDirection=Want;
            if(PendingSeconds<3)return;
            Direction=Want;PendingSeconds=0;StableSeconds=0;
        }
        // Leave half a millisecond for scheduling and presentation.
        const float BudgetMs=1000.f/TargetFPS-.5f;
        const float Target=FMath::Clamp(Fraction*FMath::Sqrt(BudgetMs/FilteredMs),Min,Max);
        // Give the temporal upscaler time at each scale while keeping the same slew rate.
        constexpr float MinChangeInterval=.130f;
        SecondsSinceChange+=Delta;
        if(SecondsSinceChange>=MinChangeInterval)
        {
            if((Direction<0 && Target<Fraction) || (Direction>0 && Target>Fraction))
            {
                const float StepSeconds=FMath::Min(SecondsSinceChange,MinChangeInterval+Delta);
                const float DownRate=FMath::GetMappedRangeValueClamped(FVector2f(18,24),FVector2f(.08f,.18f),RelativeMs);
                Fraction=FMath::FInterpConstantTo(Fraction,Target,StepSeconds,Direction<0 ? DownRate:.05f);
                SecondsSinceChange=0;
            }
        }
        const bool AtLimit=Direction<0 ? Fraction<=Min+.001f:Fraction>=Max-.001f;
        const bool Settled=Direction<0 ? RelativeMs<=1000.f/58:RelativeMs>=1000.f/63;
        StableSeconds=Settled || AtLimit ? StableSeconds+Delta:0;
        if(StableSeconds>=2){Direction=PendingDirection=0;PendingSeconds=StableSeconds=SecondsSinceChange=0;HoldSeconds=4;}
    }
};

// Installs one engine governor, preserving the viewport/output cap and HUD.
void ERInstallResolutionGovernor();
float ERSceneOutputScale(FIntPoint Viewport);
