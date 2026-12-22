#include "ERWeaponBallistics.h"
#include "ERServerSettings.h"
#include "ERWeapon.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERWeaponBallisticsTest, "EclipseRecoil.Weapons.ReferenceBallistics",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FERWeaponBallisticsTest::RunTest(const FString&)
{
    for(const FName Bone : {FName("head"), FName("neck_01")})
        TestEqual(TEXT("Knife head damage"),40*ERWeaponBallistics::MeleeMultiplier(Bone),80.f);
    for(const FName Bone : {FName("spine_03"), FName("spine_01"), FName("pelvis"), FName(NAME_None)})
        TestEqual(TEXT("Knife torso and unknown fallback damage"),40*ERWeaponBallistics::MeleeMultiplier(Bone),40.f);
    for(const FName Bone : {FName("upperarm_l"), FName("lowerarm_r"), FName("hand_l"), FName("index_01_r"), FName("thigh_l"), FName("calf_r"), FName("foot_l"), FName("ball_r")})
        TestEqual(TEXT("Knife limb damage"),40*ERWeaponBallistics::MeleeMultiplier(Bone),25.f);
    for(const FName Bone : {FName("head"), FName("spine_03"), FName("pelvis")})
    {
        TestEqual(TEXT("Knife rear head/torso bonus"),ERWeaponBallistics::MeleeRearBonus(Bone,FVector::ForwardVector,-FVector::ForwardVector),20.f);
        TestEqual(TEXT("Knife front has no bonus"),ERWeaponBallistics::MeleeRearBonus(Bone,FVector::ForwardVector,FVector::ForwardVector),0.f);
        TestEqual(TEXT("Knife side has no bonus"),ERWeaponBallistics::MeleeRearBonus(Bone,FVector::ForwardVector,FVector::RightVector),0.f);
    }
    TestEqual(TEXT("Knife rear limbs have no bonus"),ERWeaponBallistics::MeleeRearBonus(FName("upperarm_l"),FVector::ForwardVector,-FVector::ForwardVector),0.f);
    TestEqual(TEXT("Knife unknown bone has no rear bonus"),ERWeaponBallistics::MeleeRearBonus(NAME_None,FVector::ForwardVector,-FVector::ForwardVector),0.f);
    TestEqual(TEXT("Source 500 units maps to 1270cm"), ERWeaponBallistics::AtRange(100,.85f,1270),85.f);
    TestEqual(TEXT("Zero range preserves source damage"), ERWeaponBallistics::AtRange(53,.85f,0),53.f);
    TestTrue(TEXT("Two range intervals compound"), FMath::IsNearlyEqual(ERWeaponBallistics::AtRange(100,.85f,2540),72.25f));
    float Armor = 100;
    TestTrue(TEXT("Desert Eagle source armor ratio"), FMath::IsNearlyEqual(ERWeaponBallistics::AbsorbArmor(53,1.864f,Armor),49.396f));
    TestTrue(TEXT("Armor consumes half prevented health damage"), FMath::IsNearlyEqual(Armor,98.198f));
    Armor=1;
    TestEqual(TEXT("Insufficient armor cannot absorb unpaid damage"),ERWeaponBallistics::AbsorbArmor(100,1,Armor),98.f);
    TestEqual(TEXT("Armor depleted"),Armor,0.f);
    TestEqual(TEXT("Unarmored target gets full damage"),ERWeaponBallistics::AbsorbArmor(26,1.2f,Armor),26.f);
    Armor=100;
    TestEqual(TEXT("Full penetration preserves armor"),ERWeaponBallistics::AbsorbArmor(36,2,Armor),36.f);
    TestEqual(TEXT("Full penetration armor is untouched"),Armor,100.f);
    const float Inner=ERWeaponBallistics::GrenadeDamage(140,200,200,600);
    Armor=100;
    TestEqual(TEXT("Configured blast armor penetration is respected without a hidden minimum"),ERWeaponBallistics::AbsorbArmor(Inner,ERWeaponBallistics::GrenadeArmorRatio(1),Armor),70.f);
    TestTrue(TEXT("Blast uses the configured armor absorption"),FMath::IsNearlyEqual(Armor,65.f));
    TestEqual(TEXT("Four metre fragmentation tail"),ERWeaponBallistics::GrenadeDamage(140,400,200,600),35.f);
    TestEqual(TEXT("Exactly six metres is zero damage"),ERWeaponBallistics::GrenadeDamage(140,600,200,600),0.f);
    TestEqual(TEXT("Beyond six metres is zero damage"),ERWeaponBallistics::GrenadeDamage(140,800,200,600),0.f);
    TestTrue(TEXT("Outer injury tapers without the previous minimum-damage step"),ERWeaponBallistics::GrenadeDamage(140,599,200,600)<.01f);
    float Total=0;Armor=100;
    for(int32 I=0;I<6;++I)Total+=ERWeaponBallistics::AbsorbArmor(20,1.6f,Armor);
    TestTrue(TEXT("Six armored chest pellets total 96 and spend 12 AP"),FMath::IsNearlyEqual(Total,96.f) && FMath::IsNearlyEqual(Armor,88.f));
    TestEqual(TEXT("Head pellet base"),20*ERWeaponBallistics::ZoneMultiplier(ERWeaponBallistics::EHitZone::Head),80.f);
    TestTrue(TEXT("Workbook Desert Eagle head multiplier is 3.9"),FMath::IsNearlyEqual(53*ERWeaponBallistics::ZoneMultiplier(ERWeaponBallistics::EHitZone::Head,3.9f),206.7f,.001f));
    TestEqual(TEXT("Stomach pellet base"),20*ERWeaponBallistics::ZoneMultiplier(ERWeaponBallistics::EHitZone::Stomach),25.f);
    TestEqual(TEXT("Leg pellet base"),20*ERWeaponBallistics::ZoneMultiplier(ERWeaponBallistics::EHitZone::Legs),15.f);
    TestTrue(TEXT("XM 12.7m retains 70 percent"),FMath::IsNearlyEqual(ERWeaponBallistics::AtRange(20,.7f,1270),14.f));
    auto* Shotgun=LoadObject<UERWeaponData>(nullptr,TEXT("/Game/EclipseRecoil/Weapons/Sketchfab/Shotgun/DA_Shotgun"));
    if(!TestNotNull(TEXT("Saved Shotgun"),Shotgun))return false;
    TestEqual(TEXT("Authored shotgun pellet half-angle"),Shotgun->PelletSpreadDegrees,7.f);
    auto* Tuned=DuplicateObject<UERWeaponData>(Shotgun,GetTransientPackage());
    ERServer::TuneWeapon(Tuned,FERServerRules{},Shotgun->GetFName());
    const float Spread=Tuned->PelletSpreadDegrees;
    TestEqual(TEXT("Standard shotgun pellet half-angle"),Spread,3.5f);
    FRandomStream Pattern(1701),Repeat(1701),Other(1702);
    FVector Rays[12],RepeatedRays[12],OtherRays[12];
    ERWeaponBallistics::PelletDirections(FVector::ForwardVector,Spread,Pattern,MakeArrayView(Rays));
    ERWeaponBallistics::PelletDirections(FVector::ForwardVector,Spread,Repeat,MakeArrayView(RepeatedRays));
    ERWeaponBallistics::PelletDirections(FVector::ForwardVector,Spread,Other,MakeArrayView(OtherRays));
    bool Identical=true,Changed=false,InBand=true;
    const double ConeTangent=FMath::Tan(FMath::DegreesToRadians(double(Spread)));
    for (int32 Index=0;Index<UE_ARRAY_COUNT(Rays);++Index)
    {
        const FVector& Ray=Rays[Index];
        Identical &= Ray.Equals(RepeatedRays[Index]);
        Changed |= !Ray.Equals(OtherRays[Index]);
        const double RadiusSquared=(FMath::Square(Ray.Y)+FMath::Square(Ray.Z))/FMath::Square(Ray.X*ConeTangent);
        const int32 Band=Index/4;
        InBand &= RadiusSquared>=Band/3.0 && RadiusSquared<=(Band+1)/3.0;
    }
    TestTrue(TEXT("Server pellet pattern is reproducible and jittered"),Identical && Changed);
    TestTrue(TEXT("Four pellets land in each equal-area band of the cone"),InBand);
    return true;
}
#endif
