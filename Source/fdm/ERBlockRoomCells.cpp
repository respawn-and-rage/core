// 5cm cell mode of AERBlockRoom: logical cells per panel, one dynamic mesh
// (visible faces only) and one aggregate-box body per dirty chunk.
#include "ERBlockRoom.h"
#include "ERCellMesher.h"
#include "ERMeshCells.h"
#include "ERCellNetShard.h"
#include "ERCellRecovery.h"
#include "ERPlayerController.h"
#include "ERProceduralMap.h"
#include "ERMapMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "EngineUtils.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundBase.h"
#include "Misc/Crc.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/App.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "PhysicsEngine/BodySetup.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

using UE::Geometry::FDynamicMesh3;
using UE::Geometry::FIndex3i;

namespace
{
    // 8 x 8 chunks of 32 cells: 12.8m at 5cm, so most panels draw as one component.
    constexpr int32 CellGroupTile=8;

    // Generated box skins share the displaced surface and collision of ordinary panels.
    // Only authored hollow meshes require triangle clipping.
    bool NeedsClipping(const FERCellPanel& P)
    {
        return !P.Skin.IsEmpty() && !P.bSolidSkin;
    }

    void TagStructure(UDynamicMeshComponent* Mesh,const FERCellPanel& P)
    {
        Mesh->ComponentTags.Add(TEXT("ERDestructibleShell"));Mesh->ComponentTags.Add(P.SkinName);
        const FString Structure=P.SkinName.ToString();
        if(P.SkinName==TEXT("TownRoof"))Mesh->ComponentTags.Add(TEXT("ERTemplateRoof"));
        if(Structure.StartsWith(TEXT("AlleyModule_")) && (Structure.EndsWith(TEXT("_Roof")) || Structure.EndsWith(TEXT("_Floor"))))
            Mesh->ComponentTags.Add(FName(*Structure.LeftChop(Structure.EndsWith(TEXT("_Roof")) ? 5:6)));
    }
}

// Occlusion results from the intact wall can hide newly exposed objects for a
// frame. Discard those queries only for the next affected gameplay view family.
// A camera cut would also discard temporal history across the whole screen.
class FERBreachVisibility final : public FWorldSceneViewExtension
{
public:
    using FWorldSceneViewExtension::FWorldSceneViewExtension;

    void Add(const FBox& Bounds)
    {
        if (Frame != GFrameCounter)
        {
            Pending.Reset();
            Frame = GFrameCounter;
        }
        Pending.Add(Bounds);
    }

    virtual void BeginRenderViewFamily(FSceneViewFamily& Family) override
    {
        if (!Family.bIsMainViewFamily || Pending.IsEmpty()) return;
        for (const FSceneView* View : Family.Views)
        {
            if (Pending.ContainsByPredicate([View](const FBox& Box)
                { return View->ViewFrustum.IntersectBox(Box.GetCenter(), Box.GetExtent()); }))
            {
                Family.EngineShowFlags.SetDisableOcclusionQueries(true);
                break;
            }
        }
        Pending.Reset();
    }

private:
    uint64 Frame = 0;
    TArray<FBox> Pending;
};

void AERBlockRoom::CommitCellMeshes(TConstArrayView<int32> DirtyChunks)
{
    for (int32 Chunk : DirtyChunks) RebuildCellChunk(Chunk);
    FlushSkinMeshes();
    if (DirtyChunks.IsEmpty() || !FApp::CanEverRender() || GetNetMode() == NM_DedicatedServer || !GetWorld()->IsGameWorld()) return;
    if (!BreachVisibility) BreachVisibility = FSceneViewExtensions::NewExtension<FERBreachVisibility>(GetWorld());
    for (int32 Chunk : DirtyChunks)
        BreachVisibility->Add(CellWorld.GetChunks()[Chunk].Bounds.TransformBy(GetActorTransform()));
}

void AERBlockRoom::ClearCells()
{
    BreachVisibility.Reset();
    for (const auto& Chunks : CellGroupChunks) if (auto* Mesh = CellMeshes.IsValidIndex(Chunks[0]) ? CellMeshes[Chunks[0]].Get() : nullptr)
    {
        RemoveInstanceComponent(Mesh); Mesh->DestroyComponent();
        // Free the deterministic, net-addressable name before a regeneration reuses it.
        Mesh->Rename(*MakeUniqueObjectName(this, UDynamicMeshComponent::StaticClass(), TEXT("DeadCells")).ToString(), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
    }
    for(auto& Entry:SkinMeshes)if(auto* Mesh=Entry.Value.Get())
    {RemoveInstanceComponent(Mesh);Mesh->DestroyComponent();Mesh->Rename(*MakeUniqueObjectName(this,UDynamicMeshComponent::StaticClass(),TEXT("DeadSkin")).ToString(),nullptr,REN_DontCreateRedirectors|REN_NonTransactional);}
    SkinMeshes.Reset();SkinComponentPanels.Reset();SkinClipCaches.Reset();DirtySkinPanels.Reset();
    CellMeshes.Reset(); CellComponentChunks.Reset(); ChunkQuads.Reset(); ChunkBoxes.Reset(); AppliedChunkRevisions.Reset();
    ChunkGroups.Reset(); CellGroupChunks.Reset(); CellGroupBoxes.Reset(); ChunkFaceCache.Reset(); ChunkBoxCache.Reset(); DirtyCellGroups.Reset();
}

void AERBlockRoom::BuildCellComponents()
{
    const auto& Chunks = CellWorld.GetChunks();
    const auto& Panels = CellWorld.GetPanels();
    const auto* Map=Cast<AERProceduralMap>(this);
    const bool FireCargo=Map && Map->LayoutConfig.TemplateAsset &&
        Map->LayoutConfig.TemplateAsset->Archetype==EERMapArchetype::FireTraining;
    CellMeshes.Init(nullptr, Chunks.Num()); ChunkGroups.Init(INDEX_NONE, Chunks.Num());
    ChunkQuads.Init(0, Chunks.Num()); ChunkBoxes.Init(0, Chunks.Num());
    ChunkFaceCache.SetNum(Chunks.Num()); ChunkBoxCache.SetNum(Chunks.Num());
    for (int32 PanelIndex = 0; PanelIndex < Panels.Num(); ++PanelIndex)
    {
        const auto& Panel = Panels[PanelIndex];
        if(NeedsClipping(Panel)){DirtySkinPanels.Add(PanelIndex);continue;}
        for (int32 TZ = 0; TZ < Panel.ChunksZ; TZ += CellGroupTile)
            for (int32 TX = 0; TX < Panel.ChunksX; TX += CellGroupTile)
            {
                const int32 Group = CellGroupChunks.Num();
                auto& Members = CellGroupChunks.AddDefaulted_GetRef(); CellGroupBoxes.Add(0);
                for (int32 CZ = TZ; CZ < FMath::Min(TZ + CellGroupTile, Panel.ChunksZ); ++CZ)
                    for (int32 CX = TX; CX < FMath::Min(TX + CellGroupTile, Panel.ChunksX); ++CX)
                        Members.Add(Panel.FirstChunk + CZ * Panel.ChunksX + CX);
                auto* Mesh = NewObject<UERMapMeshComponent>(this, *FString::Printf(TEXT("Cells_P%d_G%d"), Panel.Id, Group));
                AddInstanceComponent(Mesh);
                Mesh->SetMobility(EComponentMobility::Movable);
                // Movable groups become pawns' movement bases: corrections carry them by
                // name, identical on host and clients for the same layout.
                Mesh->SetNetAddressable();
                Mesh->SetupAttachment(RootComponent);
                Mesh->SetRelativeTransform(Panel.Transform);
                // Mesh and collision are rebuilt together, explicitly, once per batch.
                Mesh->SetDeferredCollisionUpdatesEnabled(true, false);
                // Panels change only on damage: cache their draw commands instead of
                // collecting mesh batches for every view on every frame.
                Mesh->SetMeshDrawPath(EDynamicMeshDrawPath::StaticDraw);
                Mesh->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
                Mesh->CollisionType = Panel.bIrregularFracture ? CTF_UseComplexAsSimple:CTF_UseSimpleAsComplex;
                Mesh->bEnableComplexCollision = Panel.bIrregularFracture;
                Mesh->SetCollisionProfileName(TEXT("BlockAll"));
                Mesh->SetCanEverAffectNavigation(false);
                if (auto* Surface = Panel.Surface ? Panel.Surface : MaterialCatalog->Find(Panel.Material)->Surface.Get()) Mesh->SetMaterial(0, Surface);
                if(Panel.bSolidSkin)
                {
                    TagStructure(Mesh,Panel);
                    Mesh->SetMaterial(1,Panel.InteriorSurface ? Panel.InteriorSurface:MaterialCatalog->Find(Panel.Material)->Surface.Get());
                }
                if(FireCargo && Panel.Material==EERBlockMaterial::Metal && Panel.Strength>1)
                {
                    // All five panels of a container share its construction id.
                    const uint32 Paint=(uint32(Map->LayoutConfig.Seed)+uint32(Panel.Id/8))%3;
                    Mesh->SetCustomPrimitiveDataFloat(0, float(Panel.Size.X));
                    Mesh->SetCustomPrimitiveDataFloat(1, float(Panel.Size.Z));
                    Mesh->SetCustomPrimitiveDataFloat(2, float(Paint));
                }
                Mesh->RegisterComponent();
                CellComponentChunks.Add(Mesh, Members[0]);
                for (int32 Chunk : Members) { CellMeshes[Chunk] = Mesh; ChunkGroups[Chunk] = Group; }
                for (int32 Chunk : Members) RebuildCellChunk(Chunk);
            }
    }
    FlushSkinMeshes();
}

void AERBlockRoom::RebuildCellChunk(int32 Index)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ERCell_RebuildChunk);
    const int32 SkinPanelIndex=CellWorld.GetChunks()[Index].Panel;
    if(NeedsClipping(CellWorld.GetPanels()[SkinPanelIndex])){DirtySkinPanels.Add(SkinPanelIndex);return;}
    if (!ChunkGroups.IsValidIndex(Index) || ChunkGroups[Index] == INDEX_NONE) return;
    const double Start = FPlatformTime::Seconds();
    auto& Quads = ChunkFaceCache[Index];
    ERCellMesh::BuildFaces(CellWorld, Index, Quads);
    const double MeshEnd = FPlatformTime::Seconds();
    auto& Boxes = ChunkBoxCache[Index];
    if(!CellWorld.GetPanels()[SkinPanelIndex].bIrregularFracture)ERCellMesh::BuildBoxes(CellWorld, Index, Boxes);
    const double End = FPlatformTime::Seconds();
    RebuildProfile.MeshMs += (MeshEnd - Start) * 1000; RebuildProfile.CollisionMs += (End - MeshEnd) * 1000;
    RebuildProfile.Quads += Quads.Num(); RebuildProfile.Boxes += Boxes.Num();
    ChunkQuads[Index] = Quads.Num(); ChunkBoxes[Index] = Boxes.Num();
    DirtyCellGroups.Add(ChunkGroups[Index]);
}

