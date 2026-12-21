#include "ERResolutionPolicy.h"
#include "ERPerformanceSettings.h"
#include "DynamicResolutionState.h"
#include "LegacyScreenPercentageDriver.h"
#include "Engine/Engine.h"
#include "RHI.h"
#include "GPUProfiler.h"
#include "Misc/App.h"
#include "StereoRendering.h"
#include "HAL/IConsoleManager.h"

namespace
{
class FERResolutionState final : public IDynamicResolutionState
{
    FERResolutionPolicy Policy;
    FRHIGPUFrameTimeHistory::FState History;
    float SampleSeconds=0, LastGpuMs=0;
    bool Enabled=false;
    float Min=.4f,Max=1;
    float ReducedOutput=1;
    double NextAudit=0;
    DynamicRenderScaling::TMap<float> Fractions(float Fraction) const
    {DynamicRenderScaling::TMap<float> Values;Values.SetAll(1.f);Values[GDynamicPrimaryResolutionFraction]=Fraction;return Values;}
public:
    float SceneOutputScale(FIntPoint Viewport)
    {
        ReducedOutput=ERPerformance::Get().ReducedOutputScale(Viewport);
        if(Policy.OutputScale!=1.f && ReducedOutput!=Policy.OutputScale) Policy.SetOutputScale(1.f);
        return Enabled ? Policy.OutputScale : 1.f;
    }
    virtual void ResetHistory() override
    {
        Policy.Reset();
        SampleSeconds=LastGpuMs=0;
        uint64 Cycles;
        while(History.PopFrameCycles(Cycles)!=FRHIGPUFrameTimeHistory::EResult::Empty) {}
    }
    virtual bool IsSupported() const override
    {return GRHISupportsDynamicResolution && !(GEngine->StereoRenderingDevice.IsValid() && GEngine->StereoRenderingDevice->IsStereoEnabled());}
    virtual void SetupMainViewFamily(FSceneViewFamily& Family) override
    {if(Enabled)Family.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(Family,Policy.Fraction,Max));}
    virtual void SetTemporalUpscaler(const UE::Renderer::Private::ITemporalUpscaler* Upscaler) override
    {
        Min=Upscaler ? FMath::Max(.4f,Upscaler->GetMinUpsampleResolutionFraction()):.4f;
        Max=Upscaler ? FMath::Min(1.f,Upscaler->GetMaxUpsampleResolutionFraction()):1.f;
        Policy.Fraction=FMath::Clamp(Policy.Fraction,Min,Max);
    }
    virtual DynamicRenderScaling::TMap<float> GetResolutionFractionsApproximation() const override {return Fractions(Policy.Fraction);}
    virtual DynamicRenderScaling::TMap<float> GetResolutionFractionsUpperBound() const override {return Fractions(Max);}
    virtual void SetEnabled(bool Value) override {Enabled=Value;}
    virtual bool IsEnabled() const override {return Enabled;}
    virtual void ProcessEvent(EDynamicResolutionStateEvent Event) override
    {
        if(!Enabled || Event!=EDynamicResolutionStateEvent::BeginFrame)return;
        const auto& Settings=ERPerformance::Get();
        if(!Settings.Automatic) Policy.Fraction=Settings.ManualPrimary();
#if !UE_BUILD_SHIPPING
        static const bool Audit=FParse::Param(FCommandLine::Get(),TEXT("ERPerformanceAudit"));
        if(!Settings.Automatic && !Audit)return;
#else
        if(!Settings.Automatic)return;
#endif
        // The RHI exposes a thread-safe history of completed frames. Read it
        // once here so a delayed result is neither repeated nor overwritten.
        SampleSeconds=FMath::Min(.1f,SampleSeconds+float(FApp::GetDeltaTime()));
        uint64 Cycles;
        float TotalMs=0;
        int32 Count=0;
        while(History.PopFrameCycles(Cycles)!=FRHIGPUFrameTimeHistory::EResult::Empty)
        {
            const float Ms=float(FPlatformTime::ToMilliseconds64(Cycles));
            if(Ms>0 && Ms<=250){TotalMs+=Ms;++Count;}
        }
        if(Count>0)
        {
            LastGpuMs=TotalMs/Count;
            if(Settings.Automatic) Policy.Update(SampleSeconds,LastGpuMs,Min,Max,float(Settings.ResolutionTargetFPS()),ReducedOutput);
            SampleSeconds=0;
        }
#if !UE_BUILD_SHIPPING
        if(Audit && FPlatformTime::Seconds()>NextAudit)
        {
            NextAudit=FPlatformTime::Seconds()+1;
            UE_LOG(LogTemp,Display,TEXT("ER_RENDER_POLICY gpu=%.2f filtered=%.2f fraction=%.3f direction=%d pending=%.2f stable=%.2f hold=%.2f target=%d output_scale=%.3f"),
                LastGpuMs,Policy.FilteredMs,Policy.Fraction,Policy.Direction,Policy.PendingSeconds,Policy.StableSeconds,Policy.HoldSeconds,
                Settings.Automatic ? Settings.ResolutionTargetFPS() : 0,Policy.OutputScale);
        }
#endif
    }
};
TWeakPtr<FERResolutionState> InstalledGovernor;
}
float ERSceneOutputScale(FIntPoint Viewport)
{
    const auto State=InstalledGovernor.Pin();
    return State ? State->SceneOutputScale(Viewport) : 1.f;
}
void ERInstallResolutionGovernor()
{
    if(!GEngine || !GDynamicRHI || GUsingNullRHI || InstalledGovernor.IsValid())return;
    auto State=MakeShared<FERResolutionState>();InstalledGovernor=State;
    GEngine->ChangeDynamicResolutionStateAtNextFrame(State);
    UE_LOG(LogTemp,Display,TEXT("ER_RENDER_GOVERNOR delay=3s stable=2s hold=4s"));
}
