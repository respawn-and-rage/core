#include "ERServerBrowser.h"
#include "EROnline.h"
#include "ERPlayerController.h"

const FERBrowserServer* FERServerBrowser::Find(uint64 Id) const
{
    return Entries.FindByPredicate([Id](const auto& Entry) { return Entry.Id == Id; });
}

void FERServerBrowser::Rank()
{
    Entries.Sort([](const FERBrowserServer& A, const FERBrowserServer& B)
    {
        if (A.PingMs == B.PingMs) return A.Id < B.Id;
        return A.PingMs != INDEX_NONE && (B.PingMs == INDEX_NONE || A.PingMs < B.PingMs);
    });
}

void FERServerBrowser::RecordPing(uint64 Id, double Seconds)
{
    if (!FMath::IsFinite(Seconds) || Seconds < 0 || Seconds > 10) return;
    auto* Entry = Entries.FindByPredicate([Id](const auto& Item) { return Item.Id == Id; });
    if (!Entry) return;
    const int32 Ms = FMath::RoundToInt32(Seconds * 1000.);
    // Use the best sample to limit bias from frame pacing and P2P setup.
    if (Entry->PingMs != INDEX_NONE && Entry->PingMs <= Ms) return;
    Entry->PingMs = Ms;
    Rank();
}

uint64 FERServerBrowser::AddOnline(const FString& SessionId, const FString& Label, int32 Index)
{
    if (SessionId.IsEmpty() || Entries.ContainsByPredicate([&](const auto& Item)
        { return !Item.IsLAN() && Item.Key == SessionId; })) return 0;
    auto& Entry = Entries.AddDefaulted_GetRef();
    Entry.Id = NextId++;
    Entry.Key = SessionId;
    Entry.Label = Label;
    Entry.OnlineIndex = Index;
    return Entry.Id; // Unknown ping, at the end until we get a sample.
}

bool FERServerBrowser::ReceiveLAN(const FString& Message, const FString& Nonce, const FString& Version,
    const FString& Sender, double Sent, double Now)
{
    TArray<FString> Parts;
    Message.ParseIntoArray(Parts, TEXT("|"), false);
    if (Parts.Num() != 8 || Parts[0] != TEXT("RRLAN2!") || Nonce.IsEmpty() || Parts[1] != Nonce ||
        Parts[3] != Version || Now < Sent || Now - Sent > 1.5) return false;
    FGuid ServerId;
    const FString Address = Sender + TEXT(":") + Parts[2];
    int32 Humans = 0, Limit = 0;
    for (int32 I : {2, 5, 6})
    {
        if (Parts[I].IsEmpty() || Parts[I].Len() > 10) return false;
        for (TCHAR Digit : Parts[I]) if (Digit < TEXT('0') || Digit > TEXT('9')) return false;
    }
    if (!FGuid::ParseExact(Parts[4], EGuidFormats::Digits, ServerId) || !ServerId.IsValid() ||
        !UERGameInstance::IsValidAddress(Address) || !LexTryParseString(Humans, *Parts[5]) ||
        !LexTryParseString(Limit, *Parts[6]) || Humans < 0 || Humans >= Limit ||
        FString::FromInt(Limit) != Parts[6] || FString::FromInt(Humans) != Parts[5]) return false;
    auto* Entry = Entries.FindByPredicate([&](const auto& Item) { return Item.IsLAN() && Item.Key == Parts[4]; });
    if (!Entry)
    {
        if (Entries.Num() >= 200) return false;
        Entry = &Entries.AddDefaulted_GetRef();
        Entry->Id = NextId++;
        Entry->Key = Parts[4];
        Entry->Address = Address;
        UE_LOG(LogTemp, Display, TEXT("ER_LAN_FOUND address=%s"), *Address);
    }
    // Localhost and broadcast can both reach the same host. Prefer loopback.
    if (Sender == TEXT("127.0.0.1")) Entry->Address = Address;
    Entry->LastSeen = Now;
    Entry->Label = FString::Printf(TEXT("Join %s · %d / %d players"), *UEROnline::SanitizeServerName(Parts[7]), Humans, Limit);
    RecordPing(Entry->Id, Now - Sent);
    return true;
}

void FERServerBrowser::ExpireLAN(double Now)
{
    Entries.RemoveAll([Now](const auto& Entry) { return Entry.IsLAN() && Now - Entry.LastSeen > 3.5; });
}