// A world raycast lying exactly in the plane between two boxes of one body misses both,
// while sweeps hit. Chunk boxes that adjoin with the same cross-section become one box,
// so an intact panel has no internal seam on the chunk grid.
static void MergeAdjoiningBoxes(TArray<FBox>& Boxes)
{
    for (int32 Axis : {0, 2})
    {
        const int32 U = (Axis + 1) % 3, V = (Axis + 2) % 3;
        Boxes.Sort([Axis, U, V](const FBox& A, const FBox& B)
        {
            if (A.Min[U] != B.Min[U]) return A.Min[U] < B.Min[U];
            if (A.Max[U] != B.Max[U]) return A.Max[U] < B.Max[U];
            if (A.Min[V] != B.Min[V]) return A.Min[V] < B.Min[V];
            if (A.Max[V] != B.Max[V]) return A.Max[V] < B.Max[V];
            return A.Min[Axis] < B.Min[Axis];
        });
        int32 Kept = 0;
        for (int32 I = 1; I < Boxes.Num(); ++I)
        {
            FBox& Last = Boxes[Kept]; const FBox& Next = Boxes[I];
            if (Last.Min[U] == Next.Min[U] && Last.Max[U] == Next.Max[U] && Last.Min[V] == Next.Min[V] && Last.Max[V] == Next.Max[V] && Last.Max[Axis] == Next.Min[Axis])
                Last.Max[Axis] = Next.Max[Axis];
            else Boxes[++Kept] = Next;
        }
        if (!Boxes.IsEmpty()) Boxes.SetNum(Kept + 1);
    }
}

// Only collapse a complete rectangular panel. A tile of a larger panel can
// have partially exposed sides when its neighbour changes. Keep the chunk
// caches warm so the first opening needs only the normal dirty updates.
static bool IsSolidRenderPanel(const FERCellWorld& World, const TArray<int32>& Members)
{
    const auto& Panel = World.GetPanels()[World.GetChunks()[Members[0]].Panel];
    if (Members.Num() != Panel.ChunksX * Panel.ChunksZ) return false;
    for (int32 Index : Members)
    {
        const auto& Chunk = World.GetChunks()[Index];
        if (Chunk.AliveCount != Chunk.SX * Panel.Dims.Y * Chunk.SZ) return false;
    }
    return true;
}

