#pragma once
#include "CoreMinimal.h"

namespace ERPerformance
{
enum class EPreset : uint8 { Competitive, Performance, Balanced, Quality };
// Local graphics preferences only; never change gameplay smoke or destruction.
struct FSettings
{
    // Keep the existing saved manual (0) and automatic (1) selections.
    static constexpr int32 Auto90=2;
    int32 Defaults=0, Automatic=1, Scale=67, AA=0, GI=1, Shadows=2,
        Reflections=1, MotionBlur=0, DepthOfField=0, Effects=2, Textures=2, PostProcess=2, FrameCap=1;
    float ManualPrimary() const { return AA==1 ? 1.f:FMath::Max(.5f,Scale/100.f); }
    int32 ResolutionTargetFPS() const { return Automatic==Auto90 ? 90:60; }
    // Presets persist their component settings, not a preset index.
    bool CompetitiveBudget() const { return Effects==0 && PostProcess==0; }
    bool PerformanceBudget() const { return Effects==1 && PostProcess==1; }
    bool BalancedBudget() const { return Effects==2 && PostProcess==2; }
    float ReducedOutputScale(FIntPoint Viewport) const;
    void Load();
    void Save() const;
    void Apply() const;
    // Local decorative budgets; replicated gameplay state is unaffected.
    int32 BulletHoleLimit() const { return Defaults ? 128:Effects==0 ? 16:Effects==1 ? 32:Effects==2 ? 64:128; }
    int32 ImpactEffectLimit() const { return Defaults ? 64:Effects==0 ? 4:Effects==1 ? 8:Effects==2 ? 16:64; }
    void SelectPreset(EPreset Preset);
    void ApplyPreset(EPreset Preset);
    void PerformancePreset();
    void SetDefaults();
};
FSettings& Get();
// Presentation is independent of graphics presets and their frame caps.
void LoadVSync();
bool VSyncEnabled();
bool CanChangeVSync();
void SetVSync(bool bEnabled);
bool UseGpuOptimizations();
}
