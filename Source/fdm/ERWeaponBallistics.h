#pragma once
#include "CoreMinimal.h"

namespace ERWeaponBallistics
{
enum class EHitZone : uint8 { Head, Stomach, ChestArms, Legs };
inline EHitZone ZoneForBone(FName Bone)
{
    const FString Name=Bone.ToString().ToLower();
    if(Name.Contains(TEXT("head")) || Name.Contains(TEXT("neck"))) return EHitZone::Head;
    if(Name.Contains(TEXT("thigh")) || Name.Contains(TEXT("calf")) || Name.Contains(TEXT("foot")) || Name.Contains(TEXT("ball"))) return EHitZone::Legs;
    if(Name==TEXT("pelvis") || Name==TEXT("spine_01")) return EHitZone::Stomach;
    return EHitZone::ChestArms;
}
inline float ZoneMultiplier(EHitZone Zone, float HeadshotMultiplier = 4.f)
{
    switch(Zone) { case EHitZone::Head:return HeadshotMultiplier; case EHitZone::Stomach:return 1.25f; case EHitZone::Legs:return .75f; default:return 1; }
}
// Knife keeps its 40-point torso baseline; limbs reward less than precise head hits.
inline float MeleeMultiplier(FName Bone)
{
    if(ZoneForBone(Bone)==EHitZone::Head) return 2.f;
    const FString Name=Bone.ToString().ToLower();
    if(ZoneForBone(Bone)==EHitZone::Legs || Name.Contains(TEXT("arm")) ||
        Name.Contains(TEXT("hand")) || Name.Contains(TEXT("thumb")) ||
        Name.Contains(TEXT("index")) || Name.Contains(TEXT("middle")) ||
        Name.Contains(TEXT("ring")) || Name.Contains(TEXT("pinky"))) return .625f;
    return 1.f;
}
// Rear 120-degree sector, measured on the ground plane. Unknown bones get no bonus.
inline float MeleeRearBonus(FName Bone, const FVector& VictimForward, const FVector& ToAttacker)
{
    const FString Name=Bone.ToString().ToLower();
    const bool Torso=Name==TEXT("pelvis") || Name.StartsWith(TEXT("spine"));
    const bool Eligible=ZoneForBone(Bone)==EHitZone::Head || Torso;
    return Eligible && FVector::DotProduct(VictimForward.GetSafeNormal2D(),ToAttacker.GetSafeNormal2D())<-.5f ? 20.f : 0.f;
}
inline void PelletDirections(const FVector& Aim,float Spread,FRandomStream& Random,TArrayView<FVector> Directions)
{
    const int32 Count = Directions.Num();
    const int32 BandCount = FMath::Min(3,Count);
    const auto Basis = FRotationMatrix::MakeFromX(Aim);
    const double Tangent = FMath::Tan(FMath::DegreesToRadians(Spread));
    for (int32 Band = 0; Band < BandCount; ++Band)
    {
        const int32 First = Band * Count / BandCount;
        const int32 End = (Band + 1) * Count / BandCount;
        const double Phase = Random.FRand() * 2 * PI;
        for (int32 Index = First; Index < End; ++Index)
        {
            // Give each pellet an equal share of the projected disk and jitter its azimuth.
            const double Sector = (Index - First + Random.FRandRange(-.35f,.35f)) / (End - First);
            const double Angle = Phase + Sector * 2 * PI;
            const double Radius = Tangent * FMath::Sqrt((First + Random.FRand() * (End - First)) / Count);
            Directions[Index] = (Aim + Radius * (Basis.GetScaledAxis(EAxis::Y) * FMath::Cos(Angle)
                + Basis.GetScaledAxis(EAxis::Z) * FMath::Sin(Angle))).GetSafeNormal();
        }
    }
}
// Gameplay fragmentation envelope: full close damage and a smooth tail to zero.
inline float GrenadeDamage(float Peak, float DistanceCm, float InnerCm, float OuterCm)
{
    if (!FMath::IsFinite(DistanceCm) || !FMath::IsFinite(Peak) || OuterCm<=0 || DistanceCm>=OuterCm) return 0;
    InnerCm=FMath::Clamp(InnerCm,0.f,OuterCm-.01f);
    const float Tail=1.f-FMath::Clamp((DistanceCm-InnerCm)/(OuterCm-InnerCm),0.f,1.f);
    return FMath::Max(0.f,Peak)*Tail*Tail;
}
inline float GrenadeArmorRatio(float Ratio) { return FMath::Clamp(Ratio,0.f,2.f); }
// CS Source units are inches. RangeModifier applies every 500 units (12.7m).
inline float AtRange(float Damage, float Modifier, float DistanceCm)
{
    return FMath::Max(0.f, Damage) * FMath::Pow(FMath::Clamp(Modifier, .01f, 1.f), FMath::Max(0.f, DistanceCm) / 1270.f);
}
inline float AbsorbArmor(float Damage, float Ratio, float& Armor)
{
    Damage = FMath::Max(0.f, Damage);
    if (Armor <= 0) return Damage;
    const float HealthDamage = Damage * FMath::Clamp(Ratio * .5f, 0.f, 1.f);
    const float Cost = (Damage - HealthDamage) * .5f;
    const float Spent = FMath::Min(Armor, Cost);
    Armor = FMath::Max(0.f, Armor - Spent);
    return Damage - Spent * 2.f;
}
}