void AERBlockRoom::FlushCellGroups()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ERCell_FlushGroups);
    auto Order = DirtyCellGroups.Array(); Order.Sort(); DirtyCellGroups.Reset();
    for (int32 Group : Order)
    {
        const auto& Members = CellGroupChunks[Group];
        auto* Component = CellMeshes[Members[0]].Get();
        if (!Component) continue;
        const double Start = FPlatformTime::Seconds();
        FDynamicMesh3 Mesh;
        Mesh.EnableAttributes();
        auto* Normals = Mesh.Attributes()->PrimaryNormals();
        auto* UVs = Mesh.Attributes()->PrimaryUV();
        const auto& Panel = CellWorld.GetPanels()[CellWorld.GetChunks()[Members[0]].Panel];
        if(Panel.bSolidSkin)Mesh.Attributes()->EnableMaterialID();
        const ERCellMesh::FRenderShell Shell(Panel);
        auto AppendFace = [&](const ERCellMesh::FQuad& Q)
        {
            // Planar UVs in metres on the face plane; the PBR surfaces map by world position.
            // U is mirrored on negative faces so every tangent frame is right-handed:
            // mirrored UVs flip the auto-calculated shading normal of those faces.
            const int32 Axis = FMath::Abs(Q.Normal.X) > .5f ? 0 : FMath::Abs(Q.Normal.Y) > .5f ? 1 : 2;
            const int32 U = (Axis + 1) % 3, V = (Axis + 2) % 3;
            const float Mirror = Q.Normal[Axis] < 0 ? -1.f : 1.f;
            // Overlay elements belong to one parent vertex each: never share them across corners.
            int32 Vertex[4], UV[4], Normal[4];
            const bool Single=Q.Corner[2]==Q.Corner[3];
            for (int32 I = 0; I < (Single ? 3:4); ++I)
            {
                Vertex[I] = Mesh.AppendVertex(Shell.Position(Q.Corner[I]));
                UV[I] = UVs->AppendElement(FVector2f(Mirror * Q.Corner[I][U], Q.Corner[I][V]) / 100);
                Normal[I] = Normals->AppendElement(Q.Normal);
            }
            const int32 A = Mesh.AppendTriangle(Vertex[0], Vertex[1], Vertex[2]), B = Single ? INDEX_NONE:Mesh.AppendTriangle(Vertex[0], Vertex[2], Vertex[3]);
            ensure(A >= 0 && (Single || B >= 0));
            if(Panel.bSolidSkin && Q.Corner[0][Axis]>0 && Q.Corner[0][Axis]<Shell.Extent[Axis])
            {
                if(A>=0)Mesh.Attributes()->GetMaterialID()->SetValue(A,1);
                if(B>=0)Mesh.Attributes()->GetMaterialID()->SetValue(B,1);
            }
            if (A >= 0) { Normals->SetTriangle(A, FIndex3i(Normal[0], Normal[1], Normal[2])); UVs->SetTriangle(A, FIndex3i(UV[0], UV[1], UV[2])); }
            if (B >= 0) { Normals->SetTriangle(B, FIndex3i(Normal[0], Normal[2], Normal[3])); UVs->SetTriangle(B, FIndex3i(UV[0], UV[2], UV[3])); }
        };
        const bool Solid=IsSolidRenderPanel(CellWorld, Members);
        if (Solid)
        {
            const FVector3f Size=Shell.Extent;
            for (int32 Axis = 0; Axis < 3; ++Axis)
            {
                const int32 U = (Axis + 1) % 3, V = (Axis + 2) % 3;
                for (int32 Sign : {-1, 1})
                {
                    ERCellMesh::FQuad Face;
                    Face.Normal = FVector3f::ZeroVector;
                    Face.Normal[Axis] = Sign;
                    for (auto& Corner : Face.Corner)
                    {
                        Corner = FVector3f::ZeroVector;
                        if (Sign > 0) Corner[Axis] = Size[Axis];
                    }
                    Face.Corner[1][U] = Face.Corner[2][U] = Size[U];
                    Face.Corner[3][V] = Face.Corner[2][V] = Size[V];
                    if (Sign > 0) Swap(Face.Corner[1], Face.Corner[3]);
                    AppendFace(Face);
                }
            }
        }
        else
        {
            for (int32 Chunk : Members)
                for (const auto& Face : ChunkFaceCache[Chunk]) AppendFace(Face);
        }
        const bool Empty=Mesh.TriangleCount()==0;
        Component->SetMesh(MoveTemp(Mesh));
        if(Panel.bIrregularFracture)
        {
            const double MeshEnd=FPlatformTime::Seconds();
            CellGroupBoxes[Group]=Empty ? 0:1;
            // A sweep entirely inside a thick wall cannot hit its outer triangles.
            // Keep the exact volume until the first opening needs the displaced surface.
            if(Solid)
            {
                Component->bEnableComplexCollision=false;
                Component->CollisionType=CTF_UseSimpleAsComplex;
                FKAggregateGeom Shapes;
                Shapes.BoxElems.Emplace_GetRef(Panel.Size.X,Panel.Size.Y,Panel.Size.Z).Center=Panel.Size*.5;
                Component->SetSimpleCollisionShapes(Shapes,true);
            }
            else
            {
                if(!Component->bEnableComplexCollision)
                {
                    Component->SetSimpleCollisionShapes(FKAggregateGeom(),false);
                    Component->SetComplexAsSimpleCollisionEnabled(true,false);
                }
                Component->GetBodySetup()->bDoubleSidedGeometry=true;
                Component->UpdateCollision(false);
            }
            if(Empty)Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            RebuildProfile.MeshMs+=(MeshEnd-Start)*1000;
            RebuildProfile.CollisionMs+=(FPlatformTime::Seconds()-MeshEnd)*1000;
            ++RebuildProfile.Groups;
            continue;
        }
        const double MeshEnd = FPlatformTime::Seconds();
        FKAggregateGeom Geometry;
        TArray<FBox> GroupBoxes;
        for (int32 Chunk : Members) GroupBoxes.Append(ChunkBoxCache[Chunk]);
        MergeAdjoiningBoxes(GroupBoxes);
        for (const FBox& Box : GroupBoxes)
        {
            FVector Size = Box.GetSize();
            for (int32 Axis = 0; Axis < 3; ++Axis) Size[Axis] = FMath::Max(Size[Axis], double(CellSettings.MinCollisionThickness));
            FKBoxElem& Element = Geometry.BoxElems.Emplace_GetRef(Size.X, Size.Y, Size.Z);
            Element.Center = Box.GetCenter();
        }
        CellGroupBoxes[Group] = Geometry.BoxElems.Num();
        Component->SetSimpleCollisionShapes(Geometry, true);
        if (CellGroupBoxes[Group] == 0) Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        const double End = FPlatformTime::Seconds();
        RebuildProfile.MeshMs += (MeshEnd - Start) * 1000; RebuildProfile.CollisionMs += (End - MeshEnd) * 1000;
        ++RebuildProfile.Groups;
    }
}

