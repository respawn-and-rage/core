#pragma once
#include "CoreMinimal.h"
#include "EROutdoorBackdrop.h"
#include "ERProceduralConfig.generated.h"
USTRUCT(BlueprintType)
struct FERProceduralConfig
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite) TObjectPtr<class UERMapTemplate> TemplateAsset;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Seed=42;
    // Authority-selected lighting, carried across regenerations.
    UPROPERTY() FEROutdoorLighting OutdoorLighting;
    // Zero preserves authored recipes for editor studies; hosted sessions use the server rule.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0",ClampMax="16")) int32 ExpectedTeamSize=0;
    // Replicated test witness only. Production always samples the seed (zero).
    UPROPERTY() int32 CrossingOverride=0;
    // One-based selection in the standalone Alleys archive. Zero uses the regular template.
    UPROPERTY() int32 AlleysArchive=0;
    UPROPERTY() bool bAlleyReference=false;
    UPROPERTY() bool bAlleyStreetLayout=false;
    UPROPERTY() bool bAlleyGraphLayout=false;
    UPROPERTY() bool bAlleyGalleria=false;
    // Prototype: Rooms connections from the baked PCGEx table. Off keeps the legacy graph.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="6",ClampMax="10")) int32 RoomCount=8;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="1",ClampMax="3")) int32 Floors=1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool AdditionalMaterials=false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool WindowGlass=false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 MinRoomSize=400;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 MaxRoomSize=800;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 CorridorWidth=200;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 BranchLength=300;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 DoorWidth=150;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 DoorHeight=225;
    // Layout chosen by the authority for this seed. 0 is the plain seed. Clients receive the
    // index with the descriptor and rebuild that plan without analysing anything.
    UPROPERTY() int32 MapCandidate=0;
    // Local deterministic retry index (never replicated): every peer repeats
    // the same bounded attempts from the replicated seed.
    int32 LayoutAttempt=0;
};
