#pragma once
#include "CoreMinimal.h"
class UERWeaponData;
class AActor;
struct FERTeamAppearance;
// Full-size world presentation, independent of the fitted first-person rig.
namespace ERWorldWeaponPose
{
    // LengthScale shortens the model about the right palm while cover hides its muzzle.
    FTransform Attachment(const UERWeaponData& Data,float ParentScale,float LengthScale=1.f);
    FVector SupportContact(const UERWeaponData& Data,const FERTeamAppearance& Appearance);
}