void AERBlockRoom::DisableEmptyCellCollision()
{
    // Empty groups keep no query collision.
    for (int32 Group = 0; Group < CellGroupChunks.Num(); ++Group)
        if (CellGroupBoxes[Group] == 0) if (auto* Mesh = CellMeshes[CellGroupChunks[Group][0]].Get()) Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AERBlockRoom::FlushSkinMeshes()
{
    RefreshMapLamps();
    FlushCellGroups();
    auto Order=DirtySkinPanels.Array();Order.Sort();DirtySkinPanels.Reset();
    for(int32 SkinPanelIndex:Order)
    {
        const auto& P=CellWorld.GetPanels()[SkinPanelIndex];auto* Mesh=SkinMeshes.FindRef(SkinPanelIndex).Get();
        if(!Mesh)
        {
            Mesh=NewObject<UERMapMeshComponent>(this,*FString::Printf(TEXT("Cells_Skin_P%d"),P.Id));AddInstanceComponent(Mesh);
            Mesh->SetMobility(EComponentMobility::Movable);Mesh->SetNetAddressable();Mesh->SetupAttachment(RootComponent);Mesh->SetRelativeTransform(P.Transform);
            Mesh->SetDeferredCollisionUpdatesEnabled(true,false);Mesh->SetMeshDrawPath(EDynamicMeshDrawPath::StaticDraw);Mesh->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
            Mesh->bEnableComplexCollision=true;Mesh->CollisionType=CTF_UseComplexAsSimple;Mesh->SetCollisionProfileName(TEXT("BlockAll"));Mesh->SetCanEverAffectNavigation(false);
            TagStructure(Mesh,P);
            Mesh->SetMaterial(0,P.Surface ? P.Surface:MaterialCatalog->Find(P.Material)->Surface.Get());Mesh->SetMaterial(1,P.InteriorSurface ? P.InteriorSurface:MaterialCatalog->Find(P.Material)->Surface.Get());
            Mesh->RegisterComponent();SkinMeshes.Add(SkinPanelIndex,Mesh);SkinComponentPanels.Add(Mesh,SkinPanelIndex);
        }
        const double Start=FPlatformTime::Seconds();FDynamicMesh3 Geometry;
        ERMeshCells::BuildCached(CellWorld,SkinPanelIndex,Geometry,SkinClipCaches.FindOrAdd(SkinPanelIndex));
        const int32 Triangles=Geometry.TriangleCount();const bool Empty=Triangles==0;
        RebuildProfile.Quads+=FMath::DivideAndRoundUp(Triangles,2);
        Mesh->SetMesh(MoveTemp(Geometry));const double Built=FPlatformTime::Seconds();
        Mesh->GetBodySetup()->bDoubleSidedGeometry=true;
        Mesh->UpdateCollision(false);
        Mesh->SetCollisionEnabled(Empty || (!HasAuthority() && !bMapReady) ? ECollisionEnabled::NoCollision:ECollisionEnabled::QueryAndPhysics);
        RebuildProfile.MeshMs+=(Built-Start)*1000;RebuildProfile.CollisionMs+=(FPlatformTime::Seconds()-Built)*1000;++RebuildProfile.Groups;
    }
}

bool AERBlockRoom::ResolveCell(const FHitResult& Hit, FERCellId& Id) const
{
    if (Hit.GetActor() != this) return false;
    const int32* Chunk = CellComponentChunks.Find(Hit.GetComponent());
    const int32* Skin=SkinComponentPanels.Find(Hit.GetComponent());
    if ((!Chunk || !CellWorld.GetChunks().IsValidIndex(*Chunk)) && !Skin) return false;
    const FTransform& Actor = GetActorTransform();
    if(Chunk)
    {
        const int32 PanelIndex=CellWorld.GetChunks()[*Chunk].Panel;
        const auto& Panel=CellWorld.GetPanels()[PanelIndex];
        if(Panel.bIrregularFracture)
        {
            // Map the contacted triangle back to its undeformed grid face. The
            // displacement is less than half a cell, so every corner is unambiguous.
            const FVector Local=Panel.Transform.InverseTransformPosition(Actor.InverseTransformPosition(Hit.ImpactPoint));
            const auto GridPoint=[&](FVector Point)
            {
                for(int32 Axis=0;Axis<3;++Axis)
                    Point[Axis]=FMath::RoundToDouble(Point[Axis]/Panel.Cell[Axis])*Panel.Cell[Axis];
                return Point;
            };
            for(const int32 Member:CellGroupChunks[ChunkGroups[*Chunk]])
                for(const auto& Face:ChunkFaceCache[Member])
                    for(int32 T=1;T<=2;++T)
                    {
                        const FVector A(Face.Corner[0]),B(Face.Corner[T]),C(Face.Corner[T+1]);
                        const FVector Closest=FMath::ClosestPointOnTriangleToPoint(Local,A,B,C);
                        if(FVector::DistSquared(Closest,Local)>.01)continue;
                        const FVector Weights=FMath::ComputeBaryCentric2D(Closest,A,B,C);
                        const FVector U=GridPoint(A),V=GridPoint(B),W=GridPoint(C);
                        const FVector Point=U*Weights.X+V*Weights.Y+W*Weights.Z;
                        const FVector Normal=((W-U)^(V-U)).GetSafeNormal();
                        return CellWorld.LocateCell(PanelIndex,Panel.Transform.TransformPosition(Point),
                            Panel.Transform.TransformVectorNoScale(Normal),Id);
                    }
        }
    }
    return CellWorld.LocateCell(Skin ? *Skin:CellWorld.GetChunks()[*Chunk].Panel, Actor.InverseTransformPosition(Hit.ImpactPoint),
        Actor.InverseTransformVectorNoScale(Hit.ImpactNormal), Id);
}

bool AERBlockRoom::ApplyHitDamage(const FHitResult& Hit, float Amount)
{
    FERCellId Id;
    if (!ResolveCell(Hit, Id)) return false;
    TMap<FERCellId, float> Damage; Damage.Add(Id, Amount);
    return ApplyCellBatch(Damage).Damaged > 0;
}

FTransform AERBlockRoom::GetCellTransform(const FERCellId& Id) const
{
    if (!CellWorld.IsValid(Id)) return FTransform::Identity;
    const auto& P = CellWorld.GetPanels()[Id.Panel];
    const FBox Box = CellWorld.GetCellBox(Id);
    return FTransform(P.Transform.GetRotation(), P.Transform.TransformPosition(Box.GetCenter()), Box.GetSize() / 100) * GetActorTransform();
}

FString AERBlockRoom::DescribeCell(const FERCellId& Id) const
{
    if (!CellWorld.IsValid(Id)) return TEXT("none");
    const auto& P = CellWorld.GetPanels()[Id.Panel];
    return FString::Printf(TEXT("P%d:%d,%d,%d HP=%.1f material=%d"), P.Id, Id.X, Id.Y, Id.Z, CellWorld.GetHealth(Id), int32(P.Material));
}

FERBlockBatchResult AERBlockRoom::ApplyCellBatch(const TMap<FERCellId, float>& Damage)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ERCell_ApplyBatch);
    FERBlockBatchResult Result;
    if (!CanMutateBlocks() || Damage.IsEmpty()) return Result;
    const double Start = FPlatformTime::Seconds();
    RebuildProfile = {}; UpdateProfile = {};
    const auto Batch = CellWorld.ApplyDamage(Damage);
    UpdateProfile.LogicalMs = (FPlatformTime::Seconds() - Start) * 1000;
    CommitCellMeshes(Batch.DirtyChunks);
    UpdateProfile.MeshMs = RebuildProfile.MeshMs; UpdateProfile.CollisionMs = RebuildProfile.CollisionMs;
    UpdateProfile.Quads = RebuildProfile.Quads; UpdateProfile.Boxes = RebuildProfile.Boxes; UpdateProfile.Groups = RebuildProfile.Groups;
    Result.Damaged = Batch.Damaged; Result.Destroyed = Batch.Destroyed; Result.GroupsRebuilt = Batch.DirtyChunks.Num();
    LastGroupsRebuilt = Result.GroupsRebuilt;
    if (Batch.Damaged > 0) LastHit = DescribeCell(Batch.Last);
    PublishCellChanges(Batch.ChangedChunks);
    EmitGlassBreaks(Batch.BrokenGlassPanes);
    LastUpdateMs = float((FPlatformTime::Seconds() - Start) * 1000); UpdateProfile.TotalMs = LastUpdateMs;
    if (Batch.Destroyed > 0) { ++DamageRevision; RequestSupportCheck(); }
    return Result;
}

