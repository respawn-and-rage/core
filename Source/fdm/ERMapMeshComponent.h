#pragma once

#include "Components/DynamicMeshComponent.h"
#include "ERMapMeshComponent.generated.h"

// Procedural map surfaces that supply their own triangle collision to Chaos.
UCLASS()
class UERMapMeshComponent final : public UDynamicMeshComponent
{
    GENERATED_BODY()

public:
#if WITH_EDITOR
    virtual void GetMeshId(FString& OutMeshId) override;
#endif
};
