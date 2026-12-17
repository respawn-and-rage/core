#pragma once

#include "CoreMinimal.h"

// Bone-local 26-plane convex hulls for SK_TacticalOperator, in centimetres.
// Slabs follow the three principal axes, six face diagonals, then four body
// diagonals. Bounds are fitted to the animated skin, inset for the existing
// bullet margin. They never participate in movement, ragdoll or scene queries.
namespace EROperatorHitVolumes
{
inline const FVector Axes[]={
    {1,0,0},{0,1,0},{0,0,1},
    FVector(1,1,0).GetSafeNormal(),FVector(1,-1,0).GetSafeNormal(),
    FVector(1,0,1).GetSafeNormal(),FVector(1,0,-1).GetSafeNormal(),
    FVector(0,1,1).GetSafeNormal(),FVector(0,1,-1).GetSafeNormal(),
    FVector(1,1,1).GetSafeNormal(),FVector(1,1,-1).GetSafeNormal(),
    FVector(1,-1,1).GetSafeNormal(),FVector(1,-1,-1).GetSafeNormal()
};
struct FSlab { double Low,High; };
struct FVolume
{
    FName Bone;
    FSlab Bounds[UE_ARRAY_COUNT(Axes)];
};

inline const FVolume* Find(FName Bone,int32 Index)
{
    // Match by bone even if a physics asset is reordered.
    static const FVolume Volumes[]={
        {TEXT("pelvis"), {{-13.8,9.8}, {-14.4,15.6}, {-17.5,17.8}, {-13.8,14.1}, {-13.5,16.8}, {-11.2,17.7}, {-10.9,17.6},
            {-16.6,18.9}, {-17.0,19.2}, {-12.2,20.0}, {-12.5,20.0}, {-12.4,19.7}, {-12.6,19.2}}},
        {TEXT("spine_01"), {{2.0,13.6}, {-14.7,15.3}, {-16.9,17.5}, {-7.7,19.1}, {-3.0,17.1}, {-9.2,20.9}, {-7.1,20.3},
            {-17.1,21.9}, {-16.3,21.4}, {-11.0,24.5}, {-9.1,24.4}, {-10.9,18.3}, {-11.1,20.2}}},
        {TEXT("spine_03"), {{2.7,44.0}, {-17.2,14.0}, {-19.8,18.5}, {-5.9,30.2}, {-6.2,35.5}, {-7.4,42.9}, {-7.7,40.5},
            {-20.8,19.7}, {-20.6,19.7}, {-9.5,33.3}, {-9.7,35.9}, {-12.2,35.9}, {-12.8,36.0}}},
        {TEXT("head"), {{-7.1,20.5}, {-12.6,10.6}, {-12.5,12.5}, {-3.4,18.3}, {-10.5,20.6}, {-6.2,18.3}, {-6.4,18.6},
            {-15.7,8.9}, {-15.7,8.8}, {-7.7,15.7}, {-7.7,16.0}, {-9.7,19.1}, {-10.0,19.1}}},
        {TEXT("upperarm_l"), {{0.0,24.6}, {-8.0,4.8}, {-10.1,5.0}, {-6.3,17.4}, {1.1,19.2}, {-0.9,19.2}, {-1.2,19.4},
            {-10.8,4.2}, {-6.8,5.2}, {-6.8,15.2}, {-4.3,16.6}, {1.5,16.8}, {-1.2,16.6}}},
        {TEXT("lowerarm_l"), {{-1.7,23.9}, {-4.0,3.6}, {-4.4,3.4}, {-2.6,18.1}, {-1.3,18.4}, {-4.4,18.7}, {0.1,18.7},
            {-4.8,3.6}, {-3.2,3.9}, {-3.9,15.8}, {-1.6,15.7}, {-3.6,15.9}, {0.0,15.9}}},
        {TEXT("hand_l"), {{1.4,12.6}, {-5.5,1.3}, {-8.6,3.0}, {-0.5,7.0}, {-0.2,11.8}, {-0.6,8.4}, {-0.6,10.9},
            {-8.7,2.3}, {-3.9,2.3}, {-2.4,6.0}, {-0.8,6.9}, {-0.9,8.7}, {-0.7,11.1}}},
        {TEXT("upperarm_r"), {{-21.1,-0.0}, {-3.9,9.2}, {-5.2,4.8}, {-13.4,5.5}, {-19.6,-1.8}, {-16.6,0.4}, {-17.6,3.2},
            {-4.5,8.7}, {-3.1,6.3}, {-12.8,6.0}, {-12.7,4.8}, {-15.6,-1.8}, {-17.9,1.6}}},
        {TEXT("lowerarm_r"), {{-23.1,3.8}, {-4.2,4.4}, {-3.3,5.2}, {-18.3,5.0}, {-18.7,2.1}, {-18.4,3.7}, {-17.7,3.0},
            {-4.0,4.7}, {-5.0,3.4}, {-16.1,5.3}, {-15.2,3.5}, {-15.5,3.0}, {-16.4,3.4}}},
        {TEXT("hand_r"), {{-11.7,-1.2}, {-1.4,4.5}, {-3.4,3.5}, {-6.8,0.4}, {-11.9,0.5}, {-7.8,0.7}, {-10.0,1.0},
            {-2.6,6.1}, {-1.8,3.8}, {-6.1,1.1}, {-6.5,1.0}, {-8.2,1.0}, {-11.0,1.0}}},
        {TEXT("thigh_l"), {{-41.8,-5.8}, {-8.8,10.6}, {-9.3,8.0}, {-31.7,1.0}, {-32.6,-4.5}, {-32.9,-4.9}, {-31.3,0.6},
            {-8.0,9.3}, {-9.3,11.0}, {-27.0,0.5}, {-26.0,4.3}, {-26.7,-2.9}, {-26.7,1.7}}},
        {TEXT("calf_l"), {{-39.8,-0.8}, {-7.3,5.8}, {-6.0,5.2}, {-31.7,-1.1}, {-28.8,1.7}, {-30.7,0.8}, {-30.5,0.5},
            {-6.5,5.8}, {-7.0,5.2}, {-26.6,0.5}, {-27.4,0.1}, {-26.0,2.9}, {-25.2,2.0}}},
        {TEXT("foot_l"), {{-10.3,-0.6}, {-6.4,19.7}, {-3.9,3.6}, {-12.2,8.8}, {-19.0,2.4}, {-10.2,1.1}, {-10.2,0.8},
            {-5.7,14.7}, {-5.3,13.8}, {-11.4,7.8}, {-11.0,7.1}, {-16.2,2.1}, {-17.1,2.2}}},
        {TEXT("thigh_r"), {{4.6,41.4}, {-11.5,7.2}, {-8.5,9.6}, {-2.3,32.4}, {5.5,32.0}, {6.3,32.9}, {-0.9,32.6},
            {-9.7,7.2}, {-11.3,7.4}, {-0.3,27.0}, {-3.8,27.9}, {5.7,27.2}, {-0.9,26.6}}},
        {TEXT("calf_r"), {{-4.0,39.5}, {-7.5,6.8}, {-5.8,5.2}, {-7.0,31.1}, {-1.7,28.0}, {-5.5,29.8}, {-5.6,29.4},
            {-8.6,6.2}, {-7.8,6.2}, {-7.8,25.8}, {-8.2,26.4}, {-2.9,25.0}, {-1.9,24.1}}},
        {TEXT("foot_r"), {{-2.1,10.3}, {-19.6,6.1}, {-3.8,3.9}, {-8.9,11.9}, {-3.8,18.7}, {-3.1,10.3}, {-3.4,10.0},
            {-14.7,5.7}, {-14.0,4.7}, {-7.9,10.8}, {-7.5,10.5}, {-3.1,16.2}, {-3.0,16.8}}},
    };
    if(Index>=0 && Index<int32(UE_ARRAY_COUNT(Volumes)) && Volumes[Index].Bone==Bone)return &Volumes[Index];
    for(const auto& Volume:Volumes)if(Volume.Bone==Bone)return &Volume;
    return nullptr;
}

// Clip a finite segment, retaining the entering plane for impacts and wounds.
inline bool Intersect(const FVolume& Volume,const FVector& Start,const FVector& Delta,
    double Margin,double& Time,FVector& Normal,FVector& Contact)
{
    double Enter=0,Leave=1;
    FVector Face=FVector::ZeroVector;
    for(int32 I=0;I<int32(UE_ARRAY_COUNT(Axes));++I)
    {
        const auto& Axis=Axes[I];
        const auto& Slab=Volume.Bounds[I];
        const double P=Start.Dot(Axis),D=Delta.Dot(Axis);
        const double Low=Slab.Low-Margin-P,High=Slab.High+Margin-P;
        if(FMath::Abs(D)<UE_SMALL_NUMBER)
        {
            if(Low>0 || High<0)return false;
            continue;
        }
        const double Near=(D>0 ? Low:High)/D;
        Leave=FMath::Min(Leave,(D>0 ? High:Low)/D);
        if(Near>Enter){Enter=Near;Face=D>0 ? -Axis:Axis;}
        if(Enter>Leave)return false;
    }
    Time=Enter;
    Normal=Enter>0 ? Face:-Delta.GetSafeNormal();
    Contact=Start+Delta*Enter;
    if(Margin<=0)return true;

    // Expanded slabs overestimate a round sweep at corners. Project the
    // sphere center onto the hull (Dykstra), then advance along the ray
    // until the actual contact is within the allowed radius.
    for(int32 Step=0;Step<10;++Step)
    {
        const FVector Center=Start+Delta*Time;
        Contact=Center;
        double Correction[UE_ARRAY_COUNT(Axes)]={};
        for(int32 Iteration=0;Iteration<16;++Iteration)
        {
            const FVector Previous=Contact;
            for(int32 I=0;I<int32(UE_ARRAY_COUNT(Axes));++I)
            {
                const auto& Slab=Volume.Bounds[I];
                const double P=Contact.Dot(Axes[I])+Correction[I];
                const double Outside=P-FMath::Clamp(P,Slab.Low,Slab.High);
                Contact+=Axes[I]*(Correction[I]-Outside);
                Correction[I]=Outside;
            }
            if(Contact.Equals(Previous,.00001))break;
        }
        const FVector Separation=Center-Contact;
        const double Distance=Separation.Size();
        if(Distance>UE_SMALL_NUMBER)Normal=Separation/Distance;
        if(Distance<=Margin+.001)return true;
        const double Closing=-Normal.Dot(Delta);
        if(Closing<=UE_SMALL_NUMBER)return false;
        Time+=(Distance-Margin)/Closing;
        if(Time>Leave)return false;
    }
    return false;
}
}
