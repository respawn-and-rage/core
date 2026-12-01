#include "ERMenuScene.h"

#include "ERCharacter.h"
#include "ERLoadout.h"
#include "EROutdoorBackdrop.h"
#include "Misc/ConfigCacheIni.h"
#include "ERPostureMesh.h"
#include "ERWeapon.h"
#include "ERWorldWeaponPose.h"
#include "AIController.h"
#include "Animation/AnimInstance.h"
#include "Components/ChildActorComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Camera/CameraComponent.h"
#include "Components/DecalComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include "Misc/Guid.h"

AERMenuPosePawn::AERMenuPosePawn(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer.SetDefaultSubobjectClass<UERPostureMesh>(ACharacter::MeshComponentName))
{
    bReplicates = false;
    AutoPossessAI = EAutoPossessAI::Disabled;
    bUseControllerRotationYaw = false;
    SetActorEnableCollision(false);
    GetCharacterMovement()->DisableMovement();
    GetCharacterMovement()->PrimaryComponentTick.bStartWithTickEnabled = false;
    GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    GetMesh()->bEnableUpdateRateOptimizations = false;
}

AERMenuScene::AERMenuScene()
{
#if !UE_SERVER
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> CubeAsset(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> FenceAsset(TEXT("/Game/EclipseRecoil/Art/Industrial/SM_ER_AluminiumFenceModule.SM_ER_AluminiumFenceModule"));
    static const ConstructorHelpers::FObjectFinder<UMaterialInterface> FloorAsset(TEXT("/Game/EclipseRecoil/Art/SharedMaterials/Source/Materials/Ground/ManMade/MI_Asphalt02.MI_Asphalt02"));
    static const ConstructorHelpers::FObjectFinder<UMaterialInterface> CoverAsset(TEXT("/Game/EclipseRecoil/Art/SharedMaterials/Source/Materials/Metal/MI_CortenSteel01.MI_CortenSteel01"));
    static const ConstructorHelpers::FObjectFinder<UMaterialInterface> LampAsset(TEXT("/Game/EclipseRecoil/Art/Lighting/M_OfficeCeilingWhite.M_OfficeCeilingWhite"));
    static const ConstructorHelpers::FObjectFinder<UMaterialInterface> ConcreteAsset(TEXT("/Game/EclipseRecoil/Art/SharedMaterials/Source/Materials/Concrete/MI_PouredConcrete01.MI_PouredConcrete01"));
    static ConstructorHelpers::FObjectFinderOptional<UMaterialInterface> WallIconAsset(
        TEXT("/Game/EclipseRecoil/Art/Menu/M_MenuWallIcon.M_MenuWallIcon"));
    WallIcon = WallIconAsset.Get();
    ConcreteFinish = ConcreteAsset.Object;
    Cube = CubeAsset.Object;
    Fence = FenceAsset.Object;
    FloorFinish = FloorAsset.Object;
    CoverFinish = CoverAsset.Object;
    LampLens = LampAsset.Object;
#endif
    bReplicates = false;
    auto* Lens = GetCameraComponent();
    Lens->SetRelativeLocation(FVector(-622, 87, 67));
    Lens->SetRelativeRotation(FRotator(8, 0, 0));
    Lens->SetFieldOfView(61);
    Lens->bConstrainAspectRatio = false;
    Lens->bOverrideAspectRatioAxisConstraint = true;
    Lens->AspectRatioAxisConstraint = AspectRatio_MaintainYFOV;
    Lens->PostProcessSettings.bOverride_AutoExposureMethod = true;
    Lens->PostProcessSettings.AutoExposureMethod = AEM_Manual;
    Lens->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    Lens->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
    Lens->PostProcessSettings.bOverride_AutoExposureBias = true;
    Lens->PostProcessSettings.AutoExposureBias = -2.55f;
    Lens->PostProcessSettings.bOverride_MotionBlurAmount = true;
    Lens->PostProcessSettings.MotionBlurAmount = 0;
    Lens->PostProcessSettings.bOverride_VignetteIntensity = true;
    Lens->PostProcessSettings.VignetteIntensity = .50f;
    Lens->PostProcessSettings.bOverride_DepthOfFieldFocalDistance = true;
    Lens->PostProcessSettings.DepthOfFieldFocalDistance = 540.f;
    Lens->PostProcessSettings.bOverride_DepthOfFieldFstop = true;
    Lens->PostProcessSettings.DepthOfFieldFstop = 3.2f;
    Lens->PostProcessSettings.bOverride_BloomIntensity = true;
    Lens->PostProcessSettings.BloomIntensity = .8f;
}

void AERMenuScene::Build(const AERCharacter& Catalog)
{
    // X goes into the set, Y goes across frame. Keep the squad clear of the right-hand menu.
    FRandomStream Random(static_cast<int32>(GetTypeHash(FGuid::NewGuid())));
    EROutdoorBackdrop::AddNightSky(*this, Random);
    AddProp(Cube, FloorFinish, FVector(280, 0, -18), FVector(100, 100, .36));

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
    // A raised loading bay with an open entrance and a shuttered service door.
    AddProp(Cube, ConcreteFinish, FVector(550, -235, 40), FVector(2.8, 6.8, .8));
    AddProp(Cube, ConcreteFinish, FVector(391, -502, 20), FVector(.38, 1.38, .4));
    for (const double Y : {-550., -230., 80.})
        AddProp(Cube, ConcreteFinish, FVector(440, Y, 206), FVector(.28, .28, 2.52));
    AddProp(Cube, CoverFinish, FVector(550, -235, 341), FVector(3.1, 7.1, .18));
    AddProp(Cube, ConcreteFinish, FVector(685, -235, 205), FVector(.24, 6.8, 2.5));
    for (int32 Slat = 0; Slat < 12; ++Slat)
        AddProp(Cube, CoverFinish, FVector(668, -365, 90 + Slat * 17), FVector(.12, 2.35, .16));
    Crate(FVector(520, -90, 119), FVector(105, 125, 78), 0);
    Crate(FVector(320, -380, 40), FVector(140, 120, 80), 0);
    AddProp(Fence, nullptr, FVector(530, 186, 0), FVector::OneVector, 90);
    AddProp(Fence, nullptr, FVector(355, -645, 0), FVector::OneVector, 0);
    AddProp(Cube, CoverFinish, FVector(438, 225, 233), FVector(.48, 4.5, .15));
    if (WallIcon)
    {
        AddProp(Cube, ConcreteFinish, FVector(270, 122, 150), FVector(.28, 2.26, 3));
        auto* Mark = NewObject<UDecalComponent>(this);
        Mark->SetupAttachment(GetRootComponent());
        // Decal U follows local Z and V follows local Y.
        Mark->SetRelativeLocationAndRotation(FVector(255, 122, 198), FRotator(0, 0, 90));
        Mark->DecalSize = FVector(4, 87, 87);
        Mark->SetFadeScreenSize(0);
        Mark->SetDecalMaterial(WallIcon);
        Mark->RegisterComponent();
        AddLight(FVector(100, 305, 275), FVector(255, 122, 198), FLinearColor(1.f, .82f, .63f), 100, 34, false);
    }
    for (const double Y : {-410., 365.})
    {
        AddProp(Cube, CoverFinish, FVector(355, Y, 185), FVector(.22, .27, 3.7));
        AddProp(Cube, CoverFinish, FVector(332, Y, 325), FVector(.42, .88, .68));
        for (const double OffsetY : {-19., 19.})
            for (const double OffsetZ : {-15., 15.})
                AddProp(Cube, LampLens, FVector(310, Y + OffsetY, 325 + OffsetZ), FVector(.04, .28, .22));
    }

    // Frame the squad with cover and leave the foreground rifles unobstructed.
    AddProp(Cube, ConcreteFinish, FVector(-125, -350, 47), FVector(.48, 1.55, .94), -12);
    AddProp(Cube, ConcreteFinish, FVector(-90, 405, 56), FVector(.62, 1.62, 1.12), 14);
    Crate(FVector(-410, -34, 15), FVector(72, 86, 30), -16);
    Crate(FVector(-390, 242, 19), FVector(78, 100, 38), 15);
    Crate(FVector(65, 120, 35), FVector(92, 80, 70), 8);

    AddLight(FVector(-285, -285, 250), FVector(-34, -112, 90), FLinearColor(.72f, .83f, 1.f), 1450, 42, true);
    AddLight(FVector(-255, 75, 182), FVector(-40, -15, 75), FLinearColor(.63f, .74f, 1.f), 540, 32, false);
    AddLight(FVector(-220, 205, 132), FVector(-121, 151, 83), FLinearColor(.74f, .82f, 1.f), 65, 29, false);
    AddLight(FVector(195, -345, 160), FVector(-95, -140, 80), FLinearColor(1.f, .24f, .055f), 2500, 47, false);
    AddLight(FVector(230, 160, 177), FVector(-115, -15, 64), FLinearColor(1.f, .20f, .045f), 2350, 52, false);
    AddLight(FVector(310, -380, 325), FVector(140, -205, 0), FLinearColor(.69f, .8f, 1.f), 5500, 39, false);
    AddLight(FVector(310, 335, 325), FVector(165, 235, 0), FLinearColor(.68f, .78f, 1.f), 2400, 39, false);

    auto* Haze = NewObject<UExponentialHeightFogComponent>(this);
    Haze->SetupAttachment(GetRootComponent());
    Haze->SetFogDensity(.06f);
    Haze->SetFogHeightFalloff(.36f);
    Haze->SetFogInscatteringColor(FLinearColor(.11f, .077f, .065f));
    Haze->SetStartDistance(485.f);
    Haze->RegisterComponent();

    TArray<UERWeaponData*, TInlineAllocator<5>> Primaries;
    for (int32 Slot = 3; Slot <= 7; ++Slot)
    {
        const FName AssetName = ERLoadouts::WeaponAssetName(Slot);
        for (const auto& Weapon : Catalog.ReferenceArsenal)
        {
            if (Weapon && Weapon->Mesh && Weapon->bWorldReferencePose && Weapon->GetFName() == AssetName)
            {
                Primaries.Add(Weapon.Get());
                break;
            }
        }
    }

    const auto DrawWeapon = [&Primaries, &Random](bool bScoped) -> UERWeaponData*
    {
        TArray<UERWeaponData*, TInlineAllocator<5>> Eligible;
        for (auto* Weapon : Primaries)
            if (!bScoped || Weapon->ScopeMode == 2)
                Eligible.Add(Weapon);
        if (Eligible.IsEmpty()) return nullptr;

        auto* Pick = Eligible[Random.RandRange(0, Eligible.Num() - 1)];
        Primaries.RemoveAll([Pick](const UERWeaponData* Candidate) { return Candidate->Mesh == Pick->Mesh; });
        return Pick;
    };

    // Reserve a scoped weapon before drawing for the three unrestricted poses.
    auto* ScopedWeapon = DrawWeapon(true);
    AddOperator(Catalog.AlphaAppearance, DrawWeapon(false), FVector(10, -178, 0), FVector(-950, -461, 135),
        EStance::Standing, .1f, 4.2f);
    AddOperator(Catalog.OmegaAppearance, DrawWeapon(false), FVector(30, 4, 0), FVector(-965, 450, 145),
        EStance::Standing, 1.2f, 5.1f);
    AddOperator(Catalog.AlphaAppearance, ScopedWeapon, FVector(-170, -60, 0), FVector(-1020, 142, 66),
        EStance::KneelingScoped, 2.4f, 4.8f);
    AddOperator(Catalog.OmegaAppearance, DrawWeapon(false), FVector(-121, 151, 0), FVector(-865, 814, -140),
        EStance::Kneeling, 4.2f, 4.5f);
}

void AERMenuScene::AddOperator(const FERTeamAppearance& Appearance, UERWeaponData* Weapon,
    FVector Position, FVector Target, EStance Stance, float BreathPhase, float BreathPeriod)
{
    if (!Appearance.Mesh || !Appearance.AnimationClass) return;
    const bool bKneeling = Stance == EStance::Kneeling || Stance == EStance::KneelingScoped;
    const double AimHeight = bKneeling ? 95. : 135.;
    const FRotator Aim = (Target - Position - FVector(0, 0, AimHeight)).Rotation();
    auto* Stand = NewObject<UChildActorComponent>(this);
    Stand->SetupAttachment(GetRootComponent());
    Stand->SetRelativeLocationAndRotation(Position + FVector(0, 0, 92.5), FRotator(0, Aim.Yaw, 0));
    Stand->SetChildActorClass(AERMenuPosePawn::StaticClass());
    Stand->RegisterComponent();
    auto* OperatorPawn = Cast<AERMenuPosePawn>(Stand->GetChildActor());
    if (!OperatorPawn) return;

    // The rifle graph reads GetControlRotation from its pawn, including the aim offset.
    auto* View = NewObject<UChildActorComponent>(this);
    View->SetupAttachment(Stand);
    View->SetChildActorClass(AAIController::StaticClass());
    View->RegisterComponent();
    if (auto* Controller = Cast<AAIController>(View->GetChildActor()))
    {
        Controller->SetActorTickEnabled(false);
        Controller->Possess(OperatorPawn);
        Controller->SetControlRotation(Aim);
    }

    OperatorPawn->GetCharacterMovement()->DisableMovement();
    OperatorPawn->GetCharacterMovement()->SetComponentTickEnabled(false);
    auto* OperatorMesh = CastChecked<UERPostureMesh>(OperatorPawn->GetMesh());
    Appearance.Apply(OperatorMesh);
    OperatorMesh->PreviewAppearance = Appearance;
    OperatorMesh->PreviewAimRotation = Aim;
    OperatorMesh->bPreviewKneeling = bKneeling;
    OperatorMesh->bPreviewScoped = Stance == EStance::KneelingScoped;
    OperatorMesh->PreviewAimTarget = GetActorTransform().TransformPosition(Target);
    if (bKneeling)
    {
        float FloorOffset = 0;
        GConfig->GetFloat(TEXT("RespawnAndRage.CrouchGrounding"), *Appearance.Mesh->GetPathName(), FloorOffset, GGameIni);
        OperatorMesh->AddLocalOffset(FVector(0, 0, FloorOffset));
    }
    OperatorMesh->PreviewBreathPhase = BreathPhase;
    OperatorMesh->PreviewBreathPeriod = BreathPeriod;
    if (auto* Anim = OperatorMesh->GetAnimInstance())
        Anim->SetRootMotionMode(ERootMotionMode::IgnoreRootMotion);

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
