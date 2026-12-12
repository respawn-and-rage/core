#include "ERMapCatalog.h"
#include "ERServerSettings.h"

namespace ERMaps
{
TConstArrayView<FERMapCatalogEntry> All()
{
    static const FERMapCatalogEntry Entries[]={
        {TEXT("central_building"),TEXT("Central Building"),TEXT("/Game/EclipseRecoil/Maps/L_CentralBuilding"),true,true},
        {TEXT("depot"),TEXT("Depot · Reference"),TEXT("/Game/EclipseRecoil/Maps/L_Depot"),false,false},
        {TEXT("middle_eastern_alleys"),TEXT("Alleys"),TEXT("/Game/EclipseRecoil/Maps/L_MiddleEasternAlleys"),true,true},
        {TEXT("fire_training"),TEXT("Fire Training"),TEXT("/Game/EclipseRecoil/Maps/L_FireTraining"),true,true},
        {TEXT("village"),TEXT("Village"),TEXT("/Game/EclipseRecoil/Maps/L_Village"),true,true},
        {TEXT("town"),TEXT("Town"),TEXT("/Game/EclipseRecoil/Maps/L_Town"),true,true},
        {TEXT("rocky"),TEXT("Rocky"),TEXT("/Game/EclipseRecoil/Maps/L_Rocky"),true,true},
        {TEXT("ruins"),TEXT("Ruins"),TEXT("/Game/EclipseRecoil/Maps/L_Ruins"),true,true},
        {TEXT("wall"),TEXT("Wall"),TEXT("/Game/EclipseRecoil/Maps/L_Wall"),true,true},
        {TEXT("twbb"),TEXT("Twbb"),TEXT("/Game/EclipseRecoil/Maps/L_Twbb"),true,true},
        {TEXT("city"),TEXT("City"),TEXT("/Game/EclipseRecoil/Maps/L_City"),true,true},
        {TEXT("little_town"),TEXT("Little Town"),TEXT("/Game/EclipseRecoil/Maps/L_LittleTown"),true,true},
        {TEXT("ramelle"),TEXT("Ramelle"),TEXT("/Game/EclipseRecoil/Maps/L_Ramelle"),true,true},
        {TEXT("turnpike"),TEXT("Turnpike"),TEXT("/Game/EclipseRecoil/Maps/L_Turnpike"),true,true}};
    return Entries;
}
const FERMapCatalogEntry& At(int32 Index){const auto Entries=All();return Entries[FMath::Clamp(Index,0,Entries.Num()-1)];}
TArray<FString> Labels(){TArray<FString> Result;for(const auto& E:All())Result.Add(E.Label);return Result;}
bool Enabled(int32 Index,const FERServerRules* Rules)
{ return All().IsValidIndex(Index) && At(Index).InRotation && (!Rules || Rules->Get(FName(*(FString(TEXT("Map."))+At(Index).Id)))>0); }
TArray<FName> Rotation(const FERServerRules* Rules){TArray<FName> Result;for(int32 I=0;I<All().Num();++I)if(Enabled(I,Rules))Result.Add(FName(At(I).Package));return Result;}
void RecordRoundMap(FName CurrentPackage,TArray<FName>& Played,const FERServerRules* Rules)
{
    const auto Pool=Rotation(Rules);
    Played.RemoveAll([&](FName Map){return !Pool.Contains(Map);});
    if(!Pool.Contains(CurrentPackage) || (!Played.IsEmpty() && Played.Last()==CurrentPackage))return;
    // The next actual arrival begins a new cycle after the pool was exhausted.
    if(!Pool.ContainsByPredicate([&](FName Map){return !Played.Contains(Map);}))Played.Reset();
    Played.AddUnique(CurrentPackage);
}
TArray<FName> NextRoundMaps(FName CurrentPackage,TConstArrayView<FName> Played,const FERServerRules* Rules)
{
    // A fixed reference map stays out of the pool: its rounds restart in place.
    for(const auto& Entry:All())if(CurrentPackage==FName(Entry.Package) && !Entry.InRotation)return {};
    TArray<FName> Result=Rotation(Rules);
    Result.RemoveAll([&](FName Map){return Played.Contains(Map);});
    // Refill only once every production template has been played. Also avoid
    // an immediate repeat across the boundary between two complete cycles.
    if(Result.IsEmpty())Result=Rotation(Rules);
    Result.Remove(CurrentPackage);
    return Result;
}
TArray<int32> BallotPool(FName CurrentPackage, TConstArrayView<FName> Played, const FERServerRules* Rules)
{
    auto Choices = NextRoundMaps(CurrentPackage, Played, Rules);
    // A server configured with a single template still votes on new layouts.
    if (Choices.IsEmpty() && Rotation(Rules) == TArray<FName>{CurrentPackage}) Choices.Add(CurrentPackage);
    TArray<int32> Result;
    for (int32 I = 0; I < All().Num(); ++I)
        if (Choices.Contains(FName(At(I).Package))) Result.Add(I);
    return Result;
}
}
