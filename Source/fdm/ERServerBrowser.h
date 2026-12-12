#pragma once
#include "CoreMinimal.h"

struct FERBrowserServer
{
    uint64 Id = 0;
    FString Key, Label, Address;
    int32 OnlineIndex = INDEX_NONE;
    int32 PingMs = INDEX_NONE;
    double LastSeen = 0;
    bool IsLAN() const { return OnlineIndex == INDEX_NONE; }
};

// Id is also the arrival order. Never reuse it, even across a refresh:
// a late ping or a click on a moving row must still refer to the same server.
struct FERServerBrowser
{
    const TArray<FERBrowserServer>& Servers() const { return Entries; }
    const FERBrowserServer* Find(uint64 Id) const;
    uint64 AddOnline(const FString& SessionId, const FString& Label, int32 Index);
    bool ReceiveLAN(const FString& Message, const FString& Nonce, const FString& Version,
        const FString& Sender, double Sent, double Now);
    void RecordPing(uint64 Id, double Seconds);
    void ExpireLAN(double Now);
    void Reset() { Entries.Reset(); }
private:
    uint64 NextId = 1;
    TArray<FERBrowserServer> Entries;
    void Rank();
};
