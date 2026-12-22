#pragma once
#include "CoreMinimal.h"

// One continuous interval on the process clock, independent of rounds and map travel.
struct FERServerIdle
{
    static int32 TimeoutSeconds(const FString& ExecutionEnv, const FString& Override)
    {
        if (!Override.IsEmpty())
        {
            const int64 Seconds = FCString::Atoi64(*Override);
            if (Seconds >= 0 && Seconds <= MAX_int32 && LexToString(Seconds) == Override)
                return static_cast<int32>(Seconds);
            UE_LOG(LogTemp, Warning, TEXT("Invalid RR_SERVER_IDLE_SECONDS, using default"));
        }
        return ExecutionEnv == TEXT("AWS_ECS_FARGATE") ? 600 : 0;
    }

    enum class EEvent { None, Started, Cancelled, Expired };
    double EmptySince = -1;

    EEvent Observe(double Now, bool bHasClients, int32 Timeout)
    {
        if (Timeout <= 0) return EEvent::None;
        if (bHasClients)
        {
            if (EmptySince < 0) return EEvent::None;
            EmptySince = -1;
            return EEvent::Cancelled;
        }
        if (EmptySince < 0)
        {
            EmptySince = Now;
            return EEvent::Started;
        }
        return Now - EmptySince >= Timeout ? EEvent::Expired : EEvent::None;
    }
};
