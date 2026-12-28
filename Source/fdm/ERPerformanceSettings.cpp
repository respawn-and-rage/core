#include "ERPerformanceSettings.h"
#include "EROutdoorBackdrop.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CommandLine.h"
#if PLATFORM_MAC && !UE_BUILD_SHIPPING
#include "Mac/ERLabPresentation.h"
#endif

namespace ERPerformance
{
namespace
{
const int32 FrameCaps[]={60,90,120,144,0};
const TCHAR* Section=TEXT("EclipseRecoil.Performance");
IConsoleVariable* VSyncVariable()
{
    static auto* Variable=IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"));
    return Variable;
}
void Set(const TCHAR* Name, float Value)
{
    if(auto* Variable=IConsoleManager::Get().FindConsoleVariable(Name))
        Variable->Set(Value,ECVF_SetByGameOverride);
}
// Remove only our override when switching back. Keep the platform's underlying
// scalability values, including the exact shadow settings used by Balanced.
void OverrideBudget(const TCHAR* Name, bool Enabled, float Value)
{
    static const FName Tag(TEXT("ERPerformanceBudget"));
    if(auto* Variable=IConsoleManager::Get().FindConsoleVariable(Name))
    {
        if(Enabled) Variable->Set(Value,ECVF_SetByGameOverride,Tag);
        else Variable->Unset(ECVF_SetByGameOverride,Tag);
    }
}
}
FSettings& Get() { static FSettings Settings; return Settings; }
bool VSyncEnabled()
{
    const auto* Variable=VSyncVariable();
    return Variable && Variable->GetInt()!=0;
}
bool CanChangeVSync()
{
    const auto* Variable=VSyncVariable();
    return Variable && (Variable->GetFlags() & ECVF_SetByMask)<=ECVF_SetByGameOverride;
}
void LoadVSync()
{
    auto* Variable=VSyncVariable();
    if(!Variable || (Variable->GetFlags() & ECVF_SetByMask)>ECVF_SetByCommandline) return;
    // UE defers the launch flags until the first tick. Resolve them before
    // the presenter starts, without writing them back to the player's profile.
    const bool ForceOn=FParse::Param(FCommandLine::Get(),TEXT("VSync"));
    if(ForceOn || FParse::Param(FCommandLine::Get(),TEXT("NoVSync")))
    {
        Variable->Set(ForceOn ? 1:0,ECVF_SetByCommandline);
        return;
    }
    bool Enabled=false;
    if(CanChangeVSync() && GConfig->GetBool(Section,TEXT("VSync"),Enabled,GGameUserSettingsIni))
        Variable->Set(Enabled ? 1:0,ECVF_SetByGameOverride);
}
void SetVSync(bool bEnabled)
{
    if(!CanChangeVSync()) return;
    VSyncVariable()->Set(bEnabled ? 1:0,ECVF_SetByGameOverride);
#if PLATFORM_MAC && !UE_BUILD_SHIPPING
    ERLabPresentation::SetVSync(bEnabled);
#endif
    GConfig->SetBool(Section,TEXT("VSync"),bEnabled,GGameUserSettingsIni);
    GConfig->Flush(false,GGameUserSettingsIni);
}
bool UseGpuOptimizations()
{
#if UE_BUILD_SHIPPING
    return true;
#else
    static const bool Enabled=!FParse::Param(FCommandLine::Get(),TEXT("ERBaselineGPU"));
    return Enabled;
#endif
}
float FSettings::ReducedOutputScale(FIntPoint Viewport) const
{
    if(!Automatic || AA!=0 || !UseGpuOptimizations() || Viewport.X<3840 || Viewport.Y<2160) return 1.f;
    if(BalancedBudget()) return 900.f/1080.f;
    return 1.f;
}
void FSettings::Load()
{
    if(!GConfig->GetInt(Section,TEXT("Defaults"),Defaults,GGameUserSettingsIni))
    {
        int32 SavedScale=0;
        Defaults=GConfig->GetInt(Section,TEXT("Scale"),SavedScale,GGameUserSettingsIni) ? 0:1;
    }
    Defaults=FMath::Clamp(Defaults,0,1);
    GConfig->GetInt(Section,TEXT("Automatic"),Automatic,GGameUserSettingsIni);
    Automatic=FMath::Clamp(Automatic,0,Auto90);
    GConfig->GetInt(Section,TEXT("Scale"),Scale,GGameUserSettingsIni);
    Scale=FMath::Clamp(Scale,1,100);
    // Old presets saved TAAU as AA=2. Move those profiles to stabilized TSR once,
    // preserving spatial TAA and any explicit choice made in the new menu.
    if(!GConfig->GetInt(Section,TEXT("Antialiasing"),AA,GGameUserSettingsIni) &&
        GConfig->GetInt(Section,TEXT("AA"),AA,GGameUserSettingsIni) && AA==2) AA=0;
    AA=FMath::Clamp(AA,0,2);
    GConfig->GetInt(Section,TEXT("Shadows"),Shadows,GGameUserSettingsIni);
    Shadows=FMath::Clamp(Shadows,1,3);
    GConfig->GetInt(Section,TEXT("Reflections"),Reflections,GGameUserSettingsIni);
    Reflections=FMath::Clamp(Reflections,0,2);
    GConfig->GetInt(Section,TEXT("MotionBlur"),MotionBlur,GGameUserSettingsIni);
    MotionBlur=FMath::Clamp(MotionBlur,0,1);
    GConfig->GetInt(Section,TEXT("DepthOfField"),DepthOfField,GGameUserSettingsIni);
    DepthOfField=FMath::Clamp(DepthOfField,0,1);
    GConfig->GetInt(Section,TEXT("Effects"),Effects,GGameUserSettingsIni);
    Effects=FMath::Clamp(Effects,0,3);
    GConfig->GetInt(Section,TEXT("Textures"),Textures,GGameUserSettingsIni);
    Textures=FMath::Clamp(Textures,0,3);
    GConfig->GetInt(Section,TEXT("PostProcess"),PostProcess,GGameUserSettingsIni);
    PostProcess=FMath::Clamp(PostProcess,0,3);
    GConfig->GetInt(Section,TEXT("FrameCap"),FrameCap,GGameUserSettingsIni);
    FrameCap=FMath::Clamp(FrameCap,0,int32(UE_ARRAY_COUNT(FrameCaps))-1);
    if(!GConfig->GetInt(Section,TEXT("GI"),GI,GGameUserSettingsIni)) GI=Effects>=2 ? 1:0;
    GI=FMath::Clamp(GI,0,1);
    if(Defaults) *this=FSettings();
}
void FSettings::Save() const
{
    GConfig->SetInt(Section,TEXT("Defaults"),Defaults,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("Automatic"),Automatic,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("Scale"),Scale,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("Antialiasing"),AA,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("GI"),GI,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("Shadows"),Shadows,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("Reflections"),Reflections,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("MotionBlur"),MotionBlur,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("DepthOfField"),DepthOfField,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("Effects"),Effects,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("Textures"),Textures,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("PostProcess"),PostProcess,GGameUserSettingsIni);
    GConfig->SetInt(Section,TEXT("FrameCap"),FrameCap,GGameUserSettingsIni);
    GConfig->Flush(false,GGameUserSettingsIni);
}
void FSettings::Apply() const
{
    const bool Competitive=UseGpuOptimizations() && CompetitiveBudget();
    const bool Balanced=UseGpuOptimizations() && BalancedBudget();
    // Keep Balanced's light reach, fog and shadow coverage on every
    // profile. Changing the shadow group itself also changes which lights reach a room.
    Set(TEXT("sg.GlobalIlluminationQuality"),GI);
    EROutdoorBackdrop::SetFallbackLighting(GI==0);
    Set(TEXT("r.DynamicGlobalIlluminationMethod"),GI);
    // Keep the full budget for new surfaces and invalidations. Only spread
    // background material recaptures of existing Lumen pages over more frames.
    Set(TEXT("r.LumenScene.SurfaceCache.CardCaptureRefreshFraction"),Effects < 3 ? .03125f : .125f);
    // Medium GI uses the irradiance field in UE 5.8. Keep its spatial resolution
    // and full-resolution short-range occlusion, with less work per frame.
    OverrideBudget(TEXT("r.Lumen.IrradianceFieldGather.NumProbesToTraceBudget"),Balanced && GI!=0,80);
    OverrideBudget(TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO.HorizonSearch.StepsPerSlice"),Balanced && GI!=0,2);
#if WITH_EDITOR
    // Standalone -game uses the editor binary, including its fullscreen
    // missing-sky-pixels diagnostic. Keep it available in the actual editor.
    if (!GIsEditor) Set(TEXT("r.SkyAtmosphere.EditorNotifications"),0);
#endif
    Set(TEXT("r.Lumen.HardwareRayTracing"),0);
    Set(TEXT("r.RayTracing.ForceAllRayTracingEffects"),0);
    Set(TEXT("sg.ShadowQuality"),2);
    Set(TEXT("r.ShadowQuality"),5);
    Set(TEXT("r.Shadow.DistanceScale"),1);
    // Only change directional filtering for the sun and sky fills. Release both
    // overrides together so higher presets recover the platform's shadow group.
    const bool LowShadows=UseGpuOptimizations() && Shadows==1 && !GI;
    const bool PCSS=LowShadows && (Competitive || PerformanceBudget());
    OverrideBudget(TEXT("r.Shadow.Virtual.ProjectionMethodDirectional"),PCSS,1);
    OverrideBudget(TEXT("r.Shadow.Virtual.PCSS.SampleCountDirectional"),PCSS,Competitive ? 8:16);
    // Retain the Competitive ray budget when forcing SMRT for comparisons.
    OverrideBudget(TEXT("r.Shadow.Virtual.SMRT.RayCountDirectional"),LowShadows && Competitive,4);
    const int32 DynamicReflections=GI ? Reflections:FMath::Min(Reflections,1);
    Set(TEXT("sg.ReflectionQuality"),DynamicReflections==2 ? 3:1);
    Set(TEXT("sg.PostProcessQuality"),PostProcess);
    OverrideBudget(TEXT("r.BloomQuality"),Competitive || Balanced,Competitive ? 3:4);
    Set(TEXT("r.AmbientOcclusionLevels"),-1);
    Set(TEXT("r.AmbientOcclusionMaxQuality"),Competitive ? 25 : Balanced ? 55 : 100);
    Set(TEXT("r.AmbientOcclusionMipLevelFactor"),.6f);
    Set(TEXT("r.AmbientOcclusionRadiusScale"),1.5f);
    Set(TEXT("r.Tonemapper.Quality"),5);
    Set(TEXT("t.MaxFPS"),FrameCaps[FrameCap]);
    Set(TEXT("p.ClothPhysics"),Effects>0);
    Set(TEXT("r.AntiAliasingMethod"),AA==0 ? 4:2);
    Set(TEXT("r.TemporalAA.Upsampling"),AA==1 ? 0:1);
    Set(TEXT("r.TSR.History.ScreenPercentage"),100);
    Set(TEXT("r.TSR.History.UpdateQuality"),Competitive ? 1:2);
    OverrideBudget(TEXT("r.TSR.Resurrection"),Competitive || Balanced,0);
    Set(TEXT("r.TSR.ShadingRejection.Flickering"),1);
    Set(TEXT("r.TemporalAA.Quality"),2);
    Set(TEXT("r.Shadow.Virtual.OnePassProjection.MaxLightsPerPixel"),16);
    Set(TEXT("r.Shadow.MaxResolution"),Shadows<=1 ? 512:Shadows==2 ? 1024:2048);
    Set(TEXT("r.Shadow.Virtual.ResolutionLodBiasLocal"),Shadows<=1 ? 2:0);
    // Only the high level pays for the engine's top sun-shadow resolution.
    Set(TEXT("r.Shadow.Virtual.ResolutionLodBiasDirectional"),Shadows<=2 ? 0.f: -1.5f);
    Set(TEXT("r.ReflectionMethod"),DynamicReflections==2 ? 1:DynamicReflections==1 ? 2:0);
    Set(TEXT("r.SSR.Quality"),Reflections ? 1:0);
    OverrideBudget(TEXT("r.SSR.MaxRoughness"),Balanced && DynamicReflections==1,.65f);
    // Keep ambient specular fill even when dynamic reflections are disabled.
    Set(TEXT("r.ReflectionEnvironment"),1);
    Set(TEXT("r.DefaultFeature.MotionBlur"),MotionBlur);
    Set(TEXT("r.MotionBlurQuality"),MotionBlur ? 3:0);
    Set(TEXT("r.DepthOfFieldQuality"),DepthOfField ? 2:0);
    Set(TEXT("sg.EffectsQuality"),Effects);
    // Keep authored character material layers when trimming effects. The vendor
    // Low permutation can replace layers independently of the texture budget.
    // Set every time so leaving Competitive and restoring Defaults are reversible.
    Set(TEXT("r.MaterialQualityLevel"),1);
    Set(TEXT("sg.TextureQuality"),Textures);
    // Let the streaming manager use the detected hardware budget, rather than
    // inventing a dedicated-VRAM figure on unified-memory machines.
    Set(TEXT("r.Streaming.LimitPoolSizeToVRAM"),1);
    Set(TEXT("r.Streaming.MipBias"),3-Textures);
    Set(TEXT("r.MaxAnisotropy"),Textures==0 ? 1:Textures==1 ? 2:Textures==2 ? 4:8);
#if !UE_BUILD_SHIPPING
    if(FParse::Param(FCommandLine::Get(),TEXT("ERPerformanceAudit")))
        UE_LOG(LogTemp,Display,TEXT("ER_GPU_BUDGET baseline=%d competitive=%d balanced=%d gi=%d shadows=%d"),
            !UseGpuOptimizations(),Competitive,Balanced,GI,Shadows);
#endif
}
void FSettings::SelectPreset(EPreset Preset)
{
    Defaults=0; Automatic=1; Scale=67; AA=0; MotionBlur=DepthOfField=0;
    GI=(Preset==EPreset::Balanced || Preset==EPreset::Quality) ? 1:0;
    switch(Preset)
    {
    case EPreset::Competitive:
        Automatic=Auto90; Reflections=0;
        Shadows=1; Effects=PostProcess=0; Textures=1; FrameCap=3;
        break;
    case EPreset::Performance:
        Reflections=0;
        Shadows=Effects=Textures=PostProcess=1; FrameCap=1;
        break;
    case EPreset::Balanced:
        Reflections=1;
        Shadows=Effects=Textures=PostProcess=2; FrameCap=1;
        break;
    case EPreset::Quality:
        Reflections=2;
        Shadows=Effects=Textures=PostProcess=3; FrameCap=1;
        break;
    }
}
void FSettings::ApplyPreset(EPreset Preset)
{
    SelectPreset(Preset);
    Apply(); Save();
}
void FSettings::PerformancePreset() { ApplyPreset(EPreset::Performance); }
void FSettings::SetDefaults()
{
    ApplyPreset(EPreset::Balanced);
}
}
