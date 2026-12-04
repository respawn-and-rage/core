#include "ERAlleyReference.h"
#include "ERProceduralMap.h"
#include "ERMapPlayability.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"

namespace
{
FString RecipePath()
{
    const FString RelativePath = TEXT("References/OfflineAlleys/district.bin");
    if (FPaths::IsProjectFilePathSet())
    {
        const FString ProjectRoot = FPaths::GetPath(FPaths::GetProjectFilePath());
        const FString LocalRecipe = ProjectRoot / TEXT("Saved") / RelativePath;
        if (IFileManager::Get().FileExists(*LocalRecipe)) return LocalRecipe;
    }
    return FPaths::ProjectSavedDir() / RelativePath;
}
constexpr int32 MaterialCount=34;
}

bool ERAlleyReference::Available(){return IFileManager::Get().FileExists(*RecipePath());}

bool ERAlleyReference::Build(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells)
{
    if(!Config.TemplateAsset || Config.TemplateAsset->Archetype!=EERMapArchetype::MiddleEasternAlleys)return false;
    TArray<uint8> Bytes;
    if(!FFileHelper::LoadFileToArray(Bytes,*RecipePath()) || Bytes.Num()<40 || FMemory::Memcmp(Bytes.GetData(),"ERD1",4)!=0)return false;
    FMemoryReader Reader(Bytes);
    Reader.Seek(4);
    int32 Faces,Starts,Points;
    Reader<<Faces<<Starts<<Points;
    if(Faces<1 || Faces>100000 || Starts<4 || Starts>32 || Points<2 || Points>8192 ||
        Bytes.Num()!=40+(int64(Starts)*2+Points)*12+int64(Faces)*64)return false;
    auto Position=[&](){float X,Y,Z;Reader<<X<<Y<<Z;return FVector(X,Y,Z);};
    const FVector CrateMin=Position(),CrateMax=Position();
    if (CrateMin.ContainsNaN() || CrateMax.ContainsNaN() ||
        CrateMin.X >= CrateMax.X || CrateMin.Y >= CrateMax.Y || CrateMin.Z >= CrateMax.Z) return false;
    FERProceduralLayout L;
    for(int32 Team=0;Team<2;++Team)
    {
        auto& Bank=Team ? L.OmegaSpawns:L.AlphaSpawns;
        for(int32 I=0;I<Starts;++I)
        {
            const FVector P=Position()+FVector(0,0,100);
            if(P.ContainsNaN())return false;
            Bank.Emplace(FRotator(0,Team ? 90:-90,0),P);
        }
        FERLayoutSpawnZone Zone;
        Zone.Team=Team;Zone.StartCount=Bank.Num();Zone.Center=Bank[Starts/2-1].GetLocation();
        L.SpawnZones.Add(MoveTemp(Zone));
    }
    TArray<FVector> Patrol;
    for(int32 I=0;I<Points;++I)
    {
        const FVector P=Position()+FVector(0,0,100);
        if(P.ContainsNaN())return false;
        Patrol.Add(P);
    }
    L.SpawnZones[0].ExitRoute={Patrol[0],Patrol[1]};
    L.SpawnZones[1].ExitRoute={Patrol.Last(),Patrol[Points-2]};
    L.RoomAccessRoutes.Add(Patrol);
    for(int32 I=Points-2;I>0;--I){const FVector Waypoint=Patrol[I];Patrol.Add(Waypoint);}
    L.Routes={L.SpawnZones[0].ExitRoute,Patrol,L.SpawnZones[1].ExitRoute};
    L.Spawn=L.AlphaSpawns[0].GetLocation();
    FBox Bounds(ForceInit);
    for(int32 I=0;I<Faces;++I)
    {
        int32 Material;Reader<<Material;
        if(Material<0 || Material>=MaterialCount)return false;
        FERReferenceFace Finish;
        Finish.Material=Material;
        FVector P[3];
        for(int32 J=0;J<3;++J)
        {
            P[J]=Position();float U,V;Reader<<U<<V;
            if(P[J].ContainsNaN() || !FMath::IsFinite(U) || !FMath::IsFinite(V))return false;
            Finish.UV[J]=FVector2f(U,V);Bounds+=P[J];
        }
        L.ReferenceFinish.Add(Finish);
        L.RoomShell.Add({P[0],P[1],P[2],P[2]});
    }
    L.ArenaSize=Bounds.GetSize();
    L.FeatureNames.Add(TEXT("Alleys.Reference"));
    ERProcedural::AddPieceCells(1,EERBlockMaterial::Wood,FBox(CrateMin,CrateMax),true,Cells,L.Panels);
    if(Reader.IsError() || !ERProcedural::ApplyMapTheme(Config,L) || !ERPlayability::InitialSpawnsOccluded(L))return false;
    UE_LOG(LogTemp,Display,TEXT("ER_ALLEYS_REFERENCE triangles=%d starts=%d route=%d"),Faces,Starts,Points);
    Out=MoveTemp(L);return true;
}

void ERAlleyReference::Realize(UDynamicMeshComponent* Component,const FERProceduralLayout& L)
{
    using namespace UE::Geometry;
    FDynamicMesh3 Mesh;Mesh.EnableAttributes();
    auto* Attributes=Mesh.Attributes();Attributes->EnableMaterialID();
    for(int32 I=0;I<L.RoomShell.Num();++I)
    {
        const auto& Face=L.RoomShell[I];const auto& Finish=L.ReferenceFinish[I];
        const FVector3f Normal=FVector3f(FVector::CrossProduct(Face.B-Face.A,Face.C-Face.A).GetSafeNormal());
        const int32 A=Mesh.AppendVertex(Face.A),B=Mesh.AppendVertex(Face.B),C=Mesh.AppendVertex(Face.C);
        const int32 Tri=Mesh.AppendTriangle(A,C,B);
        FIndex3i UV,Normals;
        for(int32 J=0;J<3;++J)
        {
            UV[J]=Attributes->PrimaryUV()->AppendElement(Finish.UV[J]);
            Normals[J]=Attributes->PrimaryNormals()->AppendElement(Normal);
        }
        Attributes->PrimaryUV()->SetTriangle(Tri,FIndex3i(UV.A,UV.C,UV.B));
        Attributes->PrimaryNormals()->SetTriangle(Tri,FIndex3i(Normals.A,Normals.C,Normals.B));
        Attributes->GetMaterialID()->SetValue(Tri,Finish.Material);
    }
    for(int32 I=0;I<MaterialCount;++I)
    {
        auto* Surface=LoadObject<UMaterialInterface>(nullptr,*FString::Printf(TEXT("/Game/LocalAlleysReference/MI_Reference_%d.MI_Reference_%d"),I,I));
        Component->SetMaterial(I,Surface ? Surface:L.GroundSurface);
    }
    Component->SetMesh(MoveTemp(Mesh));Component->UpdateCollision(false);
}
