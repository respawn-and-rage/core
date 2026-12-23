#include "ERMapMeshComponent.h"

#if WITH_EDITOR
#include "Serialization/MemoryHasher.h"

void UERMapMeshComponent::GetMeshId(FString& OutMeshId)
{
    // UE 5.9 hashes simple shapes and flags in BodySetup, but expects the provider
    // to identify complex geometry. Dynamic meshes otherwise share one DDC entry
    // once large enough to be cached, even across different maps or damage states.
    FTriMeshCollisionData Data;
    if (!ContainsPhysicsTriMeshData(false) || !GetPhysicsTriMeshData(&Data, false)) return;

    FMemoryHasherBlake3 Hasher;
    Hasher << Data;
    OutMeshId = LexToString(Hasher.Finalize());
}
#endif