AERBlockRoom::FERCellShotStep AERBlockRoom::ShootCells(const FHitResult& Hit, const FVector& Cursor, const FVector& Ray, double Range,
    float& RemainingDamage, int32 RunsLeft, bool bSpawnMaterialImpact)
{
    FERCellShotStep Step; Step.Exit = Hit.ImpactPoint;
    FERCellId First;
    if (!ResolveCell(Hit, First) || !FMath::IsFinite(RemainingDamage) || RemainingDamage <= 0) return Step;
    const int32 Panel = First.Panel;
    const auto& P = CellWorld.GetPanels()[Panel];
    const FTransform& Actor = GetActorTransform();
    const double Scale = Actor.GetScale3D().GetAbs().GetMin();
    // Never restart behind the cursor: cells already crossed are not hit twice.
    FVector Start = Hit.ImpactPoint - Ray * .05;
    if (FVector::DotProduct(Start - Cursor, Ray) < 0) Start = Cursor;
    const double Length = FMath::Min(Range - FVector::DotProduct(Start - Cursor, Ray), 5000.);
    if (Length <= 0 || Scale < .0001) return Step;
    TMap<FERCellId, float> Damage;
    bool bInside = false, bStopped = false;
    double ExitT = 0;
    CellWorld.Traverse(Panel, Actor.InverseTransformPosition(Start), Actor.InverseTransformPosition(Start + Ray * Length), [&](const FIntVector& C, double T0, double T1)
    {
        ExitT = T1;
        if (!CellWorld.IsAlive(Panel, C.X, C.Y, C.Z))
        {
            // A house bounds an entire room. Re-enter the world trace as soon
            // as the ray leaves this material run, so an interior pawn/object
            // is considered before another facade of the same house.
            if(bInside && !P.Skin.IsEmpty()){ExitT=T0;return false;}
            bInside=false;return true;
        }
        const bool bEnter = !bInside;
        if (bEnter && Step.Runs >= RunsLeft) { Step.bLimited = bStopped = true; ExitT = T0; return false; }
        if (bEnter) { bInside = true; ++Step.Runs; }
        // Snapshot HP includes prior damage and reinforcement. Never charge full HP again.
        if (P.bIndestructible) { bStopped = true; ExitT = T0; return false; }
        const FERCellId Id{Panel, C.X, C.Y, C.Z};
        const float Absorbed = FMath::Min(RemainingDamage, CellWorld.GetHealth(Id));
        Damage.Add(Id, Absorbed); ++Step.Cells;
        RemainingDamage = FMath::Max(0.f, RemainingDamage - Absorbed);
        if (RemainingDamage <= 0) { bStopped = true; ExitT = (T0 + T1) * .5; return false; }
        return true;
    });
    ApplyCellBatch(Damage);
    if (bSpawnMaterialImpact) SpawnCellImpact(P.Material, Hit.ImpactPoint, Hit.ImpactNormal);
    Step.bStop = bStopped;
    Step.Exit = Start + Ray * (Length * ExitT);
    if (!bStopped)
    {
        // Thin sheets have thicker collision boxes than cells: resume past them.
        const double Inflate = FMath::Max(0., (CellSettings.MinCollisionThickness - P.Size.Y) * .5) * Scale;
        const FVector Depth = Actor.TransformVectorNoScale(P.Transform.GetRotation().GetAxisY());
        Step.Exit += Ray * FMath::Min(10., .1 + Inflate / FMath::Max(.2, FMath::Abs(FVector::DotProduct(Ray, Depth))));
        if (FVector::DotProduct(Step.Exit - Hit.ImpactPoint, Ray) < .5) Step.Exit = Hit.ImpactPoint + Ray * .5;
    }
    return Step;
}

void AERBlockRoom::CollectCellExplosion(const FVector& Origin, const FERBlockExplosionProfile& Profile, const FCollisionQueryParams& Query,
    TMap<FERCellId, float>& Out, FERBlockBatchResult& Result, const FSphere& GlassBlast) const
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ERCell_CollectExplosion);
    const FTransform& Actor = GetActorTransform();
    const double Scale = Actor.GetScale3D().GetAbs().GetMin();
    if (!MaterialCatalog || Scale < .0001) return;
    const double QueryStart = FPlatformTime::Seconds();
    const FVector Local = Actor.InverseTransformPosition(Origin);
    const double Radius = Profile.OuterRadius / Scale;
    const auto& Panels = CellWorld.GetPanels();
    const auto& Chunks = CellWorld.GetChunks();
    if (GlassBlast.W > 0)
    {
        const FVector GlassOrigin = Actor.InverseTransformPosition(GlassBlast.Center);
        const FSphere LocalBlast(GlassOrigin, GlassBlast.W / Scale);
        for (int32 I = 0; I < Panels.Num(); ++I)
        {
            const auto& P = Panels[I];
            const FERCellId Pane{I, 0, 0, 0};
            if (!P.bPane || P.Material != EERBlockMaterial::Glass || P.bIndestructible ||
                !FMath::SphereAABBIntersection(LocalBlast, P.Bounds) || !CellWorld.IsAlive(Pane)) continue;

            const FTransform PaneToWorld = P.Transform * Actor;
            const FVector PaneOrigin = PaneToWorld.InverseTransformPosition(GlassBlast.Center);
            const FVector Closest = CellWorld.GetCellBox(Pane).GetClosestPointTo(PaneOrigin);
            if (FVector::DistSquared(PaneToWorld.TransformPosition(Closest), GlassBlast.Center) <= FMath::Square(GlassBlast.W))
            {
                ++Result.Candidates;
                Out.Add(Pane, TNumericLimits<float>::Max());
            }
        }
    }
    if (!Profile.IsValid() || Profile.BaseDamage <= 0) return;
    // Transmission is per reference length of intact material, applied per cm crossed.
    const double Reference = FMath::Max(1.f, MaterialCatalog->CellCalibration.TransmissionReferenceCm);
    double LogPerCm[7]; float Multiplier[7];
    for (int32 I = 0; I < 7; ++I)
    {
        const auto* M = MaterialCatalog->Find(EERBlockMaterial(I));
        LogPerCm[I] = M->ExplosionTransmission > 0 ? FMath::Loge(double(M->ExplosionTransmission)) / Reference : -1.e30;
        Multiplier[I] = M->ExplosionDamageScale;
    }
    TArray<int32> NearPanels, NearChunks;
    for (int32 I = 0; I < Panels.Num(); ++I)
        if (FMath::SphereAABBIntersection(FSphere(Local, Radius), Panels[I].Bounds)) NearPanels.Add(I);
    for (int32 PanelIndex : NearPanels)
        for (int32 I = 0; I < Panels[PanelIndex].ChunksX * Panels[PanelIndex].ChunksZ; ++I)
        {
            const int32 C = Panels[PanelIndex].FirstChunk + I;
            if (Chunks[C].AliveCount > 0 && FMath::SphereAABBIntersection(FSphere(Local, Radius), Chunks[C].Bounds)) NearChunks.Add(C);
        }
    Result.QueryMs += (FPlatformTime::Seconds() - QueryStart) * 1000;
    const double ExposureStart = FPlatformTime::Seconds();
    const double MinLogExposure = FMath::Loge(1.e-6);
    for (int32 ChunkIndex : NearChunks)
    {
        const auto& C = Chunks[ChunkIndex];
        const auto& P = Panels[C.Panel];
        // Non-destructible occlusion: nine samples on the chunk, not one trace per cell.
        const FVector Center = C.Bounds.GetCenter(), Extent = C.Bounds.GetExtent() * .8;
        int32 Clear = 0;
        for (int32 S = 0; S < 9; ++S)
        {
            const FVector Sample = S == 0 ? Center : Center + Extent * FVector(S & 1 ? 1 : -1, S & 2 ? 1 : -1, S & 4 ? 1 : -1);
            ++Result.CoverTraces;
            if (!GetWorld()->LineTraceTestByObjectType(Origin, Actor.TransformPosition(Sample), FCollisionObjectQueryParams(ECC_WorldStatic), Query)) ++Clear;
        }
        const FVector PanelOrigin = P.Transform.InverseTransformPosition(Local);
        for (int32 Z = 0; Z < C.SZ; ++Z)
            for (int32 Y = 0; Y < P.Dims.Y; ++Y)
                for (int32 X = 0; X < C.SX; ++X)
                {
                    const int32 Bit = FERCellWorld::CellIndex(C, X, Y, Z);
                    if (!((C.Alive[Bit >> 6] >> (Bit & 63)) & 1)) continue;
                    const FERCellId Id{C.Panel, C.X0 + X, Y, C.Z0 + Z};
                    const FVector WorldCenter = Actor.TransformPosition(CellWorld.GetCellCenter(Id));
                    if(!Profile.SectorForward.IsZero())
                    {
                        const FVector Offset=FVector::VectorPlaneProject(WorldCenter-Origin,Profile.SectorUp);
                        if(!Offset.IsNearlyZero() &&
                            (Offset.GetSafeNormal()|Profile.SectorForward)<Profile.SectorMinDot)continue;
                    }
                    const double Distance = FVector::Distance(WorldCenter, Origin);
                    if (Distance >= Profile.OuterRadius || P.bIndestructible ||
                        (GlassBlast.W > 0 && P.bPane && P.Material == EERBlockMaterial::Glass)) continue;
                    ++Result.Candidates;
                    if (Clear == 0) { ++Result.Occluded; continue; }
                    // Sample the face toward the origin, slightly inside this cell.
                    const FBox Box = CellWorld.GetCellBox(Id);
                    FVector Face;
                    for (int32 A = 0; A < 3; ++A)
                    {
                        const double Inset = (Box.Max[A] - Box.Min[A]) * .05;
                        Face[A] = FMath::Clamp(PanelOrigin[A], Box.Min[A] + Inset, Box.Max[A] - Inset);
                    }
                    const FVector Target = P.Transform.TransformPosition(Face);
                    const double Segment = FVector::Distance(Local, Target);
                    double LogExposure = 0, Crossed = 0;
                    bool bBlocked = false;
                    for (int32 Other : NearPanels)
                    {
                        if (!FMath::LineBoxIntersection(Panels[Other].Bounds, Local, Target, Target - Local)) continue;
                        const auto& OP = Panels[Other];
                        CellWorld.Traverse(Other, Local, Target, [&](const FIntVector& Cell, double T0, double T1)
                        {
                            if ((Other == Id.Panel && Cell == FIntVector(Id.X, Id.Y, Id.Z)) || !CellWorld.IsAlive(Other, Cell.X, Cell.Y, Cell.Z)) return true;
                            if (OP.bIndestructible) { bBlocked = true; return false; }
                            // Intact cells of the pre-event snapshot attenuate by path length.
                            const double Cm = (T1 - T0) * Segment * Scale;
                            Crossed += Cm; LogExposure += LogPerCm[uint8(OP.Material)] * Cm * OP.Strength;
                            if (Crossed > Profile.MaxShieldingCm || LogExposure < MinLogExposure) { bBlocked = true; return false; }
                            return true;
                        });
                        if (bBlocked) break;
                    }
                    if (bBlocked) { ++Result.Occluded; continue; }
                    const double Exposure = Clear / 9. * FMath::Exp(LogExposure);
                    if (Exposure < 1) ++Result.Attenuated;
                    const double FractureDistance = ERBlockCombat::ExplosionFractureDistance(Profile, Origin, WorldCenter);
                    const double CellDamage = ERBlockCombat::ExplosionCellDamage(Profile, FractureDistance, Multiplier[uint8(P.Material)], Exposure);
                    if (CellDamage > 0) Out.FindOrAdd(Id) += float(FMath::Min(double(TNumericLimits<float>::Max()), CellDamage));
                }
    }
    Result.ExposureMs += (FPlatformTime::Seconds() - ExposureStart) * 1000;
}

