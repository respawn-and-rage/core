#pragma once

#include "CoreMinimal.h"
#include "ERMapBallot.generated.h"

USTRUCT()
struct FERMapOption
{
    GENERATED_BODY()

    UPROPERTY() int32 MapIndex = INDEX_NONE;
    UPROPERTY() int32 Seed = 0;
    UPROPERTY() FIntPoint Metres = FIntPoint::ZeroValue;
    // One compressed, indexed floor plan per choice. Votes replicate separately.
    UPROPERTY() FString Preview;
};

struct FERProceduralConfig;

namespace ERMapBallot
{
    constexpr int32 Slots = 3;
    constexpr int32 Seconds = 30;
    constexpr int32 Resolution = 192;
    enum ETile : uint8 { Outside, Ground, Water, Low, Structure, High, Alpha, Omega, Count };

    void ApplyLayoutOptions(FERProceduralConfig& Config, const FString& Options);
    bool BuildPreview(FERMapOption& Option, int32 TeamSize, const FString& Options);
    bool Decode(const FString& Preview, TArray<uint8>& Tiles);
}
