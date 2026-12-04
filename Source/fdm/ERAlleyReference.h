#pragma once
#include "CoreMinimal.h"

class UDynamicMeshComponent;
struct FERProceduralConfig;
struct FERProceduralLayout;
struct FERCellSettings;

namespace ERAlleyReference
{
    bool Available();
    bool Build(const FERProceduralConfig& Config,FERProceduralLayout& Out,const FERCellSettings& Cells);
    void Realize(UDynamicMeshComponent* Component,const FERProceduralLayout& Layout);
}
