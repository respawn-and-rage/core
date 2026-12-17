#include "EROutdoorBackdrop.h"
#include "ERPerformanceSettings.h"
#include "HAL/IConsoleManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "ERMapCatalog.h"
#include "Misc/AutomationTest.h"
#endif

namespace
{
constexpr const TCHAR* BackdropPath=TEXT("/Game/EclipseRecoil/Art/OutdoorBackdrop/");
constexpr float SunsetElevation = 19.25f;

constexpr int32 PanoramaCount=15;
// Approximate azimuth of the sun or brightest cloud opening in each source image.
constexpr float PanoramaSunYaw[PanoramaCount]={
    -21,-125,22,91,101,-107,88,177,169,154,-96,-29,-171,-52,85
};
struct FSunsetSky
{
    const TCHAR* Name;
    const TCHAR* Texture;
    float SunYaw;
};

constexpr FSunsetSky SunsetSkies[] = {
    {TEXT("FreeStylized 03"), TEXT("T_Sky_FreeStylized_03"), -115.92f},
    {TEXT("FreeStylized 12"), TEXT("T_Sky_FreeStylized_12"), 107.28f},
    {TEXT("FreeStylized 24"), TEXT("T_Sky_FreeStylized_24"), 104.4f},
    {TEXT("FreeStylized 111"), TEXT("T_Sky_FreeStylized_111"), -151.92f},
    {TEXT("FreeStylized 117"), TEXT("T_Sky_FreeStylized_117"), 167.4f},
    {TEXT("FreeStylized 132"), TEXT("T_Sky_FreeStylized_132"), -10.8f},
};
constexpr const TCHAR* NightSkies[] = {TEXT("17"), TEXT("77"), TEXT("85"), TEXT("92")};
constexpr int32 FirstNightChoice = PanoramaCount + UE_ARRAY_COUNT(SunsetSkies) + 1;
constexpr int32 SkyChoiceCount = FirstNightChoice + UE_ARRAY_COUNT(NightSkies) - 1;

int32 SelectedOfflineSky(const UWorld& World)
{
    if (World.GetNetMode() != NM_Standalone) return 0;
    const int32 Choice = FCString::Atoi(World.URL.GetOption(TEXT("EROfflineSky="), TEXT("0")));
    return Choice > 0 && Choice <= SkyChoiceCount ? Choice : 0;
}

FString NightTextureName(int32 Choice)
{
    return FString(TEXT("T_Sky_Night_")) + NightSkies[Choice - FirstNightChoice];
}

FString StandardTextureName(int32 Index)
{
    return FString::Printf(TEXT("T_Sky_CSS_%03d"), Index + 1);
}

UTexture2D* LoadSkyTexture(const FString& Name, uint32 Flags = LOAD_None)
{
    const FString Path = FString(BackdropPath) + Name + TEXT(".") + Name;
    return LoadObject<UTexture2D>(nullptr, *Path, nullptr, Flags);
}

// A uniform skylight leaks through roofs without diffuse GI. Sample the sky
// with broad shadowed lights so openings and newly broken roofs admit light.
TArray<TWeakObjectPtr<UDirectionalLightComponent>> SkyFills;
void ConfigureSkyFill(AActor& Host,bool Sunset,bool Night)
{
    // Three azimuths keep an opening lit even when a side wall blocks one direction.
    const FLinearColor Tint=Night ? FLinearColor(.82f,.95f,1.f)
        : Sunset ? FLinearColor(.8f,.72f,.8f) : FLinearColor(.94f,.97f,1.f);
    // Night already has a shadowless downward key. Approximate its bounce onto
    // walls and ceilings without paying for daytime sky shadows in the dark.
    const float Lux=Night ? .22f : Sunset ? .35f : 1.f;
    const bool Enabled=ERPerformance::Get().GI==0;
    for(int32 I=0;I<3;++I)
    {
        const FName Name(*FString::Printf(TEXT("ERShadowedSky%d"),I));
        auto* Fill=FindObjectFast<UDirectionalLightComponent>(&Host,Name);
        if(!Fill)
        {
            Fill=NewObject<UDirectionalLightComponent>(&Host,Name);
            Host.AddInstanceComponent(Fill);
            SkyFills.Add(Fill);
            Fill->SetupAttachment(Host.GetRootComponent());
            Fill->SetMobility(EComponentMobility::Movable);
            Fill->SetAtmosphereSunLight(false);
            Fill->SetAffectGlobalIllumination(false);
            Fill->SetAffectReflection(false);
            Fill->SetSpecularScale(0);
            Fill->SetVolumetricScatteringIntensity(0);
            Fill->SetLightSourceAngle(20);
            Fill->SetForwardShadingPriority(0);
        }
        const float Pitch=Night ? (I==0 ? -28.f:20.f) : -40.f;
        Fill->SetWorldRotation(FRotator(Pitch,15+120*I,0));
        Fill->SetCastShadows(!Night);
        Fill->SetLightColor(Tint);
        Fill->SetIntensity(Lux);
        Fill->SetVisibility(Enabled);
        if(!Fill->IsRegistered())Fill->RegisterComponent();
    }
    EROutdoorBackdrop::SetFallbackLighting(Enabled);
}

void ApplySunsetLighting(AActor& Host, UDirectionalLightComponent& Sun, float Elevation)
{
    FRotator SunRotation = Sun.GetComponentRotation();
    SunRotation.Pitch = -Elevation;
    if (Sun.Mobility != EComponentMobility::Movable) Sun.SetMobility(EComponentMobility::Movable);
    Sun.SetWorldRotation(SunRotation);
    Sun.SetUseTemperature(false);
    Sun.SetLightColor(FLinearColor(1.f, .62f, .34f));
    Sun.SetIntensity(6.f);
    Sun.SetLightSourceAngle(1.5f);

    for (TActorIterator<ASkyLight> It(Host.GetWorld()); It; ++It)
    {
        auto* Ambient = It->GetLightComponent();
        if (!Ambient || !Ambient->IsVisible()) continue;
        Ambient->SetLightColor(FLinearColor(.60f, .78f, 1.f));
        Ambient->SetIntensity(1.65f);
        Ambient->SetLowerHemisphereColor(FLinearColor(.12f, .15f, .21f));
        if (!Ambient->IsRealTimeCaptureEnabled()) Ambient->SetCaptureIsDirty();
    }

    // The first-person rig receives a soft fill even inside deep cover.
    static const FName FillName(TEXT("EROutdoorViewmodelFill"));
    if (!FindObjectFast<UDirectionalLightComponent>(&Host, FillName))
    {
        auto* Fill = NewObject<UDirectionalLightComponent>(&Host, FillName);
        Host.AddInstanceComponent(Fill);
        Fill->SetupAttachment(Host.GetRootComponent());
        Fill->SetMobility(EComponentMobility::Movable);
        Fill->SetLightingChannels(false, true, false);
        Fill->SetCastShadows(false);
        Fill->SetAtmosphereSunLight(false);
        Fill->SetAffectGlobalIllumination(false);
        Fill->SetAffectReflection(false);
        Fill->SetAffectTranslucentLighting(false);
        Fill->SetVolumetricScatteringIntensity(0.f);
        Fill->SetForwardShadingPriority(0);
        Fill->SetLightColor(FLinearColor(.75f, .86f, 1.f));
        Fill->SetIntensity(.85f);
        Fill->SetWorldRotation(FRotator(-43.f, SunRotation.Yaw + 150.f, 0.f));
        Fill->RegisterComponent();
    }
    UE_LOG(LogTemp, Display, TEXT("ER_OUTDOOR_SUNSET sun_elevation=%.2f sun_lux=%.1f"),
        -Sun.GetComponentRotation().Pitch, Sun.Intensity);
}

UStaticMeshComponent* AddBackdropPart(AActor& Host, FName Name, UStaticMesh* Asset, UMaterialInterface* Finish,
    const FVector& Offset, const FVector& Scale)
{
    auto* Part=NewObject<UStaticMeshComponent>(&Host,Name);
    Host.AddInstanceComponent(Part);
    Part->SetMobility(EComponentMobility::Movable);
    Part->SetupAttachment(Host.GetRootComponent());
    Part->SetStaticMesh(Asset);
    Part->SetMaterial(0,Finish);
    Part->SetRelativeLocation(Offset);
    Part->SetRelativeScale3D(Scale);
    Part->SetCollisionProfileName(TEXT("NoCollision"));
    Part->ComponentTags.Add(TEXT("ERTemplateVisual"));
    Part->SetCanEverAffectNavigation(false);
    Part->SetCastShadow(false);
    Part->SetHiddenInSceneCapture(true);
    Part->SetVisibleInRayTracing(false);
    Part->SetAffectDistanceFieldLighting(false);
    Part->SetAffectDynamicIndirectLighting(false);
    Part->bVisibleInReflectionCaptures=false;
    Part->bVisibleInRealTimeSkyCaptures=(Name==TEXT("EROutdoorSky"));
    Part->RegisterComponent();
    return Part;
}

UStaticMeshComponent* FindOrAddSky(AActor& Host)
{
    static const FName SkyName(TEXT("EROutdoorSky"));
    if (auto* Existing = FindObjectFast<UStaticMeshComponent>(&Host, SkyName)) return Existing;

    auto* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    auto* Finish = LoadObject<UMaterialInterface>(nullptr, *(FString(BackdropPath) + TEXT("M_OutdoorSky.M_OutdoorSky")));
    return Sphere && Finish ?
        AddBackdropPart(Host, SkyName, Sphere, UMaterialInstanceDynamic::Create(Finish, &Host),
            FVector::ZeroVector, FVector(20000)) : nullptr;
}

}