void AERBlockRoom::GetCellComponents(TArray<UPrimitiveComponent*>& Out) const
{
    for (const auto& Chunks : CellGroupChunks) if (auto* Mesh = CellMeshes[Chunks[0]].Get()) Out.Add(Mesh);
    for(const auto& Pair:SkinMeshes)if(Pair.Value)Out.Add(Pair.Value);
}

bool AERBlockRoom::ValidateCells() const
{
    const auto& Chunks = CellWorld.GetChunks();
    if (CellMeshes.Num() != Chunks.Num()) return false;
    TArray<ERCellMesh::FQuad> Quads; TArray<FBox> Boxes;TSet<int32> CheckedSkins;int32 Ordinary=0;
    if(SkinMeshes.Num()!=SkinComponentPanels.Num())return false;
    for (int32 I = 0; I < Chunks.Num(); ++I)
    {
        const auto& P=CellWorld.GetPanels()[Chunks[I].Panel];
        if(NeedsClipping(P))
        {
            const auto* Found=SkinMeshes.Find(Chunks[I].Panel);if(!Found || !*Found || CellMeshes[I])return false;
            const auto* Skin=Found->Get();const auto* SkinPanelIndex=SkinComponentPanels.Find(Skin);
            if(!Skin->IsRegistered() || !SkinPanelIndex || *SkinPanelIndex!=Chunks[I].Panel || !Skin->GetRelativeTransform().Equals(P.Transform,1.e-3))return false;
            if(!CheckedSkins.Contains(Chunks[I].Panel))
            {
                CheckedSkins.Add(Chunks[I].Panel);int32 Triangles=0;Skin->ProcessMesh([&](const FDynamicMesh3& Mesh){Triangles=Mesh.TriangleCount();});
                bool Intact=true;for(int32 C=P.FirstChunk;C<P.FirstChunk+P.ChunksX*P.ChunksZ;++C)Intact&=Chunks[C].Revision==0;
                if(Intact && Triangles!=P.Skin.Num()/3)return false;
                if(Triangles && Skin->GetCollisionEnabled()!=ECollisionEnabled::NoCollision && !Skin->GetBodyInstance()->IsValidBodyInstance())return false;
            }
            continue;
        }
        ++Ordinary;const auto* Mesh = CellMeshes[I].Get();
        if (!ChunkGroups.IsValidIndex(I) || !CellGroupChunks.IsValidIndex(ChunkGroups[I])) return false;
        const auto& Members = CellGroupChunks[ChunkGroups[I]];
        const int32* Index = CellComponentChunks.Find(Mesh);
        if (!Mesh || !Mesh->IsRegistered() || !Index || *Index != Members[0] || CellMeshes[Members[0]] != Mesh || !Members.Contains(I)) return false;
        if (!Mesh->GetRelativeTransform().Equals(CellWorld.GetPanels()[Chunks[I].Panel].Transform, 1.e-3)) return false;
        ERCellMesh::BuildFaces(CellWorld, I, Quads);
        Boxes.Reset();
        if(!P.bIrregularFracture)ERCellMesh::BuildBoxes(CellWorld, I, Boxes);
        if (Quads.Num() != ChunkQuads[I] || Boxes.Num() != ChunkBoxes[I]) return false;
    }
    int32 Grouped = 0;
    for (int32 Group = 0; Group < CellGroupChunks.Num(); ++Group)
    {
        const auto* Mesh = CellMeshes[CellGroupChunks[Group][0]].Get();
        int32 Expected = 0, ExpectedBoxes = 0, Triangles = 0;
        for (int32 Chunk : CellGroupChunks[Group]) { Expected += ChunkQuads[Chunk]; ExpectedBoxes += ChunkBoxes[Chunk]; ++Grouped; }
        Mesh->ProcessMesh([&Triangles](const FDynamicMesh3& M) { Triangles = M.TriangleCount(); });
        if (IsSolidRenderPanel(CellWorld, CellGroupChunks[Group])) Expected = 6;
        // The body holds the chunk boxes after merging across chunk borders.
        const int32 Merged = CellGroupBoxes[Group];
        if(CellWorld.GetPanels()[Chunks[CellGroupChunks[Group][0]].Panel].bIrregularFracture)
        {
            if(Triangles!=2*Expected || (Merged==0)!=(Triangles==0))return false;
            if(Triangles && Mesh->GetCollisionEnabled()!=ECollisionEnabled::NoCollision &&
                !Mesh->GetBodyInstance()->IsValidBodyInstance())return false;
            continue;
        }
        if (Triangles != 2 * Expected || Mesh->GetSimpleCollisionShapes().BoxElems.Num() != Merged || Merged > ExpectedBoxes || (Merged == 0) != (ExpectedBoxes == 0)) return false;
        if (ExpectedBoxes && Mesh->GetCollisionEnabled() != ECollisionEnabled::NoCollision && !Mesh->GetBodyInstance()->IsValidBodyInstance()) return false;
    }
    return Ordinary==Grouped && CellGroupChunks.Num()==CellComponentChunks.Num() && CheckedSkins.Num()==SkinMeshes.Num();
}

