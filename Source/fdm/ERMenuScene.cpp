#include "ERMenuScene.h"

#include "ERCharacter.h"
#include "ERLoadout.h"
#include "Misc/ConfigCacheIni.h"
#include "ERPostureMesh.h"
#include "ERWeapon.h"
#include "ERWorldWeaponPose.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Camera/CameraComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include "Misc/Guid.h"

AERMenuScene::AERMenuScene()
{
#if !UE_SERVER
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> CubeAsset(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> FenceAsset(TEXT("/Game/EclipseRecoil/Art/Industrial/SM_ER_AluminiumFenceModule.SM_ER_AluminiumFenceModule"));
    static const ConstructorHelpers::FObjectFinder<UMaterialInterface> FloorAsset(TEXT("/Game/EclipseRecoil/Art/SharedMaterials/Source/Materials/Ground/ManMade/MI_Asphalt02.MI_Asphalt02"));
    static const ConstructorHelpers::FObjectFinder<UMaterialInterface> CoverAsset(TEXT("/Game/EclipseRecoil/Art/SharedMaterials/Source/Materials/Metal/MI_CortenSteel01.MI_CortenSteel01"));
    static const ConstructorHelpers::FObjectFinder<UMaterialInterface> WallAsset(TEXT("/Game/EclipseRecoil/Art/SharedMaterials/Source/Materials/Concrete/MI_PouredConcrete01.MI_PouredConcrete01"));
    static const ConstructorHelpers::FObjectFinder<UMaterialInterface> LampAsset(TEXT("/Game/EclipseRecoil/Art/Lighting/M_OfficeCeilingWhite.M_OfficeCeilingWhite"));
    Cube = CubeAsset.Object;
    Fence = FenceAsset.Object;
    FloorFinish = FloorAsset.Object;
    CoverFinish = CoverAsset.Object;
    WallFinish = WallAsset.Object;
    LampLens = LampAsset.Object;
#endif
    bReplicates = false;
    auto* Lens = GetCameraComponent();
    Lens->SetRelativeLocation(FVector(-480, 0, 90));
    Lens->SetRelativeRotation(FRotator(-1, 0, 0));
    Lens->SetFieldOfView(62);
    Lens->bConstrainAspectRatio = false;
    Lens->bOverrideAspectRatioAxisConstraint = true;
    Lens->AspectRatioAxisConstraint = AspectRatio_MaintainYFOV;
    Lens->PostProcessSettings.bOverride_AutoExposureMethod = true;
    Lens->PostProcessSettings.AutoExposureMethod = AEM_Manual;
    Lens->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    Lens->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
    Lens->PostProcessSettings.bOverride_AutoExposureBias = true;
    Lens->PostProcessSettings.AutoExposureBias = -2;
    Lens->PostProcessSettings.bOverride_MotionBlurAmount = true;
    Lens->PostProcessSettings.MotionBlurAmount = 0;
    Lens->PostProcessSettings.bOverride_VignetteIntensity = true;
    Lens->PostProcessSettings.VignetteIntensity = .45f;
}

void AERMenuScene::Build(const AERCharacter& Catalog)
{
    // X goes into the set, Y goes across frame. Leave the right third dark for Slate.
    AddProp(Cube, FloorFinish, FVector(280, 0, -18), FVector(17, 14, .36));
    AddProp(Cube, WallFinish, FVector(620, 0, 195), FVector(.5, 14, 3.9));
    AddProp(Cube, WallFinish, FVector(175, -390, 150), FVector(8, .45, 3));
    AddProp(Cube, WallFinish, FVector(290, 370, 170), FVector(8, .45, 3.4));
    AddProp(Cube, CoverFinish, FVector(588, 0, 55), FVector(.24, 13.5, 1.1));
    AddProp(Cube, CoverFinish, FVector(571, 0, 118), FVector(.18, 13.5, .13));

    const auto Crate = [this](FVector Position, FVector Size, float Yaw)
    {
        AddProp(Cube, CoverFinish, Position, Size * .01, Yaw);
        const FRotator Turn(0, Yaw, 0);
        for (const double Side : {-1., 1.})
        {
            const FVector Rail(-Size.X * .5, Side * (Size.Y * .5 - 8), 0);
            AddProp(Cube, CoverFinish, Position + Turn.RotateVector(Rail), FVector(.12, .12, Size.Z * .01), Yaw);
        }
        AddProp(Cube, CoverFinish, Position + FVector(0, 0, Size.Z * .5),
            FVector(Size.X + 5, Size.Y + 5, 6) * .01, Yaw);
    };
    Crate(FVector(-155, -240, 23), FVector(108, 145, 46), -12);
    Crate(FVector(228, -260, 24), FVector(135, 120, 48), 6);
    Crate(FVector(233, 112, 35), FVector(110, 138, 70), -9);
    Crate(FVector(320, 173, 42), FVector(123, 132, 84), 8);
    AddProp(Fence, nullptr, FVector(530, -224, 118), FVector::OneVector, 90);
    AddProp(Fence, nullptr, FVector(530, 46, 118), FVector::OneVector, 90);
    for (const double Y : {-325., -55., 225.})
    {
        AddProp(Cube, CoverFinish, FVector(565, Y, 192), FVector(.22, .27, 3.84));
        AddProp(Cube, CoverFinish, FVector(542, Y, 267), FVector(.46, .75, .32));
        for (const double Offset : {-15., 15.})
            AddProp(Cube, LampLens, FVector(517, Y + Offset, 267), FVector(.03, .21, .15));
    }

    AddLight(FVector(-195, -240, 293), FVector(65, -95, 70), FLinearColor(.65f, .79f, 1.f), 770, 36, true);
    AddLight(FVector(-190, 115, 205), FVector(30, -50, 80), FLinearColor(.63f, .74f, 1.f), 210, 40, false);
    AddLight(FVector(290, -175, 256), FVector(5, -75, 85), FLinearColor(1.f, .28f, .05f), 2550, 50, false);
    AddLight(FVector(425, 110, 88), FVector(568, -138, 75), FLinearColor(1.f, .19f, .025f), 2760, 66, false);
    AddLight(FVector(500, -320, 270), FVector(320, -170, 55), FLinearColor(.53f, .7f, 1.f), 375, 45, false);

    const FVector PronePosition(16, -58, 0);
    AddLight(FVector(-265, -40, 114), PronePosition + FVector(-14, -4, 32), FLinearColor(.66f, .76f, 1.f), 120, 28, false);

    auto* Haze = NewObject<UExponentialHeightFogComponent>(this);
    Haze->SetupAttachment(GetRootComponent());
    Haze->SetFogDensity(.06f);
    Haze->SetFogHeightFalloff(.36f);
    Haze->SetFogInscatteringColor(FLinearColor(.11f, .077f, .065f));
    Haze->SetStartDistance(485.f);
    Haze->RegisterComponent();

    TArray<UERWeaponData*> Primaries;
    for (const auto& Weapon : Catalog.ReferenceArsenal)
    {
        if (!Weapon || !Weapon->Mesh || !Weapon->bWorldReferencePose) continue;
        // The five primary slots are shotgun, assault, marksman, sniper and launcher.
        for (int32 Slot = 3; Slot <= 7; ++Slot)
            if (Weapon->GetFName() == ERLoadouts::WeaponAssetName(Slot))
            {
                Primaries.AddUnique(Weapon.Get());
                break;
            }
    }
    FRandomStream Random(static_cast<int32>(GetTypeHash(FGuid::NewGuid())));
    const auto Draw = [&Primaries, &Random](EStance Stance) -> UERWeaponData*
    {
        TArray<int32, TInlineAllocator<5>> Eligible;
        for (int32 Index = 0; Index < Primaries.Num(); ++Index)
        {
            const auto* Weapon = Primaries[Index];
            if (Stance == EStance::KneelingScoped && Weapon->ScopeMode != 2) continue;
            if (Stance == EStance::Prone && Weapon->Payload != EERPayload::Bullet) continue;
            Eligible.Add(Index);
        }
        if (Eligible.IsEmpty()) return nullptr;
        const int32 Pick = Eligible[Random.RandRange(0, Eligible.Num() - 1)];
        auto* Weapon = Primaries[Pick];
        Primaries.RemoveAtSwap(Pick);
        return Weapon;
    };

    // Resolve the restricted poses first, then draw freely from the remaining catalog.
    AddOperator(Catalog.OmegaAppearance, Draw(EStance::KneelingScoped), FVector(-40, -123, 0),
        EStance::KneelingScoped, 2.4f, 4.8f);
    AddOperator(Catalog.OmegaAppearance, Draw(EStance::Prone), PronePosition,
        EStance::Prone, 1.2f, 5.1f);
    AddOperator(Catalog.AlphaAppearance, Draw(EStance::Standing), FVector(49, -220, 0),
        EStance::Standing, .1f, 4.2f);
    AddOperator(Catalog.AlphaAppearance, Draw(EStance::Kneeling), FVector(-30, 49, 0),
        EStance::Kneeling, 4.2f, 4.5f);
}

void AERMenuScene::AddOperator(const FERTeamAppearance& Appearance, UERWeaponData* Weapon,
    FVector Position, EStance Stance, float BreathPhase, float BreathPeriod)
{
    if (!Appearance.Mesh || !Appearance.CorpsePose) return;
    const bool bProne = Stance == EStance::Prone;
    const bool bKneeling = Stance == EStance::Kneeling || Stance == EStance::KneelingScoped;
    const FVector CameraPosition = GetCameraComponent()->GetRelativeLocation();
    const double AimHeight = bProne ? 40. : bKneeling ? 95. : 135.;
    const FRotator Aim = (CameraPosition - Position - FVector(0, 0, AimHeight)).Rotation();
    auto* Stand = NewObject<USceneComponent>(this);
    Stand->SetupAttachment(GetRootComponent());
    Stand->SetRelativeLocationAndRotation(Position + FVector(0, 0, 92.5), FRotator(0, Aim.Yaw, 0));
    Stand->RegisterComponent();

    auto* OperatorMesh = NewObject<UERPostureMesh>(this);
    OperatorMesh->SetupAttachment(Stand);
    OperatorMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    OperatorMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    OperatorMesh->bEnableUpdateRateOptimizations = false;
    OperatorMesh->RegisterComponent();
    Appearance.Apply(OperatorMesh, true);
    OperatorMesh->PreviewAppearance = Appearance;
    OperatorMesh->PreviewAimRotation = Aim;
    OperatorMesh->bPreviewKneeling = bKneeling;
    OperatorMesh->bPreviewScoped = Stance == EStance::KneelingScoped;
    OperatorMesh->bPreviewProne = bProne;
    OperatorMesh->PreviewAimTarget = GetCameraComponent()->GetComponentLocation();
    if (bProne)
    {
        float FloorOffset = 0;
        GConfig->GetFloat(TEXT("RespawnAndRage.ProneGrounding"), *Appearance.Mesh->GetPathName(), FloorOffset, GGameIni);
        OperatorMesh->PreviewFloorZ = Stand->GetComponentLocation().Z - 92.5;
        OperatorMesh->SetRelativeLocation(FVector(-85, 0, 17 + FMath::Clamp(FloorOffset, 0.f, 30.f) - 92.5));
        OperatorMesh->SetRelativeRotation(FQuat(FVector::YAxisVector, PI * .5f) * FRotator(0, -90, 0).Quaternion());
    }
    OperatorMesh->PreviewBreathPhase = BreathPhase;
    OperatorMesh->PreviewBreathPeriod = BreathPeriod;
    if (auto* Anim = OperatorMesh->GetSingleNodeInstance())
    {
        Anim->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);
        Anim->SetPosition(.2f * BreathPhase, false);
    }

    if (!Weapon || !OperatorMesh->DoesSocketExist(TEXT("ER_Palm_R"))) return;
    OperatorMesh->PreviewWeapon = Weapon;
    auto* WeaponPart = NewObject<USkeletalMeshComponent>(this);
    WeaponPart->SetupAttachment(OperatorMesh, TEXT("ER_Palm_R"));
    WeaponPart->SetSkeletalMeshAsset(Weapon->Mesh);
    WeaponPart->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    WeaponPart->SetRelativeTransform(ERWorldWeaponPose::Attachment(*Weapon, OperatorMesh->GetSocketTransform(TEXT("ER_Palm_R")).GetScale3D().X));
    WeaponPart->RegisterComponent();
    if (Weapon->WeaponIdleAnimation) WeaponPart->PlayAnimation(Weapon->WeaponIdleAnimation, true);
    if (Weapon->SightMesh)
    {
        auto* Optic = NewObject<USkeletalMeshComponent>(this);
        Optic->SetupAttachment(WeaponPart);
        Optic->SetSkeletalMeshAsset(Weapon->SightMesh);
        Optic->SetRelativeTransform(Weapon->SightTransform);
        Optic->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Optic->RegisterComponent();
    }
}

