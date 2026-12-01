#pragma once

#include "Camera/CameraActor.h"
#include "GameFramework/Character.h"
#include "ERMenuScene.generated.h"

// Supplies the animation Blueprint with a stationary pawn and its view rotation.
UCLASS(Transient, NotBlueprintable)
class AERMenuPosePawn : public ACharacter
{
    GENERATED_BODY()

public:
    explicit AERMenuPosePawn(const FObjectInitializer& ObjectInitializer);
};

// The menu owns this local camera and its set for the lifetime of L_MainMenu.
UCLASS(Transient, NotBlueprintable)
class AERMenuScene : public ACameraActor
{
    GENERATED_BODY()

public:
    AERMenuScene();
    void Build(const class AERCharacter& Catalog);

private:
    enum class EStance { Standing, KneelingScoped, Kneeling };
    void AddOperator(const struct FERTeamAppearance& Appearance, class UERWeaponData* Weapon,
        FVector Position, FVector Target, EStance Stance, float BreathPhase, float BreathPeriod);
    void AddProp(UStaticMesh* Geometry, UMaterialInterface* Material, FVector Position,
        FVector Scale, float Yaw = 0);
    void AddLight(FVector Position, FVector Aim, FLinearColor Color, float Lumens, float Cone, bool bShadows);

    UPROPERTY() TObjectPtr<UStaticMesh> Cube;
    UPROPERTY() TObjectPtr<UStaticMesh> Fence;
    UPROPERTY() TObjectPtr<UMaterialInterface> ConcreteFinish;
    UPROPERTY() TObjectPtr<UMaterialInterface> FloorFinish;
    UPROPERTY() TObjectPtr<UMaterialInterface> CoverFinish;
    UPROPERTY() TObjectPtr<UMaterialInterface> LampLens;
    UPROPERTY() TObjectPtr<UMaterialInterface> WallIcon;
};
