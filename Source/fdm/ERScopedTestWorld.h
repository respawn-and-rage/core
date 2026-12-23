#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/World.h"

// Keep a game context alive for actor destruction, including on early test failures.
class FERScopedTestWorld final
{
public:
    FERScopedTestWorld()
        : FERScopedTestWorld(UWorld::InitializationValues().AllowAudioPlayback(false)
            .CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).EnableTraceCollision(true))
    {}

    explicit FERScopedTestWorld(const UWorld::InitializationValues& Values)
        : World(UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Values))
    {
        if (World) GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    }

    ~FERScopedTestWorld()
    {
        if (!World) return;
        if (World->HasBegunPlay()) World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    }

    FERScopedTestWorld(const FERScopedTestWorld&) = delete;
    FERScopedTestWorld& operator=(const FERScopedTestWorld&) = delete;
    UWorld* Get() const { return World; }

private:
    UWorld* const World;
};
#endif