void AERMenuScene::AddProp(UStaticMesh* Geometry, UMaterialInterface* Material, FVector Position,
    FVector Scale, float Yaw)
{
    if (!Geometry) return;
    auto* Prop = NewObject<UStaticMeshComponent>(this);
    Prop->SetupAttachment(GetRootComponent());
    Prop->SetStaticMesh(Geometry);
    Prop->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Prop->SetRelativeLocationAndRotation(Position, FRotator(0, Yaw, 0));
    Prop->SetRelativeScale3D(Scale);
    if (Material) Prop->SetMaterial(0, Material);
    Prop->RegisterComponent();
}

void AERMenuScene::AddLight(FVector Position, FVector Aim, FLinearColor Color, float Lumens, float Cone, bool bShadows)
{
    auto* Fixture = NewObject<USpotLightComponent>(this);
    Fixture->SetupAttachment(GetRootComponent());
    Fixture->SetRelativeLocationAndRotation(Position, (Aim - Position).Rotation());
    Fixture->SetMobility(EComponentMobility::Movable);
    Fixture->SetIntensityUnits(ELightUnits::Lumens);
    Fixture->SetIntensity(Lumens);
    Fixture->SetLightColor(Color);
    Fixture->SetAttenuationRadius(1250);
    Fixture->SetInnerConeAngle(Cone * .55f);
    Fixture->SetOuterConeAngle(Cone);
    Fixture->SetCastShadows(bShadows);
    Fixture->RegisterComponent();
}
