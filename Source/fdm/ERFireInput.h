#pragma once
#include "CoreMinimal.h"

// Only the movement reference and a bounded scene clock hint cross the network.
struct FERFireView
{
    double Time = -1;
    float Stamp = 0;
    float SceneTime = 0;
    FVector Eye = FVector::ZeroVector;
    FRotator Rotation = FRotator::ZeroRotator;
    FRotator Control = FRotator::ZeroRotator;
    uint16 Revision = 0;
    uint8 Zoom = 0;

    // Recover a single missing view between adjacent server-accepted moves.
    // Never extrapolate, cross a switch, teleport or bridge a large turn.
    static FERFireView Between(const FERFireView& A,const FERFireView& B,float At)
    {
        if(!(A.Stamp>0 && A.Stamp<At && At<B.Stamp) || B.Stamp-A.Stamp>.15f ||
            A.Time<0 || B.Time<A.Time || B.Time-A.Time>.2 ||
            A.Revision!=B.Revision || A.Zoom!=B.Zoom || FVector::DistSquared(A.Eye,B.Eye)>FMath::Square(150.) ||
            A.Control.Quaternion().AngularDistance(B.Control.Quaternion())>FMath::DegreesToRadians(20.))return {};
        const double Alpha=double(At-A.Stamp)/(B.Stamp-A.Stamp);
        FERFireView Result=A;
        Result.Stamp=At;
        Result.Time=FMath::Lerp(A.Time,B.Time,Alpha);
        Result.Control=FQuat::Slerp(A.Control.Quaternion(),B.Control.Quaternion(),Alpha).Rotator();
        return Result;
    }
};

namespace ERFirePrediction
{
    inline bool Ready(double LocalNow,double NextLocal,uint16 Ordinal,double ServerNow,double LastServerShot,double Interval)
    {
        // Replication can update the accepted clock in the middle of a locally
        // paced burst. Only a new press consults the authoritative cooldown.
        return LocalNow>=NextLocal && (Ordinal>0 || ServerNow>=LastServerShot+Interval);
    }
}

// Captured once at the press, never refreshed by a later move or release.
// Revision equality also rejects A -> B -> A while the original press is delayed.
struct FERFireWeaponBinding
{
    uint8 Slot=MAX_uint8;
    uint16 Revision=0;
    bool Matches(int32 SelectedSlot,uint16 SelectedRevision) const
    {return SelectedSlot>=0 && SelectedSlot<MAX_uint8 && Slot==SelectedSlot && Revision==SelectedRevision;}
    bool operator==(const FERFireWeaponBinding& Other) const {return Slot==Other.Slot && Revision==Other.Revision;}
    bool operator!=(const FERFireWeaponBinding& Other) const {return !(*this==Other);}
};

// The press counter travels on every saved move, including after release. A tap
// therefore survives a lost press packet without a reliable RPC per click.
struct FERFireInputState
{
    uint16 Sequence=0;
    bool Held=false;
    static bool Newer(uint16 A,uint16 B) { return A!=B && uint16(A-B)<0x8000; }
    bool Receive(uint16 Incoming,bool Down,bool& Pressed)
    {
        Pressed=false;
        if(Incoming!=Sequence && !Newer(Incoming,Sequence))return false;
        Pressed=Incoming!=Sequence;
        const bool Changed=Pressed || Down!=Held;
        Sequence=Incoming;Held=Down;
        return Changed;
    }
};

// Presentation identities are unrelated to gameplay RNG or weapon recoil.
// Keep a bounded recent window even after an ack: an older multicast may follow it.
struct FERShotPresentationWindow
{
    static constexpr int32 Capacity=128;
    TArray<uint32,TInlineAllocator<Capacity>> Keys;
    int32 Next=0;
    static uint32 Key(uint16 Sequence,uint16 Ordinal) { return (uint32(Sequence)<<16)|Ordinal; }
    bool Mark(uint16 Sequence,uint16 Ordinal)
    {
        if(Ordinal==0)return true; // Legacy authority-only callers have no prediction identity.
        const uint32 Value=Key(Sequence,Ordinal);
        if(Keys.Contains(Value))return false;
        if(Keys.Num()<Capacity)Keys.Add(Value);
        else {Keys[Next]=Value;Next=(Next+1)%Capacity;}
        return true;
    }
};
