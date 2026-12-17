#pragma once
#include "CoreMinimal.h"
#include "ERMatch.h"
#include "GameFramework/Actor.h"
#include "ERSkull.generated.h"

UCLASS()
class FDM_API AERSkull : public AActor
{
    GENERATED_BODY()
public:
    AERSkull();
    EERTeam GetVictimTeam() const { return VictimTeam; }
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
    friend class AERGameMode;
    friend class AERReconProbe;
    int32 DroppedBy = INDEX_NONE; // Server-side match participant, survives disconnects.

    UPROPERTY(VisibleAnywhere) TObjectPtr<class UStaticMeshComponent> Coin;
    UPROPERTY(EditDefaultsOnly, Category="Skull Hunt") TObjectPtr<class USoundBase> PickupSound;
    UPROPERTY(Replicated) EERTeam VictimTeam = EERTeam::None;
    UPROPERTY(Replicated) double SpawnTime = 0;
};
