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
    TestEqual(TEXT("Fresh profile uses balanced scale"),S.Scale,67);
    TestEqual(TEXT("Fresh profile uses balanced frame cap"),S.FrameCap,1);
    TestEqual(TEXT("Fresh profile enables automatic resolution"),S.Automatic,1);
    TestEqual(TEXT("Fresh profile selects TSR"),S.AA,0);
    GConfig->SetInt(TEXT("EclipseRecoil.Performance"),TEXT("Defaults"),1,TestIni);
    S.Load();
    TestEqual(TEXT("Saved default choice follows balanced"),S.Effects,2);
    TestEqual(TEXT("Saved default choice enables automatic resolution"),S.Automatic,1);
    S.Defaults=0; S.Automatic=0; S.Scale=1; S.AA=0; S.Textures=3; S.MotionBlur=1; S.DepthOfField=1;
    S.Save();
    if(!FParse::Param(FCommandLine::Get(),TEXT("Multiprocess")) || FParse::Param(FCommandLine::Get(),TEXT("MultiprocessSaveConfig")))
    {
        GConfig->UnloadFile(TestIni);
        GConfig->LoadFile(TestIni);
    }
    else AddInfo(TEXT("Disk reload requires -MultiprocessSaveConfig; checking cached preferences in this run."));
    ERPerformance::FSettings Loaded; Loaded.Load();
    TestEqual(TEXT("Manual mode survives restart"),Loaded.Automatic,0);
    TestEqual(TEXT("1 percent survives restart"),Loaded.Scale,1);
    TestEqual(TEXT("Custom TSR choice survives restart"),Loaded.AA,0);
    TestEqual(TEXT("Texture quality survives restart"),Loaded.Textures,3);
    TestEqual(TEXT("Post processing survives restart"),Loaded.DepthOfField,1);
    TestEqual(TEXT("Temporal scale stays in supported range"),Loaded.ManualPrimary(),.5f);
    Loaded.Scale=100; TestEqual(TEXT("Full resolution"),Loaded.ManualPrimary(),1.f);
    Loaded.Scale=1; Loaded.AA=1; TestEqual(TEXT("TAA uses spatial scale"),Loaded.ManualPrimary(),1.f);
    Loaded.PerformancePreset();
    auto Value=[](const TCHAR* Name) { return IConsoleManager::Get().FindConsoleVariable(Name)->GetInt(); };
    auto CheckLighting=[&](int32 ExpectedGI)
    {
        TestEqual(TEXT("Diffuse method follows profile"),Value(TEXT("r.DynamicGlobalIlluminationMethod")),ExpectedGI);
        TestEqual(TEXT("GI scalability follows profile"),Value(TEXT("sg.GlobalIlluminationQuality")),ExpectedGI);
        TestEqual(TEXT("Lumen gather follows profile"),Value(TEXT("r.Lumen.DiffuseIndirect.Allow")),ExpectedGI);
        TestEqual(TEXT("Shared shadow coverage"),Value(TEXT("sg.ShadowQuality")),2);
        TestEqual(TEXT("Full light reach"),IConsoleManager::Get().FindConsoleVariable(TEXT("r.LightMaxDrawDistanceScale"))->GetFloat(),1.f);
        TestEqual(TEXT("Shared contact shading"),Value(TEXT("r.AmbientOcclusionMaxQuality")),100);
        TestEqual(TEXT("Shared ambient reflections"),Value(TEXT("r.ReflectionEnvironment")),1);
        TestEqual(TEXT("Shared tone mapping"),Value(TEXT("r.Tonemapper.Quality")),5);
        TestEqual(TEXT("Preset uses TSR"),Value(TEXT("r.AntiAliasingMethod")),4);
        TestEqual(TEXT("TSR stabilizes flickering"),Value(TEXT("r.TSR.ShadingRejection.Flickering")),1);
    };
    CheckLighting(0);
    TestEqual(TEXT("Preset disables motion blur"),Value(TEXT("r.MotionBlurQuality")),0);
    TestEqual(TEXT("Preset disables depth of field"),Value(TEXT("r.DepthOfFieldQuality")),0);
    ERPerformance::FSettings Preset; Preset.Load();
    TestEqual(TEXT("Preset is saved"),Preset.Effects,1);
    Loaded.ApplyPreset(ERPerformance::EPreset::Competitive);
    CheckLighting(0);
    TestEqual(TEXT("Competitive preset fixes resolution above the 60 FPS governor"),Loaded.Automatic,0);
    TestEqual(TEXT("Competitive preset raises the frame cap"),Value(TEXT("t.MaxFPS")),144);
    TestEqual(TEXT("Competitive retains authored material layers"),Value(TEXT("r.MaterialQualityLevel")),1);
    TestEqual(TEXT("Competitive still minimizes effects"),Value(TEXT("sg.EffectsQuality")),0);
    TestEqual(TEXT("Competitive still disables cloth"),Value(TEXT("p.ClothPhysics")),0);
    TestEqual(TEXT("Competitive preset trims bullet holes"),Loaded.BulletHoleLimit(),16);
    TestEqual(TEXT("Competitive uses low shadow resolution"),Value(TEXT("r.Shadow.MaxResolution")),512);
    Loaded.ApplyPreset(ERPerformance::EPreset::Quality);
    CheckLighting(1);
    const auto* Refresh=IConsoleManager::Get().FindConsoleVariable(TEXT("r.LumenScene.SurfaceCache.CardCaptureRefreshFraction"));
    if (!TestNotNull(TEXT("Lumen refresh budget is available"),Refresh)) return false;
    TestEqual(TEXT("Quality restores the full background refresh budget"),Refresh->GetFloat(),.125f);
    const auto* SunShadowBias=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.ResolutionLodBiasDirectional"));
    TestEqual(TEXT("Quality preset keeps the top sun shadow resolution"),SunShadowBias->GetFloat(),-1.5f);
    Loaded.SetDefaults();
    CheckLighting(1);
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
    TestEqual(TEXT("Default uses balanced scale"),Restored.Scale,67);
    TestEqual(TEXT("Default uses balanced effects"),Restored.Effects,2);
    TestEqual(TEXT("Balanced TSR choice is saved"),Restored.AA,0);
    Restored.GI=0;
    Restored.Reflections=2;
    Restored.Apply();
    CheckLighting(0);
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
