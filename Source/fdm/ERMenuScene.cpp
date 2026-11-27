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
    ConcreteFinish = ConcreteAsset.Object;
    Cube = CubeAsset.Object;
    Fence = FenceAsset.Object;
    FloorFinish = FloorAsset.Object;
    CoverFinish = CoverAsset.Object;
    LampLens = LampAsset.Object;
#endif
    bReplicates = false;
    auto* Lens = GetCameraComponent();
    Lens->SetRelativeLocation(FVector(-810, 12, 181));
    Lens->SetRelativeRotation(FRotator(-7, 0, 0));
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
    for (const double Y : {-325., -55., 225.})
    {
        AddProp(Cube, CoverFinish, FVector(565, Y, 192), FVector(.22, .27, 3.84));
        AddProp(Cube, CoverFinish, FVector(542, Y, 267), FVector(.46, .75, .32));
        for (const double Offset : {-15., 15.})
            AddProp(Cube, LampLens, FVector(517, Y + Offset, 267), FVector(.03, .21, .15));
    }

    AddLight(FVector(-210, -95, 240), FVector(35, -353, 96), FLinearColor(.65f, .79f, 1.f), 1050, 36, true);
    AddLight(FVector(-190, 115, 205), FVector(218, 152, 72), FLinearColor(.63f, .74f, 1.f), 340, 40, false);
    AddLight(FVector(290, -175, 256), FVector(5, -75, 85), FLinearColor(1.f, .28f, .05f), 2550, 50, false);
    AddLight(FVector(425, 110, 88), FVector(568, -138, 75), FLinearColor(1.f, .19f, .025f), 2760, 66, false);
    AddLight(FVector(500, -320, 270), FVector(320, -170, 55), FLinearColor(.53f, .7f, 1.f), 375, 45, false);

    const FVector PronePosition(124, 176, 0);
    const FVector StandingPosition(148, -415, 0);
    const FVector ScopedPosition(295, 167, 0);
    const FVector KneelingPosition(-36, -305, 0);
    // Low cargo cases on opposite sides of the yard leave the weapons visible above the lids.
    Crate(StandingPosition + FVector(-23, 78, 47), FVector(116, 72, 94), -6);
    Crate(ScopedPosition + FVector(-38, -69, 30), FVector(100, 62, 60), 8);
    AddLight(FVector(-235, -40, 114), PronePosition + FVector(-14, -4, 32), FLinearColor(.66f, .76f, 1.f), 120, 28, false);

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
    AddOperator(Catalog.OmegaAppearance, Draw(EStance::KneelingScoped), ScopedPosition, StandingPosition + FVector(0, 0, 135),
        EStance::KneelingScoped, 2.4f, 4.8f);
    AddOperator(Catalog.OmegaAppearance, Draw(EStance::Prone), PronePosition, KneelingPosition + FVector(0, 0, 95),
        EStance::Prone, 1.2f, 5.1f);
    AddOperator(Catalog.AlphaAppearance, Draw(EStance::Standing), StandingPosition, ScopedPosition + FVector(0, 0, 95),
        EStance::Standing, .1f, 4.2f);
    AddOperator(Catalog.AlphaAppearance, Draw(EStance::Kneeling), KneelingPosition, PronePosition + FVector(0, 0, 35),
        EStance::Kneeling, 4.2f, 4.5f);
}

void AERMenuScene::AddOperator(const FERTeamAppearance& Appearance, UERWeaponData* Weapon,
    FVector Position, FVector Target, EStance Stance, float BreathPhase, float BreathPeriod)
{
    if (!Appearance.Mesh || !Appearance.AnimationClass) return;
    const bool bProne = Stance == EStance::Prone;
    const bool bKneeling = Stance == EStance::Kneeling || Stance == EStance::KneelingScoped;
    const double AimHeight = bProne ? 40. : bKneeling ? 95. : 135.;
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
    OperatorMesh->bPreviewProne = bProne;
    OperatorMesh->PreviewAimTarget = GetActorTransform().TransformPosition(Target);
    if (bProne)
    {
        float FloorOffset = 0;
        GConfig->GetFloat(TEXT("RespawnAndRage.ProneGrounding"), *Appearance.Mesh->GetPathName(), FloorOffset, GGameIni);
        OperatorMesh->PreviewFloorZ = Stand->GetComponentLocation().Z - 92.5;
        OperatorMesh->SetRelativeLocation(FVector(-85, 0, 17 + FMath::Clamp(FloorOffset, 0.f, 30.f) - 92.5));
        OperatorMesh->SetRelativeRotation(FQuat(FVector::YAxisVector, PI * .5f) * FRotator(0, -90, 0).Quaternion());
    }
    else if (bKneeling)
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