void AERBlockRoom::EmitGlassBreaks(const TArray<FERCellId>& Panes)
{
    if (Panes.IsEmpty()) return;

    TArray<FVector_NetQuantize> Positions;
    Positions.Reserve(Panes.Num());
    TSet<int32> PlayedPanels;
    for (const FERCellId& Pane : Panes)
        if(!PlayedPanels.Contains(Pane.Panel))
        {
            PlayedPanels.Add(Pane.Panel);
            Positions.Add(GetActorTransform().TransformPosition(CellWorld.GetCellCenter(Pane)));
        }

    if (GetNetMode() == NM_Standalone) MulticastGlassBreak_Implementation(Network.Epoch, Positions);
    else MulticastGlassBreak(Network.Epoch, Positions);
}

void AERBlockRoom::MulticastGlassBreak_Implementation(uint32 Epoch, const TArray<FVector_NetQuantize>& Positions)
{
    if (GetNetMode() == NM_DedicatedServer || Epoch != Network.Epoch || !IsMapReady() ||
        GlassBreakSounds.IsEmpty() || !GlassBreakAttenuation) return;

    static FRandomStream GlassAudioRandom(static_cast<int32>(GetTypeHash(FGuid::NewGuid())));
    for (const FVector_NetQuantize& Position : Positions)
    {
        const int32 Index = GlassAudioRandom.RandRange(0, GlassBreakSounds.Num() - 1);
        UGameplayStatics::PlaySoundAtLocation(this, GlassBreakSounds[Index], Position, 1.f, 1.f, 0.f, GlassBreakAttenuation);
    }
}

void AERBlockRoom::SpawnCellImpact(EERBlockMaterial Material, const FVector& Position, const FVector& Normal)
{
    if (HasAuthority() && GetNetMode() != NM_Standalone && !bInCosmeticMulticast)
    { MulticastCellImpact(Network.Epoch, uint8(Material), Position, Normal); return; }
    if (const auto* Profile = MaterialCatalog ? MaterialCatalog->Find(Material) : nullptr) SpawnMaterialImpact(*Profile, true, Position, Normal);
}
void AERBlockRoom::MulticastCellImpact_Implementation(uint32 Epoch, uint8 Material, FVector Position, FVector Normal)
{
    if (GetNetMode() == NM_DedicatedServer || Epoch != Network.Epoch || !IsMapReady() || Material > uint8(EERBlockMaterial::Glass)) return;
    bInCosmeticMulticast = true; SpawnCellImpact(EERBlockMaterial(Material), Position, Normal); bInCosmeticMulticast = false;
}

void AERBlockRoom::PublishCellGeneration()
{
    ClearCellRecoveries();
    for (auto& S : AuthorityShards) if (S.IsValid()) S->Destroy();
    AuthorityShards.Empty();
    const uint32 Epoch = Network.Epoch + 1;
    Network = {}; Network.Epoch = Epoch ? Epoch : 1; Network.Protocol = ERCellProtocol::Version; Network.Cells = true; Network.CellSettings = CellSettings;
    Network.Rules=MaterialRules; Network.Blocks = Config; Network.BlockCount = int32(CellWorld.GetCellCount()); Network.LayoutDigest = GetLayoutDigest(); Network.Sequence = 1;
    if (auto* Map = Cast<AERProceduralMap>(this)) { Network.Procedural = true; Network.Layout = Map->LayoutConfig; Network.Ceilings = Map->bCeilings; }
    // Untouched chunks never travel: shards start empty and only carry modified masks.
    const int32 Count = FMath::DivideAndRoundUp(CellWorld.GetChunks().Num(), AERCellNetShard::Capacity);
    Network.PageVersions.Init(1, Count); AuthorityShards.SetNum(Count);
    for (int32 Index = 0; Index < Count; ++Index)
    {
        auto* S = GetWorld()->SpawnActor<AERCellNetShard>(); check(S);
        S->Room = this; S->Header.Epoch = Network.Epoch; S->Header.Index = Index; S->Header.Version = 1;
        AuthorityShards[Index] = S; S->ForceNetUpdate();
    }
    ForceNetUpdate();
    for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It) if (auto* PC = Cast<AERPlayerController>(It->Get())) PC->HoldForBlockMap(this, true);
    UE_LOG(LogTemp, Display, TEXT("ER_BLOCK_NET_GENERATION epoch=%u cells=%d shards=%d layout=%u"), Network.Epoch, Network.BlockCount, Count, Network.LayoutDigest);
}

void AERBlockRoom::PublishCellChanges(const TArray<int32>& Changed)
{
    if (!CanMutateBlocks() || GetNetMode() == NM_Standalone || Network.Epoch == 0 || !Network.Cells || Changed.IsEmpty()) return;
    TSet<int32> Dirty;
    for (int32 Chunk : Changed)
    {
        const int32 Index = Chunk / AERCellNetShard::Capacity;
        auto* S = AuthorityShards.IsValidIndex(Index) ? AuthorityShards[Index].Get() : nullptr;
        if (!S) continue;
        TArray<uint8> Mask; CellWorld.EncodeChunk(Chunk, Mask);
        if (S->SetChunk(Chunk, CellWorld.GetChunks()[Chunk].Revision, MoveTemp(Mask),false)) Dirty.Add(Index);
    }
    for (int32 Index : Dirty)
    {
        auto* S = AuthorityShards[Index].Get();
        S->FinalizePayload();
        ++S->Header.Version; Network.PageVersions[Index] = S->Header.Version; S->ForceNetUpdate();
    }
    if (!Dirty.IsEmpty()) { ++Network.Sequence; ForceNetUpdate(); }
}

bool AERBlockRoom::OnRepCellDescriptor()
{
    auto* Map = Cast<AERProceduralMap>(this);
    const auto* Template=Network.Procedural ? Network.Layout.TemplateAsset.Get():nullptr;
    const bool Architecture=Template && Template->Archetype==EERMapArchetype::MiddleEasternAlleys && Template->Town.DestructibleArchitecture;
    // Village's imported structures use the same bounded skin storage as the
    // alley architecture. Multiple storeys can exceed the ordinary 8M limit;
    // the regenerated cell world still validates occupied/storage budgets.
    const bool SkinnedVillage=Template && Template->Archetype==EERMapArchetype::Village && (Template->Village.BridgeStructure || Template->Village.StorageStructure);
    const bool RockyStone=Template && Template->Archetype==EERMapArchetype::Rocky;
    // BuildTownConstruction converts the closed shells and roofs to skinned panels.
    const bool SkinnedTown=Template && Template->Archetype==EERMapArchetype::UrbanTown;
    if (Network.Protocol != ERCellProtocol::Version || !Network.Cells || Network.BlockCount <= 0 || Network.BlockCount > (Architecture || SkinnedVillage || SkinnedTown || RockyStone ? 96000000:8000000) || Network.Procedural != (Map != nullptr))
    { FailCellSynchronization(TEXT("ER_BLOCK_NET_INCOMPATIBLE descriptor")); return false; }
    MaterialRules=Network.Rules; Config = Network.Blocks; CellSettings = Network.CellSettings;
    if (Map) { Map->LayoutConfig = Network.Layout; Map->bCeilings = Network.Ceilings; }
    bApplyingNetwork = true; const bool bBuilt = Regenerate(); bApplyingNetwork = false; SetMapCollision(false);
    if (!bBuilt || CellWorld.GetCellCount() != Network.BlockCount || GetLayoutDigest() != Network.LayoutDigest ||
        Network.PageVersions.Num() != FMath::DivideAndRoundUp(CellWorld.GetChunks().Num(), AERCellNetShard::Capacity))
    { FailCellSynchronization(TEXT("ER_BLOCK_NET_INCOMPATIBLE layout/assets")); return false; }
    BuiltEpoch = Network.Epoch; AppliedSequence = 0;
    AppliedPageVersions.Init(0, Network.PageVersions.Num()); AppliedChunkRevisions.Init(0, CellWorld.GetChunks().Num());
    // Shards can arrive before their descriptor or their Room reference.
    ReceivedShards.Empty();
    for (TActorIterator<AERCellNetShard> S(GetWorld()); S; ++S) if (S->Room == this && S->Header.Epoch == BuiltEpoch)
    {
        if(S->IsRecoveryTransfer())ReceiveCellShard(*S);
        else ReceivedShards.Add(S->Header.Index,*S);
    }
    // Actor channels can deliver the immutable checkpoint before this room's
    // descriptor. Discover it after regeneration just like the live shards.
    for(TActorIterator<AERCellRecoveryManifest> M(GetWorld());M;++M)if(M->Room==this && M->Descriptor.Epoch==BuiltEpoch)ReceiveCellRecovery(*M);
    ++SyncProgressSerial;
    return true;
}

