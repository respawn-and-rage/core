#pragma once
#include "CoreMinimal.h"
#include "../ERFireInput.h"

class AERCharacter;
class AERPlayerController;
class UWorld;

namespace ERLabPresentation
{
struct FView : FERFireView
{
    TWeakObjectPtr<AERCharacter> Player, Target;
#if !UE_BUILD_SHIPPING
    uint64 Frame = 0;
    FVector HeadBone = FVector::ZeroVector;
    FVector Spine = FVector::ZeroVector;
    FVector Head = FVector::ZeroVector;
    double Speed = 0;
#endif
};

bool EnterExclusive(UWorld* World, const FString& BenchmarkDisplay = FString());
#if !UE_BUILD_SHIPPING
bool HasPresenterLibrary();
void SetVSync(bool bEnabled);
#endif
void AuditWindow(UWorld* World);
bool Start(UWorld* World);
void Stop(UWorld* World);
void Record(AERPlayerController* PC, AERCharacter* Player, AERCharacter* Target);
void Input(uint64 Timestamp);
const FView* Visible(const AERCharacter* Player, bool Press);
#if !UE_BUILD_SHIPPING
void BeginTick();
const FView* ProbeView();
#endif
}
