#include "ERAudio.h"
#include "ERProceduralMap.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERMapAssetUsageTest,"EclipseRecoil.Maps.AssetUsage",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)

bool FERMapAssetUsageTest::RunTest(const FString&)
{
    const auto* Audio=LoadObject<UERFootstepAudio>(nullptr,TEXT("/Game/EclipseRecoil/Audio/Footsteps/DA_ER_Footsteps"));
    auto* Cube=LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube"));
    if(!TestNotNull(TEXT("Footstep data"),Audio) || !TestNotNull(TEXT("Test mesh"),Cube))return false;
    auto* Sample=NewObject<UStaticMeshComponent>();
    Sample->SetStaticMesh(Cube);
    FHitResult Hit;
    Hit.Component=Sample;
    TMap<FString,FString> Surfaces;
    auto Observe=[&](UMaterialInterface* Material)
    {
        if(!Material)return uint32(0);
        const FString Path=Material->GetPathName();
        if(!Surfaces.Contains(Path))
        {
            Sample->SetMaterial(0,Material);
            TestEqual(TEXT("Surface query uses the selected material"),Sample->GetMaterial(0),Material);
            const auto Category=Audio->Resolve(Hit);
            Surfaces.Add(Path,FString::Printf(TEXT("%d %s"),int32(Category),*GetPathNameSafe(Audio->Find(Category))));
        }
        return FCrc::StrCrc32(*Path);
    };

    const TCHAR* const Maps[]={TEXT("CentralBuilding"),TEXT("MiddleEasternAlleys"),TEXT("FireTraining"),
        TEXT("Village"),TEXT("Town"),TEXT("Rocky"),TEXT("Ruins"),
        TEXT("City"),TEXT("LittleTown"),TEXT("Ramelle"),TEXT("Turnpike")};
    for(const TCHAR* Name:Maps)
    {
        const FString PackagePath=FString(TEXT("/Game/EclipseRecoil/Art/MapTemplates/DA_"))+Name;
        auto* Template=LoadObject<UERMapTemplate>(nullptr,*PackagePath);
        if(!TestNotNull(TEXT("Production template"),Template))return false;
        for(int32 Seed:{0,42,73,7919})
        {
            FERProceduralConfig Config;
            Config.TemplateAsset=Template;
            Config.Seed=Seed;
            Config.ExpectedTeamSize=3;
            FERProceduralLayout Layout;
            if(!TestTrue(FString::Printf(TEXT("Build %s seed %d"),Name,Seed),
                ERProcedural::Build(Config,FERBlockRoomConfig(),Layout)))return false;
            uint32 Digest=0;
            auto Mix=[&](uint32 Value){Digest=HashCombine(Digest,Value);};
            auto MixTransform=[&](const FTransform& Transform){Mix(FCrc::StrCrc32(*Transform.ToString()));};
            Mix(Observe(Layout.GroundSurface));
            Mix(Observe(Layout.BoulderSurface));
            Mix(Observe(Layout.ThemeCeiling));
            Mix(Observe(Layout.ThemeMetalDetails));
            for(const auto& Panel:Layout.Panels)
            {
                MixTransform(Panel.Transform);
                Mix(GetTypeHash(Panel.Size));
                Mix(GetTypeHash(Panel.Cell));
                Mix(Observe(Panel.Surface));
                Mix(Observe(Panel.InteriorSurface));
            }
            for(const auto& Piece:Layout.FixedPieces)
            {
                MixTransform(Piece.Transform);
                // A generated override takes precedence over the imported slots.
                Mix(Observe(Piece.Surface));
                if(!Piece.Surface && Piece.Mesh && !Piece.CollisionOnly && !Piece.PawnBarrier)
                    for(const auto& Slot:Piece.Mesh->GetStaticMaterials())Mix(Observe(Slot.MaterialInterface));
            }
            for(const auto& Face:Layout.RoomShell)Mix(Observe(Face.Surface));
            for(const auto& Spawn:Layout.AlphaSpawns)MixTransform(Spawn);
            for(const auto& Spawn:Layout.OmegaSpawns)MixTransform(Spawn);
            AddInfo(FString::Printf(TEXT("ER_MAP_ASSET_LAYOUT %s %d %u"),Name,Seed,Digest));
        }
    }

    const TCHAR* const Levels[]={TEXT("MainMenu"),TEXT("Depot"),TEXT("CentralBuilding"),TEXT("MiddleEasternAlleys"),
        TEXT("FireTraining"),TEXT("Village"),TEXT("Town"),TEXT("Rocky"),TEXT("Ruins"),
        TEXT("City"),TEXT("LittleTown"),TEXT("Ramelle"),TEXT("Turnpike")};
    for(const TCHAR* Name:Levels)
    {
        const FString PackagePath=FString(TEXT("/Game/EclipseRecoil/Maps/L_"))+Name;
        auto* Package=LoadPackage(nullptr,*PackagePath,LOAD_None);
        auto* World=Package ? UWorld::FindWorldInPackage(Package):nullptr;
        if(!TestNotNull(TEXT("Production world"),World) || !TestNotNull(TEXT("Persistent level"),World->PersistentLevel.Get()))return false;
        for(AActor* Actor:World->PersistentLevel->Actors)
        {
            if(!Actor)continue;
            TInlineComponentArray<UMeshComponent*> Meshes(Actor);
            for(auto* Mesh:Meshes)
                for(int32 Slot=0;Slot<Mesh->GetNumMaterials();++Slot)Observe(Mesh->GetMaterial(Slot));
        }
    }
    TArray<FString> Paths;
    Surfaces.GetKeys(Paths);
    Paths.Sort();
    for(const FString& Path:Paths)
        AddInfo(FString::Printf(TEXT("ER_MAP_ASSET_SURFACE %s %s"),*Path,*Surfaces[Path]));
    return TestTrue(TEXT("Collected applied map materials"),!Paths.IsEmpty());
}
#endif
