#include "EROnline.h"
#include "Icmp.h"
#include "IOnlineSubsystemEOS.h"
#include "OnlineSubsystemEOSTypesPublic.h"
#include "OnlineSubsystemUtils.h"
#include "Online/OnlineSessionNames.h"
#include "IEOSSDKManager.h"
#include "eos_p2p.h"
#include "eos_sdk.h"
#include "Interfaces/IPv4/IPv4Address.h"

namespace
{
// EOS Sessions has no per-server RTT. Only send ICMP to literal public IPv4
// addresses from dedicated results. No DNS, private targets or URL options.
FString PublicHost(const FString& Address)
{
    if (!UEROnline::IsJoinEndpointValid(Address, true)) return {};
    FString Host, Port;
    if (!Address.Split(TEXT(":"), &Host, &Port)) return {};
    Host.RemoveFromStart(TEXT("["));
    Host.RemoveFromEnd(TEXT("]"));
    FIPv4Address Ip;
    if (!FIPv4Address::Parse(Host, Ip) || Ip.A == 0 || Ip.A == 10 || Ip.A == 127 || Ip.A >= 224 ||
        (Ip.A == 100 && Ip.B >= 64 && Ip.B <= 127) || (Ip.A == 169 && Ip.B == 254) ||
        (Ip.A == 172 && Ip.B >= 16 && Ip.B <= 31) || (Ip.A == 192 && Ip.B == 168)) return {};
    return Ip.ToString();
}

EOS_ProductUserId ProductUser(const FUniqueNetIdPtr& Id)
{
    return Id.IsValid() && Id->GetType() == FName(TEXT("EOS"))
        ? static_cast<const IUniqueNetIdEOS&>(*Id).GetProductUserId() : nullptr;
}
}

class FERServerPings : public TSharedFromThis<FERServerPings>
{
public:
    // The game driver uses the low byte of its socket name hash. Use a
    // separate socket AND channel, including while hosting through travel.
    const uint8 Channel = static_cast<uint8>(GetTypeHash(FName(NAME_GameNetDriver).ToString()) + 1u);
    EOS_P2P_SocketId Socket{};
    EOS_HP2P Transport = nullptr;
    EOS_ProductUserId Local = nullptr;
    EOS_NotificationId Listener = EOS_INVALID_NOTIFICATIONID;
    struct FPeer
    {
        uint64 Id;
        EOS_ProductUserId Remote;
        FGuid Token;
        double Sent = 0;
        int32 Attempts = 0;
    };
    TArray<FPeer> Peers;
    TMap<FString, TArray<uint64>> Hosts;
    bool bWaiting = false;
    double NextSend = 0;

    ~FERServerPings()
    {
        if (!Transport) return;
        if (Listener != EOS_INVALID_NOTIFICATIONID) EOS_P2P_RemoveNotifyPeerConnectionRequest(Transport, Listener);
        EOS_P2P_CloseConnectionsOptions Close{};
        Close.ApiVersion = EOS_P2P_CLOSECONNECTIONS_API_LATEST;
        Close.LocalUserId = Local;
        Close.SocketId = &Socket;
        EOS_P2P_CloseConnections(Transport, &Close);
    }

    static void EOS_CALL Accept(const EOS_P2P_OnIncomingConnectionRequestInfo* Info)
    {
        const auto* Self = static_cast<FERServerPings*>(Info->ClientData);
        if (Info->LocalUserId != Self->Local || FCStringAnsi::Strcmp(Info->SocketId->SocketName, Self->Socket.SocketName) != 0) return;
        EOS_P2P_AcceptConnectionOptions Options{};
        Options.ApiVersion = EOS_P2P_ACCEPTCONNECTION_API_LATEST;
        Options.LocalUserId = Self->Local;
        Options.RemoteUserId = Info->RemoteUserId;
        Options.SocketId = &Self->Socket;
        EOS_P2P_AcceptConnection(Self->Transport, &Options);
    }

    void Send(EOS_ProductUserId Remote, const FGuid& Token)
    {
        EOS_P2P_SendPacketOptions Options{};
        Options.ApiVersion = EOS_P2P_SENDPACKET_API_LATEST;
        Options.LocalUserId = Local;
        Options.RemoteUserId = Remote;
        Options.SocketId = &Socket;
        Options.Channel = Channel;
        Options.Data = &Token;
        Options.DataLengthBytes = sizeof(Token);
        Options.bAllowDelayedDelivery = EOS_TRUE;
        Options.Reliability = EOS_EPacketReliability::EOS_PR_UnreliableUnordered;
        EOS_P2P_SendPacket(Transport, &Options);
    }

