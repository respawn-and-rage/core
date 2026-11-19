#include "ERCharacter.h"
#include "Animation/AnimBlueprint.h"

#if WITH_EDITOR
#include "Animation/AnimInstance.h"
#include "Animation/AnimCurveMetadata.h"
#include "AnimGraphNode_BoneDrivenController.h"
#include "AnimGraphNode_ComponentToLocalSpace.h"
#include "AnimGraphNode_LinkedInputPose.h"
#include "AnimGraphNode_LocalToComponentSpace.h"
#include "AnimGraphNode_Root.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphSchema.h"
#include "Engine/SkeletalMesh.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"

namespace
{
template <typename T>
T* NewPoseNode(UEdGraph& Graph, int32 X)
{
    FGraphNodeCreator<T> Creator(Graph);
    T* Node = Creator.CreateNode(false);
    Node->NodePosX = X;
    Creator.Finalize();
    return Node;
}

bool ConnectPose(UEdGraphNode& From, UEdGraphNode& To)
{
    for (UEdGraphPin* Out : From.Pins)
    {
        if (Out->Direction != EGPD_Output) continue;
        for (UEdGraphPin* In : To.Pins)
        {
            if (In->Direction == EGPD_Input && From.GetSchema()->TryCreateConnection(Out, In)) return true;
        }
    }
    return false;
}
}
#endif

bool AERCharacter::BuildGloveGripPostProcess(UAnimBlueprint* Blueprint, USkeletalMesh* GloveMesh)
{
#if WITH_EDITOR
    if (!Blueprint || !GloveMesh || Blueprint->TargetSkeleton != GloveMesh->GetSkeleton()) return false;
    TArray<UEdGraph*> Graphs;
    Blueprint->GetAllGraphs(Graphs);
    UEdGraph** Found = Graphs.FindByPredicate([](UEdGraph* G) { return G && G->GetFName() == TEXT("AnimGraph"); });
    if (!Found) return false;
    UEdGraph& Graph = **Found;
    TArray<UAnimGraphNode_Root*> Roots;
    TArray<UAnimGraphNode_BoneDrivenController*> Drivers;
    Graph.GetNodesOfClass(Roots);
    Graph.GetNodesOfClass(Drivers);
    if (Roots.Num() != 1) return false;
    if (Drivers.IsEmpty())
    {
        // Only populate a fresh animation graph. The input carries the original
        // animation through unchanged; these stock controls only write curves.
        if (Graph.Nodes.Num() != 1) return false;
        auto* Input = NewPoseNode<UAnimGraphNode_LinkedInputPose>(Graph, -1000);
        auto* Component = NewPoseNode<UAnimGraphNode_LocalToComponentSpace>(Graph, -800);
        if (!ConnectPose(*Input, *Component)) return false;
        UEdGraphNode* Previous = Component;
        for (int32 Side = 0; Side < 2; ++Side)
        {
            auto* Driver = NewPoseNode<UAnimGraphNode_BoneDrivenController>(Graph, -600 + Side * 200);
            Driver->Node.SourceBone.BoneName = Side == 0 ? TEXT("ring_02_l") : TEXT("pinky_02_r");
            Driver->Node.SourceComponent = EComponentType::RotationZ;
            Driver->Node.DestinationMode = EDrivenDestinationMode::MorphTarget;
            Driver->Node.ParameterName = Side == 0 ? TEXT("OperatorGripLeft") : TEXT("OperatorGripPinkyRight");
            // The controller samples the local Euler difference in degrees.
            Driver->Node.bUseRange = true;
            Driver->Node.RangeMin = -50.0;
            Driver->Node.RangeMax = -4.0;
            Driver->Node.RemappedMin = 1.0;
            Driver->Node.RemappedMax = 0.0;
            if (!ConnectPose(*Previous, *Driver)) return false;
            Previous = Driver;
        }
        auto* Local = NewPoseNode<UAnimGraphNode_ComponentToLocalSpace>(Graph, -200);
        if (!ConnectPose(*Previous, *Local) || !ConnectPose(*Local, *Roots[0])) return false;
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
        FKismetEditorUtilities::CompileBlueprint(Blueprint);
    }
    else if (Drivers.Num() != 2) return false;
    if (!Blueprint->GeneratedClass || Blueprint->Status == BS_Error) return false;
    GloveMesh->Modify();
    UAnimCurveMetaData* Metadata = GloveMesh->GetAssetUserData<UAnimCurveMetaData>();
    if (!Metadata)
    {
        Metadata = NewObject<UAnimCurveMetaData>(GloveMesh, NAME_None, RF_Transactional);
        GloveMesh->AddAssetUserData(Metadata);
    }
    // Mark these curves on the owned mesh. The shared FPS skeleton is also
    // used by other arms and has no dependency on this glove.
    for (FName Curve : {FName(TEXT("OperatorGripLeft")), FName(TEXT("OperatorGripPinkyRight")),
                       FName(TEXT("OperatorKnifeIndexKnuckle"))})
    {
        if (!GloveMesh->FindMorphTarget(Curve)) continue;
        Metadata->AddCurveMetaData(Curve);
        Metadata->SetCurveMetaDataMorphTarget(Curve, true);
    }
    GloveMesh->SetPostProcessAnimBlueprint(Blueprint->GeneratedClass.Get());
    GloveMesh->PostEditChange();
    return true;
#else
    return false;
#endif
}
