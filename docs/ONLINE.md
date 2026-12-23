# Online

**Code:** `EROnline`, `ERServerIdle`, `UERGameInstance` in `ERPlayerController.cpp`, `ERLAN`, `ERServerBrowser`, `ERServerPings`, `ERNetDriverEOS`, `ERPlayerNetwork`, `ERNetworkQuality`,
`ERCellRecovery`, `scripts/prepare-eos-guest.py`, `scripts/eos-guest/`.

## Sessions

Offline, LAN and Internet share the same teams and gameplay. Listen hosting keeps the
host's game open. The Linux dedicated server and its Docker image are built as described in
[PACKAGE_DESKTOP.md](PACKAGE_DESKTOP.md); see [Dedicated server](#dedicated-server). There
is no matchmaking service.

- **Play Online** starts LAN discovery and an Internet search together. Select a row to
  join. The first result is recommended until a lower ping arrives. Measured pings sort
  first, then unavailable pings. Ties keep discovery order. Refresh repeats both searches.
- **Start Server** chooses LAN or Internet (Epic Online Services) and the displayed name.
  LAN uses UDP discovery on 7778 and game port 7777, bound to `0.0.0.0` through MULTIHOME.
  LAN discovery and joining work even when EOS is unavailable.
- **Direct connection** accepts a hostname or IP and port (default 7777). Enable Epic
  Online Services sign-in for servers started with `-EROnlineServer`. Select EOS P2P
  listen hosts from the list.
- **Capacity:** Start Server saves a positive human capacity (default 16, host included), with
  no fixed cap. GameSession, admission, LAN availability, lobby status and travel all use it.
  Test bots are additional. Occupied starts overflow to safe positions near the base, waiting
  when no space exists.

All peers must match protocol and build. `RR_VERSION` includes the wire-protocol suffix and
filters incompatible results. Unreal's handshake checks the same build signature and game
protocol for direct-IP connections, including maps without cell descriptors.
The project pins the UE 5.9.0 release NetCL in `Config/DefaultEngine.ini` for all
clients and dedicated servers. Use the Launcher build’s compatible changelist
(or its changelist when the compatible value is zero) and compare the
`LogNetVersion` checksum during cross-platform joins.

## Server list and ping

LAN broadcasts and loopback requests carry a fresh nonce each second. An `RRLAN2` reply
includes the build signature, game port, per-host ID, occupancy and name. The sender
supplies the IP. The ID merges duplicate replies. Full and starting servers stop
responding. Stale rows expire after missed replies and discovery stops after 30 seconds
without a response.

The browser measures the LAN reply time. EOS Sessions does not provide per-host
latency. For Internet results the browser uses one asynchronous ICMP echo per public
IPv4 host for dedicated servers and four small timed echoes on a separate `RRLatency`
EOS P2P socket for participating listen hosts (`RR_PING`). P2P probes can establish a
peer transport before the user joins a session. The best observed sample limits
frame and connection setup delays. Blocked ICMP, IPv6-only endpoints and peers
without a measurement show Ping N/A. These are pre-game estimates. The in-game
HUD measures actual game traffic.

## EOS guest identity

Internet play signs in with **EOS Connect Device ID**: `bUseEAS=false`, no Epic account,
launcher, browser or password. The credential is stored per OS user, and the same process
reuses the same hashed Product User ID. Never delete or reset a Device ID for a test.
On macOS, Keychain can prompt for access when a new Editor binary uses that
credential. The guest login waits for the local user's response.

Configuration: non-secret IDs in `Config/EOS.example.ini`; private `Config/EOS.local.ini` holds the
**untrusted Peer2Peer client** secret (ignored, mode 0600, never printed). It is staged as NonUFS
when present at compile time, so rebuild after adding or removing it. Builds without it can
still use LAN and direct connections to IP servers that do not require EOS. Never ship a
trusted server credential; the only published server client is the Community one
(see [Dedicated server](#dedicated-server)), whose
policy must stay limited to dedicated-session management. The portal
policy `p2p` includes `matchmaking:managePlayers`.

## Plugin override

UE 5.9.0's stock OSS EOS cannot create a Device ID or supply desktop `UserLoginInfo`, and its public
slot mapping hides results from the browser. `scripts/prepare-eos-guest.py` generates an ignored
project plugin from the **locally licensed** engine, with version and source-hash guards, plus
extensions from `scripts/eos-guest`. The installed engine stays untouched. Never commit
`Plugins/OnlineSubsystemEOS`. Build, open and packaging helpers run it automatically.

## Networking

`UERNetDriverEOS` extends `NetDriverEOS`: IP passthrough for ordinary launches, P2P only with
`EROnline=1`, including lobby travel. Do not restore `bIsUsingP2PSockets`. EOS **Sessions** (not
Lobbies) provide the public browser, with a shared `RespawnAndRage` bucket, so capacity follows the
setting. Server names are trimmed to 48 characters. Exit Game waits up to 5s for session destruction.
`EROnline` releases its world-specific OSS instance while EOSShared is still loaded, after net
drivers shut down. Late async completions after cancel destroy their session.

## Dedicated server

`-EROnlineServer` (the default of `run-server-linux.py` and the container) makes a dedicated
server advertise an EOS session; `--direct-ip` turns it off. A default launch opens
the lobby. The READY quorum starts the [map ballot](GAMEPLAY.md#match). An explicit arena URL starts on that map.

- **Credential:** the server reads only `RR_EOS_PRODUCT_ID`, `RR_EOS_SANDBOX_ID`,
  `RR_EOS_DEPLOYMENT_ID`, `RR_EOS_CLIENT_ID` and `RR_EOS_CLIENT_SECRET`. When none is set,
  `run-server-linux.py` supplies the **Community** client (`COMMUNITY_CREDENTIAL`): a
  separate EOS client with a server policy, published on purpose so anyone can host. On
  abuse, revoke its secret in the portal and publish a new image. Setting all five uses
  another client; a partial set is an error. A dedicated server never reads
  `EOS.local.ini`, the Server target never stages it, and the players' client credential
  is never reused.
- **Community label:** every dedicated server is Community for now (`IsCommunityServer`,
  `RR_HOST` "Community server"). The browser prefixes `[Community]` and warns that these
  servers are run by other players and joined at the player's own risk. A trusted
  "official" label needs signed sessions, not a self-declared attribute.
- **Session:** no login, no Device ID, no P2P. OSS EOS runs as a server; `StartDedicated`
  creates the session on the first `InitGame` (it survives travel) with the browser
  attributes, `bIsDedicated`, capacity and the map. EOS
  publishes the host's public IP; the port is a session attribute. Ready logs
  `ER_ONLINE_DEDICATED ready`; failures log `ER_ONLINE_ERROR` and retry every 60s.
- **Admission:** until the session is ready `PreLogin` rejects everyone; afterwards only EOS
  identities. No LAN beacon, no unauthenticated direct-IP fallback.
- **Clients:** a dedicated result resolves to a literal `IP:port` (validated: no names, URL
  options or paths); listen hosts still require an EOS P2P address. `ERNetDriverEOS`
  connects to IP addresses through its IP passthrough, and dedicated servers always listen
  on IP, so `7777/udp` must be reachable.

### Empty server shutdown

On ECS Fargate (`AWS_EXECUTION_ENV=AWS_ECS_FARGATE`), dedicated servers quit after
10 continuous minutes without clients. Other hosts default to staying online.
Set `RR_SERVER_IDLE_SECONDS` to a positive integer to override the interval or to
`0` to disable it. Listen servers and clients ignore this setting.

The game instance tracks elapsed real time across rounds and map travel, starting
even if nobody joins. A client admitted to load the map cancels the countdown.
A fresh interval starts after the last disconnect. Bots and browser queries do
not count. `ER_SERVER_IDLE` logs each transition. Expiration uses the normal
quit path, including the bounded EOS session cleanup.

## Slow clients and diagnostics

A remote pawn enters combat only after acknowledging a complete collision snapshot for its
current room, epoch and pawn. Pending pawns are hidden, noncolliding, immobile and cannot deal
or receive damage. Spawn protection starts at actual entry; duplicate acknowledgments never
renew it. One slow connection does not delay the match for ready players.

Progress extends a 60-second stall deadline, with a five-minute absolute admission limit.
Repeated acknowledgments of unchanged progress do not extend it. A stalled connection receives
a synchronization timeout and can reconnect. Live destruction can continue while one owner
downloads an immutable recovery checkpoint; see [DESTRUCTION.md](DESTRUCTION.md).
Recovery after admission retains the player's combat vulnerability and never renews protection.

The online HUD shows measured round-trip latency, smoothed variation between RTT samples,
the larger of inbound/outbound packet loss, and the server's average frame period. A map-age
indicator appears while newer destruction is pending. These diagnostics never authorize shots
or extend rewind. Two small unreliable probes per second measure RTT without client wall-clock
synchronization. `-ERNetworkAudit` logs the same data in development builds.

## Not verified

Physical two-PC LAN, distinct-device EOS ping and `JoinSession`, two-network NAT or relay, and natural token expiry. Two
processes on one OS profile share a Device ID and do not replace remote players. Keep
same-Mac service results separate from cross-network claims.

## Verify

`test-server-browser.py --capture` (two simulated LAN beacons, menu selection order,
refresh, cancellation and Metal screenshot), `test-online-service.py` (real EOS, two launches, must exit 0), `test-online-unconfigured.py` in an isolated checkout,
`test-lobby.py` (use `--browser` to join LAN during and after Internet search, `--direct` for hostname and IPv4 on a custom port), `test-capacity.py`,
`test-network-readiness.py --require-checkpoint` (two local peers, checkpoint recovery
and return to the menu after disconnect. Defaults to a 15 FPS client, 75ms outgoing
delay per peer, 20ms variance and 2% outgoing loss).
Run `python3 scripts/test-server-idle.py` on Mac for a dedicated lobby, loopback
client and automatic server exit with a short timeout.
Native: `EclipseRecoil.Network.*` (including `OnlineDedicated` and `ServerIdle`), `EclipseRecoil.Destruction.Cells.RecoveryCheckpoint`.
Dedicated launcher: `scripts/tests/test_build_server_linux.py`. Real dedicated EOS hosting is proven only by the
container on a public host with `7777/udp` open and a client on another network finding and joining it.