bool EROutdoorBackdrop::IsOutdoorMap(const UWorld& World)
{
    return IsOutdoorMap(World.GetMapName());
}

bool EROutdoorBackdrop::IsOutdoorMap(const FString& Name)
{
    return Name.EndsWith(TEXT("L_City")) || Name.EndsWith(TEXT("L_LittleTown")) ||
        Name.EndsWith(TEXT("L_Ramelle")) || Name.EndsWith(TEXT("L_Turnpike")) ||
        Name.EndsWith(TEXT("L_Village")) || Name.EndsWith(TEXT("L_Depot")) ||
        Name.EndsWith(TEXT("L_CentralBuilding")) || Name.EndsWith(TEXT("L_MiddleEasternAlleys")) ||
        Name.EndsWith(TEXT("L_Wall")) || Name.EndsWith(TEXT("L_Twbb")) || Name.EndsWith(TEXT("L_Town")) || Name.EndsWith(TEXT("L_Rocky")) || Name.EndsWith(TEXT("L_Ruins")) || Name.EndsWith(TEXT("L_FireTraining"));
}

void EROutdoorBackdrop::SetFallbackLighting(bool Enabled)
{
    SkyFills.RemoveAll([](const auto& Fill){return !Fill.IsValid() || !Fill->IsRegistered();});
    for(const auto& Fill:SkyFills)Fill->SetVisibility(Enabled);
    // Keep the ordinary low-profile sky in scenes without a procedural backdrop.
    // In outdoor levels the shadowed lights supply almost all of the sky contribution.
    if(auto* Sky=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkylightIntensityMultiplier")))
        Sky->Set(!Enabled ? 1.f:SkyFills.IsEmpty() ? .25f:.0015f,ECVF_SetByGameOverride);
}

bool EROutdoorBackdrop::IsNight(int32 SkyChoice)
{
    return SkyChoice >= FirstNightChoice && SkyChoice <= SkyChoiceCount;
}

TArray<FString> EROutdoorBackdrop::OfflineSkyLabels()
{
    TArray<FString> Labels{TEXT("Random")};
    for (int32 Index = 1; Index <= PanoramaCount; ++Index)
        Labels.Add(FString::Printf(TEXT("Standard %02d"), Index));
    for (const FSunsetSky& Sky : SunsetSkies)
        Labels.Add(FString(TEXT("Sunset · ")) + Sky.Name);
    for (const TCHAR* Number : NightSkies)
        Labels.Add(FString(TEXT("Night · Sky ")) + Number);
    return Labels;
}

UTexture2D* EROutdoorBackdrop::LoadOfflineSkyPreview(int32 Choice, FVector2D& Size)
{
    if (Choice <= 0 || Choice > SkyChoiceCount) return nullptr;
    Size = Choice <= PanoramaCount ? FVector2D(1, 1) : FVector2D(2, 1);
    if (Choice <= PanoramaCount) return LoadSkyTexture(StandardTextureName(Choice - 1));
    if (Choice >= FirstNightChoice) return LoadSkyTexture(NightTextureName(Choice) + TEXT("_Preview"), LOAD_NoWarn);
    return LoadSkyTexture(FString(SunsetSkies[Choice - PanoramaCount - 1].Texture) + TEXT("_Preview"), LOAD_NoWarn);
}

static uint32 LightingSeedFromGuid(const FGuid& Guid)
{
    // Unix UUIDv7 stores the high timestamp bits in A. D is random even
    // for two maps loaded in the same millisecond. Zero means uninitialized.
    return Guid.D != 0 ? Guid.D : 1u;
}

static uint32 RollLightingSeed()
{
#if !UE_BUILD_SHIPPING
    uint32 TestSeed = 0;
    if (FParse::Value(FCommandLine::Get(), TEXT("EROutdoorLightingSeed="), TestSeed) && TestSeed != 0)
        return TestSeed;
#endif
    return LightingSeedFromGuid(FGuid::NewGuid());
}

static int32 RandomSkyChoice(uint32 Seed)
{
    FRandomStream SkyRandom{int32(Seed)};
    const int32 Roll = SkyRandom.RandHelper(100);
    constexpr int32 DayPercent = 58;
    constexpr int32 SunsetPercent = 28;
    if (Roll < DayPercent)
        return SkyRandom.RandRange(1, PanoramaCount);
    if (Roll < DayPercent + SunsetPercent)
        return SkyRandom.RandRange(PanoramaCount + 1, FirstNightChoice - 1);
    return SkyRandom.RandRange(FirstNightChoice, SkyChoiceCount);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEROutdoorSkyRollTest,"EclipseRecoil.Maps.OutdoorSkyRoll",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FEROutdoorSkyRollTest::RunTest(const FString&)
{
    for(const auto& Entry:ERMaps::All())
        if(Entry.InRotation)TestTrue(Entry.Label,EROutdoorBackdrop::IsOutdoorMap(FString(Entry.Package)));
    // Hold the UUID timestamp fixed and vary only the random tail.
    int32 Day=0,Night=0;
    for(uint32 Tail=0;Tail<100000;++Tail)
    {
        const uint32 Seed=LightingSeedFromGuid(FGuid(1234,0x7000,0x80000000u,Tail));
        const int32 Sky=RandomSkyChoice(Seed);
        if(Seed==0 || Sky<1 || Sky>SkyChoiceCount)return false;
        if(EROutdoorBackdrop::IsNight(Sky))++Night;
        else if(Sky<=PanoramaCount)++Day;
    }
    AddInfo(FString::Printf(TEXT("Sky draws: day=%d sunset=%d night=%d"),Day,100000-Day-Night,Night));
    TestTrue(TEXT("58 percent day"),FMath::Abs(Day-58000)<100);
    TestTrue(TEXT("14 percent night"),FMath::Abs(Night-14000)<100);
    return true;
}
#endif

FEROutdoorLighting EROutdoorBackdrop::ChooseLighting(const UWorld& World)
{
    FEROutdoorLighting Lighting;
    if (World.GetNetMode() == NM_Client || !IsOutdoorMap(World)) return Lighting;
    Lighting.Seed = RollLightingSeed();
    Lighting.SkyChoice = SelectedOfflineSky(World);
    if (Lighting.SkyChoice == 0) Lighting.SkyChoice = RandomSkyChoice(Lighting.Seed);

    return Lighting;
}

bool EROutdoorBackdrop::AddNightSky(AActor& Host, FRandomStream& Random)
{
    if (!FApp::CanEverRender()) return false;
    const FString TextureName = NightTextureName(Random.RandRange(FirstNightChoice, SkyChoiceCount));
    auto* Panorama = LoadSkyTexture(TextureName);
    if (!Panorama) return false;
    auto* Sky = FindOrAddSky(Host);
    auto* Finish = Sky ? Cast<UMaterialInstanceDynamic>(Sky->GetMaterial(0)) : nullptr;
    if (!Finish) return false;
    Finish->SetTextureParameterValue(TEXT("Panorama"), Panorama);
    UE_LOG(LogTemp, Display, TEXT("ER_MENU_NIGHT_SKY panorama=%s"), *TextureName);
    return true;
}

bool EROutdoorBackdrop::Apply(AActor& Host, uint32 Seed, const FLinearColor& GroundTint, UMaterialInterface* GroundSurface, const FEROutdoorLighting& Lighting)
{
    if(!Host.GetWorld()->IsGameWorld() || Host.GetNetMode()==NM_DedicatedServer || !FApp::CanEverRender())return false;

    static const FName GroundName(TEXT("EROutdoorHorizon"));
    auto* Sky = FindOrAddSky(Host);

    auto* Horizon=FindObjectFast<UStaticMeshComponent>(&Host,GroundName);
    if(!Horizon)
    {
        auto* Plane=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane.Plane"));
        if(Plane)
            Horizon=AddBackdropPart(Host,GroundName,Plane,GroundSurface,FVector(0,0,-500),FVector(5000,5000,1));
    }
    if(Horizon)
    {
        if(GroundSurface)
        {
            Horizon->SetMaterial(0,GroundSurface);
        }
        else
        {
            auto* Finish=Cast<UMaterialInstanceDynamic>(Horizon->GetMaterial(0));
            if(!Finish)
            {
                auto* Parent=LoadObject<UMaterialInterface>(nullptr,*(FString(BackdropPath)+TEXT("M_OutdoorHorizon.M_OutdoorHorizon")));
                if(Parent)
                {
                    Finish=UMaterialInstanceDynamic::Create(Parent,&Host);
                    Horizon->SetMaterial(0,Finish);
                }
            }
            if(Finish)Finish->SetVectorParameterValue(TEXT("Tint"),GroundTint);
        }
    }

    auto* SkyFinish=Sky ? Cast<UMaterialInstanceDynamic>(Sky->GetMaterial(0)) : nullptr;
    if(!SkyFinish)return false;
    FRandomStream Cosmetic(int32(HashCombineFast(Seed,0x534b5942u)));
    const uint32 LightingSeed = Lighting.Seed;
    const int32 SkyChoice = Lighting.SkyChoice;
    const bool bNight = IsNight(SkyChoice);
    const bool bSunset = SkyChoice == 0 ? (LightingSeed & 1u) != 0 : SkyChoice > PanoramaCount && !bNight;
    const int32 StandardIndex = SkyChoice > 0 && SkyChoice <= PanoramaCount ? SkyChoice - 1 : Cosmetic.RandRange(0, PanoramaCount - 1);
    FString TextureName = StandardTextureName(StandardIndex);
    float PanoramaYaw = PanoramaSunYaw[StandardIndex];
    UTexture2D* Panorama = nullptr;
    if (bNight) TextureName = NightTextureName(SkyChoice);
    else if (bSunset)
    {
        FRandomStream SunsetRandom(int32(LightingSeed >> 1));
        const int32 SunsetIndex = SkyChoice > PanoramaCount ?
            SkyChoice - PanoramaCount - 1 : SunsetRandom.RandRange(0, UE_ARRAY_COUNT(SunsetSkies) - 1);
        const FSunsetSky& Sunset = SunsetSkies[SunsetIndex];
        TextureName = Sunset.Texture;
        PanoramaYaw = Sunset.SunYaw;
        Panorama = LoadSkyTexture(TextureName, LOAD_NoWarn);
        if (!Panorama)
        {
            // Older maps bundles still contain the original sunset panoramas.
            constexpr int32 FallbackIndices[] = {0, 8, 10};
            const int32 Fallback = FallbackIndices[SunsetRandom.RandRange(0, UE_ARRAY_COUNT(FallbackIndices) - 1)];
            TextureName = StandardTextureName(Fallback);
            PanoramaYaw = PanoramaSunYaw[Fallback];
        }
    }
    if (!Panorama) Panorama = LoadSkyTexture(TextureName);
    if (Panorama && Host.GetWorld()->GetMapName().EndsWith(TEXT("L_FireTraining")))
    {
        // Existing Fire Training levels use a neutral cubemap for the closed hall.
        for (TActorIterator<ASkyLight> It(Host.GetWorld()); It; ++It)
        {
            auto* Ambient = It->GetLightComponent();
            if (Ambient->SourceType == SLS_CapturedScene) continue;
            Ambient->SourceType = SLS_CapturedScene;
            Ambient->SetCastShadows(true);
            Ambient->SetIntensity(1.5f);
            Ambient->SetRealTimeCaptureEnabled(true);
        }
    }
    if (bNight)
    {
        static const FName ExposureName(TEXT("EROutdoorNightExposure"));
        if (!FindObjectFast<UPostProcessComponent>(&Host, ExposureName))
        {
            auto* Exposure = NewObject<UPostProcessComponent>(&Host, ExposureName);
            Host.AddInstanceComponent(Exposure);
            Exposure->SetupAttachment(Host.GetRootComponent());
            Exposure->bUnbound = true;
            Exposure->Priority = 100.f;
            Exposure->Settings.bOverride_AutoExposureBias = true;
            Exposure->Settings.AutoExposureBias = -1.25f;
            Exposure->RegisterComponent();
        }
        for (TActorIterator<ADirectionalLight> It(Host.GetWorld()); It; ++It)
            It->GetLightComponent()->SetVisibility(false);
        // Keep a little light on the ground and walls even on presets without sky GI.
        static const FName FillName(TEXT("EROutdoorNightFill"));
        if (!FindObjectFast<UDirectionalLightComponent>(&Host, FillName))
        {
            auto* Fill = NewObject<UDirectionalLightComponent>(&Host, FillName);
            Host.AddInstanceComponent(Fill);
            Fill->SetupAttachment(Host.GetRootComponent());
            Fill->SetMobility(EComponentMobility::Movable);
            Fill->SetWorldRotation(FRotator(-55, 35, 0));
            Fill->SetLightColor(FLinearColor(.66f, .75f, 1.f));
            Fill->SetIntensity(.18f);
            Fill->SetCastShadows(false);
            Fill->SetAtmosphereSunLight(false);
            Fill->SetAffectGlobalIllumination(false);
            Fill->SetForwardShadingPriority(1);
            Fill->RegisterComponent();
        }
        for (TActorIterator<ASkyLight> It(Host.GetWorld()); It; ++It)
        {
            auto* Ambient = It->GetLightComponent();
            Ambient->SetIntensity(.29f);
            Ambient->SetLightColor(FLinearColor(.55f, .68f, 1.f));
            Ambient->SetLowerHemisphereColor(FLinearColor(.02f, .025f, .04f));
            if (!Ambient->IsRealTimeCaptureEnabled()) Ambient->SetCaptureIsDirty();
        }
    }
    Sky->SetVisibility(Panorama!=nullptr);
    UDirectionalLightComponent* MainLight=nullptr;
    for(TActorIterator<ADirectionalLight> It(Host.GetWorld());It;++It)
    {
        auto* Candidate=Cast<UDirectionalLightComponent>(It->GetLightComponent());
        if(Candidate && Candidate->IsVisible() && (!MainLight || Candidate->Intensity>MainLight->Intensity))
            MainLight=Candidate;
    }
    if (MainLight)
    {
        // Use the same sun for forward effects and for aligning the panorama.
        for (TActorIterator<ADirectionalLight> It(Host.GetWorld()); It; ++It)
        {
            auto* Light = Cast<UDirectionalLightComponent>(It->GetLightComponent());
            if (Light && Light->IsVisible())
                Light->SetForwardShadingPriority(Light == MainLight ? 1 : 0);
        }
    }
    if(!Panorama)return false;
    SkyFinish->SetTextureParameterValue(TEXT("Panorama"),Panorama);

    float YawOffset=0;
    if(MainLight)
    {
        if (bSunset) ApplySunsetLighting(Host, *MainLight, SunsetElevation);
        const FVector TowardSun=-MainLight->GetForwardVector();
        const float LightYaw=FMath::RadiansToDegrees(FMath::Atan2(TowardSun.Y,TowardSun.X));
        YawOffset=FMath::DegreesToRadians(FMath::FindDeltaAngleDegrees(LightYaw,PanoramaYaw));
    }
    ConfigureSkyFill(Host,bSunset,bNight);
    SkyFinish->SetScalarParameterValue(TEXT("PanoramaYawRadians"),YawOffset);

    UE_LOG(LogTemp,Display,TEXT("ER_OUTDOOR_BACKDROP panorama=%s seed=%u yaw_offset=%.1f lighting=%s lighting_seed=%u"),
        *TextureName,Seed,FMath::RadiansToDegrees(YawOffset), bNight ? TEXT("night") : bSunset ? TEXT("sunset") : TEXT("standard"), LightingSeed);
    return true;
}
