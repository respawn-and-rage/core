#include "ERPerformanceSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERPerformancePreferencesTest,"EclipseRecoil.Menu.PerformancePreferences",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERPerformancePreferencesTest::RunTest(const FString&)
{
    const FString TestIni=FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("Testing/PerformancePreferences.ini"));
    GConfig->Add(TestIni,FConfigFile());
    TGuardValue<FString> IsolatedIni(GGameUserSettingsIni,TestIni);
    ERPerformance::FSettings S;
    S.Load();
    ERPerformance::LoadVSync();
    auto* SyncVariable=IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"));
    if(!TestNotNull(TEXT("VSync is available"),SyncVariable)) return false;
    const bool InitialSync=ERPerformance::VSyncEnabled();
    const bool AlreadySet=(SyncVariable->GetFlags() & ECVF_SetByMask)==ECVF_SetByGameOverride;
    const bool Editable=ERPerformance::CanChangeVSync();
#if PLATFORM_MAC
    if(Editable && !AlreadySet) TestTrue(TEXT("Mac defaults to synchronized presentation"),InitialSync);
#endif
    if(FParse::Param(FCommandLine::Get(),TEXT("NoVSync")))
    {
        TestFalse(TEXT("Benchmark bypasses VSync"),InitialSync);
        TestFalse(TEXT("Benchmark locks VSync"),Editable);
    }
    TestEqual(TEXT("Fresh profile uses balanced scale"),S.Scale,67);
    TestEqual(TEXT("Fresh profile uses balanced frame cap"),S.FrameCap,1);
    TestEqual(TEXT("Fresh profile enables automatic resolution"),S.Automatic,1);
    TestEqual(TEXT("Fresh profile selects TSR"),S.AA,0);
    GConfig->SetInt(TEXT("EclipseRecoil.Performance"),TEXT("Defaults"),1,TestIni);
    S.Load();
    TestEqual(TEXT("Saved default choice follows balanced"),S.Effects,2);
    TestEqual(TEXT("Saved default choice enables automatic resolution"),S.Automatic,1);
    ERPerformance::SetVSync(!InitialSync);
    TestEqual(TEXT("VSync applies immediately unless forced"),ERPerformance::VSyncEnabled(),Editable ? !InitialSync:InitialSync);
    if(Editable) SyncVariable->Set(InitialSync ? 1:0,ECVF_SetByGameOverride);
    S.Defaults=0; S.Automatic=0; S.Scale=1; S.AA=0; S.Textures=3; S.MotionBlur=1; S.DepthOfField=1;
    S.Save();
    if(!FParse::Param(FCommandLine::Get(),TEXT("Multiprocess")) || FParse::Param(FCommandLine::Get(),TEXT("MultiprocessSaveConfig")))
    {
        GConfig->UnloadFile(TestIni);
        GConfig->LoadFile(TestIni);
    }
    else AddInfo(TEXT("Disk reload requires -MultiprocessSaveConfig; checking cached preferences in this run."));
    ERPerformance::FSettings Loaded; Loaded.Load();
    ERPerformance::LoadVSync();
    TestEqual(TEXT("VSync survives reload"),ERPerformance::VSyncEnabled(),Editable ? !InitialSync:InitialSync);
    TestEqual(TEXT("Manual mode survives restart"),Loaded.Automatic,0);
    TestEqual(TEXT("1 percent survives restart"),Loaded.Scale,1);
    TestEqual(TEXT("Custom TSR choice survives restart"),Loaded.AA,0);
    TestEqual(TEXT("Texture quality survives restart"),Loaded.Textures,3);
    TestEqual(TEXT("Post processing survives restart"),Loaded.DepthOfField,1);
    TestEqual(TEXT("Temporal scale stays in supported range"),Loaded.ManualPrimary(),.5f);
    Loaded.Scale=100; TestEqual(TEXT("Full resolution"),Loaded.ManualPrimary(),1.f);
    Loaded.Scale=1; Loaded.AA=1; TestEqual(TEXT("TAA uses spatial scale"),Loaded.ManualPrimary(),1.f);
    Loaded.PerformancePreset();
    auto Value=[this](const TCHAR* Name)
    {
        const auto* Variable=IConsoleManager::Get().FindConsoleVariable(Name);
        return TestNotNull(Name,Variable) ? Variable->GetInt() : INDEX_NONE;
    };
    TestEqual(TEXT("Presets preserve VSync"),ERPerformance::VSyncEnabled(),Editable ? !InitialSync:InitialSync);
    if(Editable)
    {
        ERPerformance::SetVSync(InitialSync);
        TestEqual(TEXT("VSync toggles back"),ERPerformance::VSyncEnabled(),InitialSync);
        if(!AlreadySet) SyncVariable->Unset(ECVF_SetByGameOverride);
    }
    else
    {
        bool SavedSync=false;
        TestFalse(TEXT("Overrides stay out of preferences"),GConfig->GetBool(TEXT("EclipseRecoil.Performance"),TEXT("VSync"),SavedSync,TestIni));
    }
    const bool Optimized=ERPerformance::UseGpuOptimizations();
    auto CheckShadows=[&](int32 Samples)
    {
        const bool PCSS=Optimized && Samples>0;
        TestEqual(TEXT("Directional projection follows the low shadow budget"),
            Value(TEXT("r.Shadow.Virtual.ProjectionMethodDirectional")),PCSS ? 1:0);
        TestEqual(TEXT("Directional PCSS samples revert to shadow group 2 outside the budget"),
            Value(TEXT("r.Shadow.Virtual.PCSS.SampleCountDirectional")),PCSS ? Samples:16);
    };
    CheckShadows(16);
    const auto* ShadowRays=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.SMRT.RayCountDirectional"));
    if(!TestNotNull(TEXT("Directional shadow sampling is available"),ShadowRays)) return false;
    const int32 StandardRays=ShadowRays->GetInt();
    const int32 StandardResurrection=Value(TEXT("r.TSR.Resurrection"));
    auto CheckLighting=[&](int32 ExpectedGI,int32 ExpectedAO)
    {
        TestEqual(TEXT("Diffuse method follows profile"),Value(TEXT("r.DynamicGlobalIlluminationMethod")),ExpectedGI);
        TestEqual(TEXT("GI scalability follows profile"),Value(TEXT("sg.GlobalIlluminationQuality")),ExpectedGI);
        TestEqual(TEXT("Lumen gather follows profile"),Value(TEXT("r.Lumen.DiffuseIndirect.Allow")),ExpectedGI);
        TestEqual(TEXT("Shared shadow coverage"),Value(TEXT("sg.ShadowQuality")),2);
        TestEqual(TEXT("Full light reach"),IConsoleManager::Get().FindConsoleVariable(TEXT("r.LightMaxDrawDistanceScale"))->GetFloat(),1.f);
        TestEqual(TEXT("Contact shading budget"),Value(TEXT("r.AmbientOcclusionMaxQuality")),Optimized ? ExpectedAO:100);
        TestEqual(TEXT("Shared ambient reflections"),Value(TEXT("r.ReflectionEnvironment")),1);
        TestEqual(TEXT("Shared tone mapping"),Value(TEXT("r.Tonemapper.Quality")),5);
        TestEqual(TEXT("Preset uses TSR"),Value(TEXT("r.AntiAliasingMethod")),4);
        TestEqual(TEXT("TSR stabilizes flickering"),Value(TEXT("r.TSR.ShadingRejection.Flickering")),1);
    };
    CheckLighting(0,100);
    TestEqual(TEXT("Preset disables motion blur"),Value(TEXT("r.MotionBlurQuality")),0);
    TestEqual(TEXT("Preset disables depth of field"),Value(TEXT("r.DepthOfFieldQuality")),0);
    ERPerformance::FSettings Preset; Preset.Load();
    TestEqual(TEXT("Preset is saved"),Preset.Effects,1);
    Loaded.ApplyPreset(ERPerformance::EPreset::Competitive);
    CheckLighting(0,25);
    TestEqual(TEXT("Competitive enables automatic resolution"),Loaded.Automatic,ERPerformance::FSettings::Auto90);
    Preset.Load();
    TestEqual(TEXT("Competitive target survives reload"),Preset.ResolutionTargetFPS(),90);
    TestEqual(TEXT("Competitive preset raises the frame cap"),Value(TEXT("t.MaxFPS")),144);
    TestEqual(TEXT("Competitive retains authored material layers"),Value(TEXT("r.MaterialQualityLevel")),1);
    TestEqual(TEXT("Competitive still minimizes effects"),Value(TEXT("sg.EffectsQuality")),0);
    TestEqual(TEXT("Competitive still disables cloth"),Value(TEXT("p.ClothPhysics")),0);
    TestEqual(TEXT("Competitive preset trims bullet holes"),Loaded.BulletHoleLimit(),16);
    TestEqual(TEXT("Competitive uses low shadow resolution"),Value(TEXT("r.Shadow.MaxResolution")),512);
    CheckShadows(8);
    TestEqual(TEXT("Competitive SMRT comparison budget"),ShadowRays->GetInt(),Optimized ? 4:StandardRays);
    TestEqual(TEXT("Competitive TSR history"),Value(TEXT("r.TSR.History.UpdateQuality")),Optimized ? 1:2);
    TestEqual(TEXT("Competitive skips older TSR frames"),Value(TEXT("r.TSR.Resurrection")),Optimized ? 0:StandardResurrection);
    TestEqual(TEXT("Competitive bloom"),Value(TEXT("r.BloomQuality")),Optimized ? 3:4);
    TestEqual(TEXT("Competitive keeps the capped TSR output on 4K"),Loaded.ReducedOutputScale({3840,2160}),1.f);
    TestEqual(TEXT("Reloaded Competitive keeps the capped TSR output on 5K"),Preset.ReducedOutputScale({5120,2880}),1.f);
    TestEqual(TEXT("1080p keeps its original output"),Loaded.ReducedOutputScale({1920,1080}),1.f);
    Preset.GI=1;
    Preset.Apply();
    CheckShadows(0);
    Preset.GI=0;
    Preset.Shadows=2;
    Preset.Apply();
    CheckShadows(0);
    Loaded.Apply();
    CheckShadows(8);
    Loaded.ApplyPreset(ERPerformance::EPreset::Balanced);
    CheckShadows(0);
    TestEqual(TEXT("Balanced restores directional rays after Competitive"),ShadowRays->GetInt(),StandardRays);
    TestEqual(TEXT("Balanced keeps local shadow resolution"),Value(TEXT("r.Shadow.MaxResolution")),1024);
    TestEqual(TEXT("Balanced preserves TSR history quality"),Value(TEXT("r.TSR.History.UpdateQuality")),2);
    TestEqual(TEXT("Balanced skips older TSR frames"),Value(TEXT("r.TSR.Resurrection")),Optimized ? 0:StandardResurrection);
    TestEqual(TEXT("Balanced bloom"),Value(TEXT("r.BloomQuality")),Optimized ? 4:5);
    TestEqual(TEXT("Balanced 4K fallback"),Loaded.ReducedOutputScale({3840,2160}),Optimized ? 900.f/1080.f:1.f);
    Loaded.Automatic=0;
    TestEqual(TEXT("Manual scale bypasses Balanced output fallback"),Loaded.ReducedOutputScale({5120,2880}),1.f);
    TestEqual(TEXT("Balanced Lumen probe budget"),Value(TEXT("r.Lumen.IrradianceFieldGather.NumProbesToTraceBudget")),Optimized ? 80:100);
    TestEqual(TEXT("Balanced short range AO"),Value(TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO.HorizonSearch.StepsPerSlice")),Optimized ? 2:3);
    const auto* Roughness=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SSR.MaxRoughness"));
    if(!TestNotNull(TEXT("SSR cutoff is available"),Roughness)) return false;
    TestEqual(TEXT("Balanced limits SSR to smoother surfaces"),Roughness->GetFloat(),Optimized ? .65f:-1.f);
    Loaded.ApplyPreset(ERPerformance::EPreset::Competitive);
    Loaded.ApplyPreset(ERPerformance::EPreset::Performance);
    CheckShadows(16);
    Loaded.ApplyPreset(ERPerformance::EPreset::Quality);
    CheckShadows(0);
    CheckLighting(1,100);
    TestEqual(TEXT("Quality restores TSR behavior"),Value(TEXT("r.TSR.Resurrection")),StandardResurrection);
    TestEqual(TEXT("Quality restores the Lumen probe budget"),Value(TEXT("r.Lumen.IrradianceFieldGather.NumProbesToTraceBudget")),100);
    TestEqual(TEXT("Quality restores short range AO"),Value(TEXT("r.Lumen.ScreenProbeGather.ShortRangeAO.HorizonSearch.StepsPerSlice")),3);
    TestEqual(TEXT("Quality removes the SSR cutoff"),Roughness->GetFloat(),-1.f);
    TestEqual(TEXT("Quality retains full output"),Loaded.ReducedOutputScale({5120,2880}),1.f);
    const auto* Refresh=IConsoleManager::Get().FindConsoleVariable(TEXT("r.LumenScene.SurfaceCache.CardCaptureRefreshFraction"));
    if (!TestNotNull(TEXT("Lumen refresh budget is available"),Refresh)) return false;
    TestEqual(TEXT("Quality restores the full background refresh budget"),Refresh->GetFloat(),.125f);
    const auto* SunShadowBias=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.ResolutionLodBiasDirectional"));
    TestEqual(TEXT("Quality preset keeps the top sun shadow resolution"),SunShadowBias->GetFloat(),-1.5f);
    Loaded.SetDefaults();
    CheckLighting(1,55);
    TestEqual(TEXT("Balanced enables temporal upsampling"),Value(TEXT("r.TemporalAA.Upsampling")),1);
    TestEqual(TEXT("Default uses the standard sun shadow resolution"),SunShadowBias->GetFloat(),0.f);
    TestEqual(TEXT("Default selects balanced frame cap"),Value(TEXT("t.MaxFPS")),90);
    TestEqual(TEXT("Default keeps authored material quality"),Value(TEXT("r.MaterialQualityLevel")),1);
    TestEqual(TEXT("Default uses balanced shadows"),Value(TEXT("sg.ShadowQuality")),2);
    TestEqual(TEXT("Default keeps Lumen"),Value(TEXT("r.DynamicGlobalIlluminationMethod")),1);
    TestEqual(TEXT("Default uses the medium Lumen group"),Value(TEXT("sg.GlobalIlluminationQuality")),1);
    TestEqual(TEXT("Balanced keeps a smaller nonzero background refresh budget"),Refresh->GetFloat(),.03125f);

    TestEqual(TEXT("Balanced restores distance-field AO"),Value(TEXT("r.DistanceFieldAO")),1);
    ERPerformance::FSettings Restored; Restored.Load();
    TestEqual(TEXT("Default preset is saved"),Restored.Defaults,0);
    TestEqual(TEXT("Default uses automatic resolution"),Restored.Automatic,1);
    TestEqual(TEXT("Balanced restores the standard target"),Restored.ResolutionTargetFPS(),60);
    TestEqual(TEXT("Default uses balanced scale"),Restored.Scale,67);
    TestEqual(TEXT("Default uses balanced effects"),Restored.Effects,2);
    TestEqual(TEXT("Balanced TSR choice is saved"),Restored.AA,0);
    Restored.GI=0;
    Restored.Reflections=2;
    Restored.Apply();
    CheckLighting(0,55);
    TestEqual(TEXT("Disabling GI alone keeps Balanced shadow sampling"),ShadowRays->GetInt(),StandardRays);
    TestEqual(TEXT("Without Lumen, reflections fall back to screen space"),Value(TEXT("r.ReflectionMethod")),2);
    TestEqual(TEXT("No Lumen reflection pass"),Value(TEXT("r.Lumen.Reflections.Allow")),0);
    Restored.AA=2;
    Restored.Save();
    Restored.Load();
    TestEqual(TEXT("Manual GI choice survives reload"),Restored.GI,0);
    TestEqual(TEXT("Explicit TAAU remains available"),Restored.AA,2);
    const TCHAR* Section=TEXT("EclipseRecoil.Performance");
    GConfig->RemoveKey(Section,TEXT("Antialiasing"),TestIni);
    GConfig->SetInt(Section,TEXT("AA"),2,TestIni);
    GConfig->SetInt(Section,TEXT("Shadows"),0,TestIni);
    Restored.Load();
    TestEqual(TEXT("Legacy presets gain TSR"),Restored.AA,0);
    TestEqual(TEXT("Legacy disabled shadows become low"),Restored.Shadows,1);
    GConfig->RemoveKey(Section,TEXT("GI"),TestIni);
    GConfig->SetInt(Section,TEXT("Effects"),0,TestIni);
    Restored.Load();
    TestEqual(TEXT("Competitive profiles without a GI key regain the inexpensive path"),Restored.GI,0);
    Loaded.SetDefaults();
    GConfig->UnloadFile(TestIni);
    IFileManager::Get().Delete(*TestIni);
    return true;
}
#endif
