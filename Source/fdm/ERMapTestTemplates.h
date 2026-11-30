#pragma once

#include "CoreMinimal.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ERMapTemplate.h"
#include "UObject/StrongObjectPtr.h"

inline TArray<FString> ERMapTestTemplates()
{
    FString Filter;
    if(FParse::Value(FCommandLine::Get(),TEXT("ERMapPlanTemplates="),Filter,false))
    {TArray<FString> Ids;Filter.ParseIntoArray(Ids,TEXT(","));return Ids;}
    return {TEXT("CentralBuilding"),TEXT("MiddleEasternAlleys"),TEXT("FireTraining"),TEXT("Village"),TEXT("Town"),TEXT("Rocky"),TEXT("Ruins")};
}

// Tests of what a template builds by itself, its own families, take the recipe with
// UERMapTemplate::PlannedFamily off: the shipped one when its flag is off, else a transient copy
// with it off that lives for the rest of the run.
inline UERMapTemplate* ERFamilyRecipe(UERMapTemplate* Shipped)
{
    if(!Shipped || !Shipped->PlannedFamily)return Shipped;
    static TMap<const UERMapTemplate*,TStrongObjectPtr<UERMapTemplate>> Copies;
    auto& Copy=Copies.FindOrAdd(Shipped);
    if(!Copy.IsValid()){Copy.Reset(DuplicateObject<UERMapTemplate>(Shipped,GetTransientPackage()));Copy->PlannedFamily=false;}
    return Copy.Get();
}
