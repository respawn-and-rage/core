#include "ERWorldWeaponPose.h"
#include "ERWeapon.h"
#include "ERTeamAppearance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
FVector ERWorldWeaponPose::SupportContact(const UERWeaponData& Data,const FERTeamAppearance& Appearance)
{
    return Data.bOneHanded ? Data.WorldPistolSupportContact:
        Data.WorldLeftPalmContact+Appearance.WorldSupportPalmOffsetCm/FMath::Max(.01f,Data.WorldWeaponScale);
}
FTransform ERWorldWeaponPose::Attachment(const UERWeaponData& Data,float ParentScale,float LengthScale)
{
    const FQuat Rotation=Data.WorldRightPalmRotation.Quaternion().Inverse();
    const FVector Scale=FVector(LengthScale,1.,1.)*Data.WorldWeaponScale;
    return FTransform(Rotation,Rotation.RotateVector(-Data.WorldRightPalmContact*Scale)/FMath::Max(.01f,ParentScale),Scale);
}