void AERBlockRoom::ReceiveCellShard(AERCellNetShard* Shard)
{
    if (HasAuthority() || !Shard || Shard->Room != this || Shard->Header.Epoch != Network.Epoch || !Network.PageVersions.IsValidIndex(Shard->Header.Index)) return;
    if(Shard->IsRecoveryTransfer())
    {
        const uint32 Id=Shard->GetRecoveryId();
        if(Id==0 || Id<=CompletedRecoveryId)return;
        // Keep at most two generations of recovery pages while their actor
        // channels reorder; the validated layout bounds pages per generation.
        if(RecoveryShards.Num()>=2*Network.PageVersions.Num() && !RecoveryShards.Contains((uint64(Id)<<32)|uint32(Shard->Header.Index)))return;
        RecoveryShards.Add((uint64(Id)<<32)|uint32(Shard->Header.Index),Shard);TryApplyCellRecovery();return;
    }
    ReceivedShards.Add(Shard->Header.Index, Shard); TryApplyCellNetwork();
}

void AERBlockRoom::TryApplyCellNetwork()
{
    if (HasAuthority() || bNetworkError || BuiltEpoch == 0 || BuiltEpoch != Network.Epoch || AppliedSequence >= Network.Sequence) return;
#if !UE_BUILD_SHIPPING
    // Opt-in transport probe: keep the initial baseline, but require the first
    // subsequent state to arrive through the owner-only checkpoint channels.
    // Live shards still accumulate normally and resume after that checkpoint.
    if(AppliedSequence>0 && CompletedRecoveryId==0 && FParse::Param(FCommandLine::Get(),TEXT("ERCellRecoveryProbe")))return;
#endif
    ApplyCellSnapshot(Network,ReceivedShards,false);
}

bool AERBlockRoom::ApplyCellSnapshot(const FERBlockNetworkDescriptor& Descriptor,const TMap<int32,TWeakObjectPtr<AERCellNetShard>>& Pages,bool Recovery,const TArray<FERCellShardHeader>* RecoveryHeaders)
{
    if(Descriptor.Epoch!=BuiltEpoch || Descriptor.Sequence<AppliedSequence || (!Recovery && bNetworkError))return false;
    if(Descriptor.Protocol!=ERCellProtocol::Version || !Descriptor.Cells || Descriptor.BlockCount!=CellWorld.GetCellCount() ||
        Descriptor.PageVersions.Num()!=AppliedPageVersions.Num() || Descriptor.LayoutDigest!=Network.LayoutDigest ||
        (RecoveryHeaders && RecoveryHeaders->Num()!=Descriptor.PageVersions.Num()))
    {FailCellSynchronization(TEXT("ER_BLOCK_NET_INCOMPATIBLE state"));return false;}
    const double Start=FPlatformTime::Seconds();
    int32 Verified=0;
    // The entire manifest must match before logical state or collision changes.
    for (int32 I = 0; I < Descriptor.PageVersions.Num(); ++I)
    {
        if(RecoveryHeaders && (*RecoveryHeaders)[I].ChunkCount==0){++Verified;continue;}
        const auto* Weak = Pages.Find(I); const auto* S = Weak ? Weak->Get() : nullptr;
        if (!S || S->Room!=this || S->Header.Epoch != BuiltEpoch || S->Header.Index!=I || S->Header.Version != Descriptor.PageVersions[I] || !S->IsPayloadCurrent())continue;
        if(RecoveryHeaders && (S->Header.ChunkCount!=(*RecoveryHeaders)[I].ChunkCount || S->Header.PayloadDigest!=(*RecoveryHeaders)[I].PayloadDigest))continue;
        ++Verified;RecordVerifiedPayload(S);
    }
    if(Recovery || !RecoveryManifest.IsValid()){SyncExpectedPages=Descriptor.PageVersions.Num();SyncVerifiedPages=Verified;}
    if(Verified!=Descriptor.PageVersions.Num())return false;
    struct FPendingChunk { int32 Chunk;uint32 Revision;TArray<uint64> Alive; };
    TArray<FPendingChunk> Pending;
    TSet<int32> SeenChunks;
    for (int32 I = 0; I < Descriptor.PageVersions.Num(); ++I)
    {
        if (!Recovery && AppliedPageVersions[I] == Descriptor.PageVersions[I]) continue;
        const auto* S=Pages.FindRef(I).Get();if(!S)continue;
        for (const auto& Item : S->Chunks.Items)
        {
            if (!CellWorld.GetChunks().IsValidIndex(Item.Chunk) || Item.Chunk / AERCellNetShard::Capacity != I || SeenChunks.Contains(Item.Chunk))
            { FailCellSynchronization(TEXT("ER_BLOCK_NET_INCOMPATIBLE state")); return false; }
            SeenChunks.Add(Item.Chunk);
            if (AppliedChunkRevisions[Item.Chunk] == Item.Revision) continue;
            auto& Entry=Pending.AddDefaulted_GetRef();Entry.Chunk=Item.Chunk;Entry.Revision=Item.Revision;
            if (!CellWorld.DecodeChunk(Item.Chunk, Item.Mask, Entry.Alive))
            { FailCellSynchronization(TEXT("ER_BLOCK_NET_INCOMPATIBLE state")); return false; }
            // A same-epoch checkpoint may skip events, but may never resurrect
            // cells removed by an already committed authoritative snapshot.
            const auto& Before=CellWorld.GetChunks()[Item.Chunk].Alive;
            for(int32 Word=0;Word<Entry.Alive.Num();++Word)if(Entry.Alive[Word]&~Before[Word])
            {FailCellSynchronization(TEXT("ER_BLOCK_NET_INCOMPATIBLE state"));return false;}
        }
    }
    TSet<int32> DirtySet;
    for (const auto& Entry : Pending)
    {
        CellWorld.SetChunkAlive(Entry.Chunk,Entry.Alive,DirtySet);
        AppliedChunkRevisions[Entry.Chunk]=Entry.Revision;
    }
    auto Dirty=DirtySet.Array();Dirty.Sort();
    RebuildProfile = {};
    CommitCellMeshes(Dirty);
    AppliedPageVersions=Descriptor.PageVersions;
    AppliedSequence = Descriptor.Sequence;
    if(Recovery)bNetworkError=false;
    if (!bMapReady) { bMapReady = true; SetMapCollision(true); }
    // Empty groups keep no query collision after the gate opens.
    DisableEmptyCellCollision();
    UE_LOG(LogTemp, Verbose, TEXT("ER_BLOCK_NET_APPLIED epoch=%u sequence=%u removed_cells=%lld"), BuiltEpoch, AppliedSequence, CellWorld.GetRemovedCount());
    LastCellApplyAt=FPlatformTime::Seconds();LastCellApplyMs=float((LastCellApplyAt-Start)*1000);++SyncProgressSerial;
    return true;
}