    void Tick(UEROnline& Online, double Now)
    {
        // FIcmp creates a worker per call. Keep one in flight, including for
        // multiple sessions hosted at different ports on the same machine.
        if (!bWaiting && !Hosts.IsEmpty())
        {
            auto It = Hosts.CreateIterator();
            const FString Host = It.Key();
            const auto Ids = MoveTemp(It.Value());
            It.RemoveCurrent();
            bWaiting = true;
            FIcmp::IcmpEcho(Host, .6f, [Weak = TWeakPtr<FERServerPings>(AsShared()), Target = TWeakObjectPtr<UEROnline>(&Online), Ids](FIcmpEchoResult Reply)
            {
                auto Self = Weak.Pin();
                if (!Self || !Target.IsValid()) return;
                Self->bWaiting = false;
                if (Reply.Status == EIcmpResponseStatus::Success)
                    for (uint64 Id : Ids) Target->Browser.RecordPing(Id, Reply.Time);
            });
        }
        if (!Transport) { Peers.Reset(); return; }
        const bool bListening = Listener != EOS_INVALID_NOTIFICATIONID;
        if (!bListening && Now >= NextSend)
        {
            if (Peers.IsEmpty() || Peers[0].Attempts >= 4) { Peers.Reset(); return; }
            for (auto& Peer : Peers)
            {
                Peer.Token = FGuid::NewGuid();
                Peer.Sent = Now;
                ++Peer.Attempts;
                Send(Peer.Remote, Peer.Token);
            }
            NextSend = Now + 1;
        }
        EOS_P2P_ReceivePacketOptions Receive{};
        Receive.ApiVersion = EOS_P2P_RECEIVEPACKET_API_LATEST;
        Receive.LocalUserId = Local;
        Receive.RequestedChannel = &Channel;
        Receive.MaxDataSizeBytes = EOS_P2P_MAX_PACKET_SIZE;
        for (int32 Budget = 16; Budget > 0; --Budget)
        {
            EOS_ProductUserId Remote = nullptr;
            EOS_P2P_SocketId From{};
            uint8 Data[EOS_P2P_MAX_PACKET_SIZE], ReceivedChannel = 0;
            uint32 Size = 0;
            if (EOS_P2P_ReceivePacket(Transport, &Receive, &Remote, &From, &ReceivedChannel, Data, &Size) != EOS_EResult::EOS_Success) break;
            if (Size != sizeof(FGuid) || FCStringAnsi::Strcmp(From.SocketName, Socket.SocketName) != 0) continue;
            FGuid Token;
            FMemory::Memcpy(&Token, Data, sizeof(Token));
            if (bListening) Send(Remote, Token);
            else for (const auto& Peer : Peers)
                if (Peer.Remote == Remote && Peer.Token == Token) Online.Browser.RecordPing(Peer.Id, Now - Peer.Sent);
        }
    }
};

void UEROnline::StartBrowserPings(bool bListen)
{
    Pings = MakeShared<FERServerPings>();
    auto& Ping = *Pings;
    Ping.Local = ProductUser(Identity->GetUniquePlayerId(0));
    if (!bListen)
    {
        for (const auto& Row : Browser.Servers())
        {
            if (Row.IsLAN()) continue;
            const auto& Result = Results[Row.OnlineIndex];
            const auto& Settings = Result.Session.SessionSettings;
            if (IsCommunityServer(Settings))
            {
                FString Address;
                if (!Sessions->GetResolvedConnectString(Result, NAME_GamePort, Address)) continue;
                const FString Host = PublicHost(Address);
                if (!Host.IsEmpty()) Ping.Hosts.FindOrAdd(Host).Add(Row.Id);
            }
            else
            {
                bool bSupportsPing = false;
                Settings.Get(FName(TEXT("RR_PING")), bSupportsPing);
                const auto Remote = ProductUser(Result.Session.OwningUserId);
                if (bSupportsPing && Remote && Remote != Ping.Local)
                    Ping.Peers.Add({Row.Id, Remote, FGuid()});
            }
        }
        if (Ping.Peers.IsEmpty()) return;
    }
    auto* EOS = static_cast<IOnlineSubsystemEOS*>(Online::GetSubsystem(GetWorld(), FName(TEXT("EOS"))));
    if (!EOS || !Ping.Local || !EOS->GetEOSPlatformHandle()) { Ping.Peers.Reset(); return; }
    Ping.Transport = EOS_Platform_GetP2PInterface(*EOS->GetEOSPlatformHandle());
    Ping.Socket.ApiVersion = EOS_P2P_SOCKETID_API_LATEST;
    FCStringAnsi::Strcpy(Ping.Socket.SocketName, "RRLatency");
    if (bListen && Ping.Transport)
    {
        EOS_P2P_AddNotifyPeerConnectionRequestOptions Options{};
        Options.ApiVersion = EOS_P2P_ADDNOTIFYPEERCONNECTIONREQUEST_API_LATEST;
        Options.LocalUserId = Ping.Local;
        Options.SocketId = &Ping.Socket;
        Ping.Listener = EOS_P2P_AddNotifyPeerConnectionRequest(Ping.Transport, &Options, &Ping, &FERServerPings::Accept);
    }
}

void UEROnline::TickBrowser(double Now)
{
    if (bSearchQueued && !IsBusy())
    {
        bSearchQueued = false;
        Search();
    }
    if (Pings)
    {
        Pings->Tick(*this, Now);
        if (Pings->Listener == EOS_INVALID_NOTIFICATIONID && Pings->Peers.IsEmpty() && Pings->Hosts.IsEmpty() && !Pings->bWaiting)
            Pings.Reset();
    }
}
