# Gameplay

Tuning defaults live in `ERServer::Settings()`: that whitelist is the source of truth
for keys, units and ranges. Numbers below describe Standard values.

**Code:** `ERMatch`, `ERCharacter`, `ERMovement`, `ERLadder`, `ERPostureMesh`, `ERPlayerController`, `ERMenu`, `ERBotController`, `ERCorpse`, `ERServerSettings`, `ERLobbyRules`, `ERMapBallot`, `ERMapPreview`, `ERGameplayMessages`.

## Match

- Two teams, **Alpha** (CT role in reference maps, blue) and **Omega** (T role, orange).
- Team deathmatch: 600s, first to 50, 1 point per enemy kill, -1 per teamkill (`Match.TeamKillPoints`,
  applied to the killer's team, which may go below zero).
- Lobby votes select the match mode. An empty or tied vote selects Team Deathmatch.
  The winning mode stays active across map rotation.
- After the READY quorum, and again at each multiplayer round end, the server builds
  three layouts and opens a separate 30s ballot. Each active human can change their
  vote until the server deadline. Departing players lose their vote. A plurality wins,
  with a uniform draw among leaders on a tie, including zero votes. If fewer than two
  humans remain before the first match, the server cancels the ballot and resets READY.
  An explicit arena URL starts on that map. Offline games and reference arenas restart
  in place after `Match.Intermission` (10s by default).
- Skull Hunt uses the same match timer, score limit and intermission. Every death drops
  one skull in the victim's team colour, including friendly fire, falls and self-inflicted damage.
  Crossing an enemy skull adds one team point and one skull to the collector's stats.
  Enemy skulls also restore 20% of the collector's maximum health, capped at that maximum.
  Friendly skulls disappear without healing or scoring. The server clears drops at round end and each
  uncollected skull expires after six turns.
  `ERSkull` sets the 72 cm diameter for the mesh and pickup sphere, preserves ground
  clearance, and sends the collector the pickup sound after confirming collection.
- Pre-match countdown (`Match.Countdown`, 10s): once the map is ready and a player is
  present, the server sets `AERGameState::CountdownEndServerTime` and stays in
  `WaitingToStart`. Players spawn but `UERMovement` freezes travel, sprint, jump, ladder
  and mantle (posture may change); weapons and grenades stay locked because combat requires
  `IsMatchInProgress`. The match clock starts when the countdown ends, so it is not part
  of the match duration. Non-shipping runs with an `-ER*Probe*`/`-ER*Gallery*` switch use
  0s unless `-ERMatchCountdown=<s>` is given.
- Ballots draw from unplayed, enabled production templates, avoiding an immediate
  repeat across cycles. Only arrival consumes a template. When fewer than three remain,
  alternate seeds fill the ballot. A fixed seed limits the choices to distinct templates.
  Travel carries the winning seed and team budget, including single-template servers.
- Listen and dedicated lobbies unlock READY after at least two humans have been
  present for 30 uninterrupted seconds. Dropping below two resets the timer and
  clears READY votes. Starting still requires a strict majority of humans present
  (`Match.ReadyPercent`).
- Respawn is requested by the player after 3s (fire or jump; the press is consumed).
  The server clears the wait on possession of a live character. The HUD, fire and jump
  ignore a delayed wait flag once the new character is alive. A failed spawn with no
  pawn still allows another request. On procedural maps the server avoids exposed starts: see
  [PROCEDURAL_MAP_PLAYABILITY.md](PROCEDURAL_MAP_PLAYABILITY.md#spawn-scoring).
  Spawn protection lasts 4s, renders the character opaque gray through one transient
  MID, and ends on expiry or attack. For remote map loads it starts when synchronization
  completes; pending pawns cannot participate in combat. See [ONLINE.md](ONLINE.md).
- Dead characters leave a replicated cosmetic ragdoll that touches only WorldStatic,
  capped at 12, removed by the server after 30s and cleared on round reset.
- No overhead player markers; `TeamMarker` stays hidden for serialized compatibility.
- Modes: Local, Create server, Connect as client. Local setup selects the map directly.
  Session setup supports 0–10 configured bots per team in addition to human capacity.

## Bots

Opt-in only: ordinary hosting has none. Bots share combat, team, scoring and respawn
rules. Modes: stationary **Target**, **Movement** only (never fires), **Patrol/Combat**.
Movement bots run server-only staggered 22s posture cycles and use normal movement
intents, with bounded local obstacle searches (12 directions, 7m, every 2s). Smoke
does not affect bot vision. Stationary targets keep team, skin and start across respawns.

### Aim tracking laboratory

In Development and Shipping, choose **Play Offline → Map → Aim tracking lab**
just below **Depot · Reference**, then **Start Match**. The lab has a fixed layout
and one target, so the map and bot settings are hidden. On Mac,
`scripts/aim-tracking-lab.command` launches it directly. It runs above Depot
in standalone play only and stays out of the multiplayer map catalog. The player starts at
the centre of a clear arena; one enemy follows a 10m circle, alternates 8s of running
and 8s of sprint intent, and jumps every 2.5s. It uses ordinary acceleration, air
control, stamina, damage and the configured respawn delay. Each new life returns to
the circle, immediately vulnerable. The bot never fires. Round limits are disabled
inside the lab, and firearm reserves refill while magazines and reloads stay normal.
The player may move to compare their own running; F5 returns to the centre.

Launcher options: `-ERAimTrackingRadius=5` (5–20 metres),
`-ERAimTrackingMode=run` or `-ERAimTrackingMode=sprint` (otherwise alternating),
and `-ERAimTrackingNoJump`. Sprint-only intent still obeys stamina and retries each
16s cycle. The development overlay displays actual speed, lives, frame-time median/p95 over the
last half-second, and current mouse sensitivity. Use **Esc → Setup**
to adjust sensitivity without changing the route.
The lab does not override mouse or graphics preferences.

For fluidity comparisons, keep radius, movement mode and graphics fixed and
monitor frame-time spikes while tracking and moving. The automated `--linear`
test uses a temporary legacy profile with 50% sensitivity. It sends a diagonal
through the controller's mouse axes, checks the angular distance, reverses it
in 16 steps and checks every increment and the frame after release. It then
compares controller and camera angles for single counts, pauses and reversals
on each axis. A final horizontal pass uses minimum sensitivity and scales the
injected counts by 10/90 to simulate high zoom. See `ER_TRACKING_FINE` in
`Saved/Testing/aim-tracking-*-linear.log`. Automatic tracking pauses during
the check. Injection starts at the player controller and bypasses the device
and OS. It cannot establish mouse feel.

The `--clicks` replay uses an isolated sniper profile and mouse events on
both axes. It tests running and sprinting at both zoom levels without jumps.
After actor updates, it queues a click when the camera axis is within 3 cm
of the animated head centre. The next frame checks the actual hit bone,
origin and pre-spread direction. `--render` captures the scoped frames in
`Saved/Testing/TrackingClick<shot>-<fps>.png`. Capture readback can stall
the next tick, so measure timing separately without rendering. Neither
mode measures physical display or mouse latency.

On macOS, run `python3 scripts/test-aim-tracking.py --presentation --fps 60`
with the standalone window visible and the screen unlocked. Repeat with
30 and 144. The argument sets a cap. Metal may present fewer frames.
The probe holds the view still while the bot crosses the reticle and
injects a mouse press based on the last presented pose. It reports median
and p95 times from the pre-actor tick through drawable acquisition to
Metal presentation, excluding the first two seconds. A zero presentation
timestamp is discarded. This does not measure hardware mouse or panel delay.
For a development control run, add `-ERCompareCurrent` to the game arguments
alongside `-ERLabTiming` to use the current simulation pose.

In rendered Mac games, including standalone practice and network play, the
local game window uses two Metal drawables and disables `r.OneFrameThreadLag`
during play. The game restores the setting on exit. See [WEAPONS.md](WEAPONS.md)
for view selection, server validation and timing limits.

## Movement

| Action | Value |
| --- | --- |
| Capsule | 185cm standing, 68cm wide, eye 170cm; half height 92.5, crouched 62.5 |
| Walk (Shift) / run / sprint | 7.5 / 14 / 25 km/h |
| Crouch / crawl / posture transition | 150 / 82.5 / 67.5 cm/s |
| Ladder, light item / heavy weapon stowed | 216 / 270 cm/s |
| Rock climbing | 144 cm/s, two thirds of the slower ladder speed |
| Stamina | 15s of sprint, 20s full recovery from empty, also while running |
| Auto step / vault / climb | 30 / 80 / 150 cm above current feet |
| Crouch / prone transition | 0.4s / 1.1s |
| Fall damage | On dry ground, safe through 3m and lethal from 11m by default. Each metre of water depth at impact subtracts 4m from the effective fall height. Damage bypasses armor and is applied by the server. |
| Drowning | after 30 seconds with eyes submerged, lose 10% of maximum health each second. Surfacing resets the timer. Damage bypasses armor and is applied by the server. |

Sprint: double-tap W within 300ms and hold, or hold E with W. Holding both keys
through the countdown or respawn starts a sprint as soon as forward movement is allowed. Partial stamina can be
spent by a fresh gesture, including releasing and pressing Sprint again while holding forward.
An active sprint continues through a jump and landing while forward and sprint intent
are held and stamina remains.
The server replicates both stamina deadlines and whether the sprint was interrupted.
The owner predicts changes and sends a sequence with each saved move. Only a matching
server response replaces that prediction. An interrupted sprint stays stopped even
when the client clock still trails the stop time.
Holding Walk or Crouch through the countdown or respawn applies that input when play resumes.
Hold Ctrl/C to crouch, double
tap to latch prone, press again to rise; prone entry passes through crouch before
lowering to the floor. Standing waits for ceiling clearance. Forward
input vaults; Space+forward climbs, also while airborne. `FindLedge` handles parapets
down to 20cm wide. When forward input targets a valid ledge within the ready
weapon's reach, long weapons lower for the approach. The body closes the gap
with normal collision before starting the mantle.

Prone reserves a horizontal body footprint before lowering. Movement sweeps that
footprint as well as the central capsule; turns sample intervening orientations
to stop the head and feet entering nearby cover. These checks run on the predicted
owner and authority paths. The torso supports the character on ledges. Feet trailing over a sill
cannot hold the body up after its centre moves past the edge. The prone camera and the server
viewpoint share the eye at the head end of the footprint. Weapon presentation checks are in [WEAPONS](WEAPONS.md).

Ladders use custom movement mode 2 (1 is mantle, 3 is the ladder-to-roof transition).
W climbs at pitches of −10° or higher and descends at −20° or lower.
Between those angles W holds position. S always descends, and Space detaches. Pistols, knives and hand grenades stay usable; other
weapons stow when their forward reach meets a nearby usable ladder, allowing
the approach before attachment, and return once clear of the ladder. Walls in front of
the ladder prevent this approach stow. Rungs must physically survive. On entry,
the capsule sweeps toward the rung line at a bounded speed before climbing. At the
top the capsule clears the landing height before sweeping inward.

Rocky rock climbing uses custom movement mode 4. Hold Space and move towards a
steep upward-facing rock surface to attach. W/S ascends or descends, and releasing
Space lets go. Walkable grades use normal movement. Vertical or overhanging
faces and the arena boundary are excluded. All equipment stays stowed while
climbing, including pistols, knives and grenades.

Traversal uses `UERMovement` and saved moves. `IA_Look` scalar is 0.18.
`ERViewMotion` integrates cosmetic camera bob over the step cycle and decays local
view impulses by elapsed time. The camera offsets leave controller and server aim
unchanged. Remote posture uses Unreal's smoothed mesh transform in exponential mode.
Apply relative posture offsets on replication and character tick, outside the proxy
simulation step where Unreal temporarily holds the mesh in world space.
FPS arms, weapon and muzzle flash render as FirstPerson primitives.
Stable capsule dimensions skip redundant collision and overlap updates; posture blending,
floor checks and ceiling clearance remain active. Weapons automatically stow against fixed
cover and return when space opens. Approaching another player keeps the weapon drawn.
Overlapping a neighbour’s weapon after a turn blocks further approach without pushing the player backwards.
The physical capsule retains Unreal's normal overlap recovery.

## Controls

**Setup → Controls** rebinds keyboard and mouse buttons, including alternate bindings,
and saves them locally in GameUserSettings. Assigning a used key swaps the two bindings.
The wheel is reserved for cycling items. Sprint and prone double taps follow the active
forward and crouch keys. The countdown guide, inventory and prone hint show the active keys.

Mouse movement is linear at a given sensitivity and zoom level. The game applies
no mouse acceleration or smoothing. **Setup → Mouse sensitivity** adjusts the
multiplier on both axes. Saving keeps the selected sensitivity and removes the
obsolete acceleration key from older profiles.

Defaults: WASD, mouse, left click fire, right click scope (with a hand grenade: left click
overarm throw, right click underhand throw at half speed; see [EQUIPMENT](EQUIPMENT.md)), Space jump/climb/respawn, Shift walk,
double-tap W or hold E sprint, Ctrl/C crouch and prone, R reload, 1–8 / F / G / H or
wheel select (the wheel has a 250ms quiet period), Tab scoreboard, Esc menu, P screenshots,
X weapon flashlight. It starts on when a player spawns in a night match. The narrow
20m cone follows the equipped firearm, pauses while the weapon is stowed and has no dynamic shadows.
P saves the visible game viewport and HUD as `screen.png`, plus front, right, left,
back and top PNGs of the possessed character at the viewport resolution. The screen
capture uses the visible pixel bounds of the rendered window. External views render over successive
frames with the main view's resolution scaling and post-processing. LDR capture
targets use linear storage with explicit display gamma to avoid a second sRGB
encoding when writing the PNG. External views use the character facing at P,
without moving the gameplay camera. Front, back and front-quarter cameras are 3m
above the ground; right/left sit at +/-60 degrees from the front (120 degrees apart).
Top is 10m above the ground, aimed vertically at the character center, with the
character facing from right to left in the image. Nearby geometry can obscure the
views. Each set has a unique folder under `Saved/Screenshots`;
a local on-screen message shows its absolute path and reports incomplete saves.
Menus, HUD and labels are English; the language is forced at GameInstance init.

## Server settings

**Gameplay settings**, available before starting a local match or hosting a server:
categories, basic/advanced fields, per-value
resets, Standard reset and named presets. Saved in GameUserSettings under
`RespawnAndRage.ServerRules`, `.ServerPresets`, `.ServerPreset.<name>`. Dedicated and
direct launches can set `[RespawnAndRage.ServerRules]` in Game.ini:

```ini
Move.Sprint=24
Smoke.Radius=6
Weapon.HE.ExplosionRadius=6
Weapon.HE.ProjectileSpeed=12
Weapon.Smoke.ProjectileSpeed=12
Kit.rifleman.offense.HE=3
```

Starting a session copies the draft to an immutable snapshot, which `AERGameState::
ServerRules` replicates. Weapons derive private effective copies through `Tuned()`;
authored assets stay untouched. Kit values are final carried quantities. Client saved
preferences never apply to another server. Configuration exposes existing mechanics
only; it adds no slots or systems. Material rules travel in the cell descriptor.

Hosted and dedicated servers roll the lighting when loading an outdoor map. See
[MAPS.md](MAPS.md#outdoor-backdrop) for the probabilities.

The lobby displays the map budget for the current human roster. The team-size budget
is carried into map rotation. See [MAPS.md](MAPS.md).

## Gameplay messages

`Config/GameplayMessages/respawn-and-rage-gameplay-messages.en-US.json` is the owner's
catalog, preserved byte for byte (72 events, 720 variants). `UERGameplayMessages` loads
it and dispatches the 40 connected events; the rest need extra telemetry.

Every death is also broadcast to all players through the reliable multicast
`AERGameState::MulticastKillFeed` (names, teams and weapon catalog key by value) for the
HUD kill feed: see [HUD.md](HUD.md).

Every confirmed kill sends a private reliable RPC to both players, bypassing
cooldown and priority. Teamkills, self-inflicted and unattributed deaths are labelled.
Canvas shows up to three confirmations for 6s plus one bonus toast, top left, silent.
Runtime durations double the catalog values. Shuffle bags use a separate RNG, per
player/event/audience. Thresholds keep the catalog suggestions: 40m longshot, ≤10HP,
5/10/15/20/25 streaks, four unanswered kills, 4s rapid chain gap.

The death camera starts after the lethal beat ([WEAPON_TUNING.md](WEAPON_TUNING.md)), then moves
from above the body toward the killer, zooming 90→60° and framing the killer at about 65% height,
using a swept sphere that includes the clearance margin. On contact the camera can
slide along the surface and resumes its approach when the path clears. The camera and
killer label track the same visual centre as the smoothed character, excluding the
skin and posture offsets. This is purely cosmetic.
The HUD shows the killer's name and health and armor vitals icons in one row above the
killer's head ([HUD.md](HUD.md)).

## Original scope

Excluded unless requested: equipment pickups, corpse loot, matchmaking, health regeneration,
automatic respawn, bomb or capture modes. Competitive balance needs real playtests.

## Verify

| Change | Run |
| --- | --- |
| Any gameplay | `test-network.py`; add `--accuracy`, `--skins` as relevant |
| Movement, posture, stamina | `test-movement.py` (`--posture-only --render` and `--stamina-lag --render`), `test-player-mechanics.py` |
| Control bindings | `test-movement.py --remapped-controls`, `test-hud.py --render --countdown` |
| Mouse sensitivity | `test-lobby.py --settings` checks profile migration and persistence. Inspect Setup with `test-lobby.py --gallery`. |
| Server settings | `test-server-settings.py` (`--regressions`, `--network`, `--render`) |
| Lobby, rotation, capacity | `test-lobby.py`, `test-round-rotation.py`, `test-capacity.py`, `test-admission.py --bots`, `test-session.py` |
| Skull Hunt | `test-lobby.py --skull-hunt` or `--ballot-gallery` for Metal screenshots |
| Bots | `test-bots.py`, `test-bot-loadouts.py` |
| Aim tracking lab | `test-aim-tracking.py --linear` or `--clicks` with `--fps 30`, `60` or `144`. Add `--render` for Metal captures or use `--presentation` for visible Mac timing. Native tests include `FDM.Input.MouseResponse` and `EclipseRecoil.Player.ViewMotion`. |
| Messages | `test-gameplay-messages.py`, `test-network.py --render` |

`test-network.py` checks motion between sparse updates, transient mesh displacement
and camera alignment while the killer strafes. Prone footprint, clearance contacts,
thin walls and death camera regression: native
`EclipseRecoil.Movement.BodyClearance`; floor and weapon contacts across all skins:
`test-world-poses.py --prone --wall`.
