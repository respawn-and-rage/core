#pragma once

#include "CoreMinimal.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ERMapTemplate.h"

inline TArray<FString> ERMapTestTemplates()
{
    FString Filter;
    if(FParse::Value(FCommandLine::Get(),TEXT("ERMapPlanTemplates="),Filter,false))
    {TArray<FString> Ids;Filter.ParseIntoArray(Ids,TEXT(","));return Ids;}
    return {TEXT("CentralBuilding"),TEXT("MiddleEasternAlleys"),TEXT("FireTraining"),TEXT("Village"),TEXT("Town"),TEXT("Rocky"),TEXT("Ruins"),TEXT("Wall"),TEXT("Twbb"),
        TEXT("City"),TEXT("LittleTown"),TEXT("Ramelle"),TEXT("Turnpike")};
}
