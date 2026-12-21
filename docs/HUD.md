# HUD and minimap

**Code:** `ERHUDLayout.h`, `ERInterfaceStyle.h`, `ERVitalsHUD.cpp`, `ERWeaponHUD.cpp`, `ERDamageHUD.cpp`, `ERMatchHUD.cpp`, `ERMapBallotMenu.cpp`, `ERPlayerController`.

## HUD layout

All gameplay HUD and FPS sizes go through `ERHUDLayout`: reference 1280×720 coordinates as
viewport fractions, with `min(width/1280,height/720)` for isotropic text, circles and strokes,
without pixel caps, recomputed from the live viewport. Font: Teko SemiBold through
`ERInterfaceStyle.h`. Measure text before corner anchoring. Canvas only, no widget tree.

- **Vitals** (`ERVitalsHUD`): circular health, armor, stamina icons, 66 units with 4-unit gaps,
  16 sectors per icon (`round(fraction*16)`), 40-unit corner inset. Art in `Art/HUDVitals`.
- **Weapons** (`ERWeaponHUD`): replicated inventory only, bottom to top, with key labels,
  selected item in team tint, 33% opacity when spent. Count is `loaded / (loaded + reserve)`,
  utility total only, none for melee; amber while reloading.
- **Reticle**: ring of ammo dots that reads the real server cone plus replicated owner state.
  It indicates accuracy with a readability margin, not an exact boundary.
  The radius follows the cone by elapsed time. Each dot and shadow share vertices
  along their own inner and outer edges in the same translucent canvas batch.
- **Top centre**: blue Alpha score, neutral target, orange Omega score, timer; FPS and scene size
  in Teko 9 above it. Online clients show ping, RTT variation, packet loss and server frame
  period below the timer; pending destruction adds snapshot age. Synchronization shows
  verified-page progress before entering combat.
- **Pre-match countdown** (`ERMatchHUD`): "MATCH STARTS IN", the remaining seconds and the
  unlock hint stack above the reticle. The guide below it groups current bindings into three translucent panels
  with smaller Teko Light text;
  the inventory shows the exact shortcuts for the current kit. The scoreboard or respawn prompt
  takes precedence over the countdown. Combat notices give way during the countdown, and the top
  timer holds the full match duration until the match starts.
- **Kill feed** (`ERMatchHUD`): top left above the kill confirmations, up to five rows for 8s
  with a .6s fade: killer name, cropped weapon icon (`AERHUD::DrawWeaponIcon`, same art and
  crops as the inventory), victim name, both in team colours. TK marks teamkills and a skull
  with a red reticle marks headshots; deaths without a catalog weapon show FELL, DIED or KILLED. Rows involving the local
  player have a darker backing and a white edge. Hidden on the results screen.
- **Kill streak** (`ERMatchHUD`): a centred row at the bottom that appears at the second enemy kill
  in the same life and shows every kill in the streak. Headshots use the red reticle skull. The row
  clears on death or a new round and is hidden with the scoreboard. Both textures are assigned
  in `BP_ERMatchHUD` and imported by `scripts/setup_hud_kill_icons.py`.
- **Kill camera** (`ERMatchHUD`): one row above the killer's head with the name in team colour and
  the killer's replicated health and armor drawn with the vitals icons (`AERHUD::DrawVitalIcon`,
  same art and 16-sector rule, 30 units). It is kept below the top-centre score, timer and network
  status, and hidden if the killer dies.
- **Scoreboard** (Tab or in-place restart): two team panels side by side in the
  300–980 reference band, each with a team-coloured header (name, score), K/D/TK
  columns and rows sorted by kills then fewest deaths. Skull Hunt adds SKULLS and sorts by
  enemy skulls collected before the standard tie-breakers. The local player row is tinted, bots are
  tagged, and overflow collapses into "+N more".
- **Map voting** (`ERMapBallotMenu`) shows server-generated floor plans, names,
  dimensions, live vote counts and the remaining time. Blue and orange mark spawns.
  Click a card to select it or switch. The post-match version includes the result
  and a frozen, scrollable table for each team. F2 opens Combat Graph during voting.
  Back returns to the same ballot while its timer runs.
- **Combat graph** (F2 or the main and pause menus) shows archived match results and
  interactions between players. See [Match statistics](MATCH_STATS.md).
- **Inflicted damage**: red HP and green AP text under the reticle, up to five rows, 1s hold,
  .2s fade, attacker only. Rejected, zero and self damage are not shown.
- Damage arcs and edge flashes: see [WEAPON_TUNING.md](WEAPON_TUNING.md).
  Each drowning hit uses the red edge flash, including the fatal hit.

## Minimap

Top right, 30-unit inset, heading-up with a fixed 40m radius, centred 26m ahead of the owner
(owner at 65% of radius below centre). Terrain, fog, contacts and ticks rotate together each
frame from local controller yaw. A static mipmapped 1024px bird capture is taken after generation,
gated on the local geometry epoch; it shows roofs and ignores later destruction. Five drone icons
sit below it, plus fixed-bearing triangles for enemy and home spawn sides.
Skull Hunt drops use upright team-coloured skulls with dark outlines and eye sockets,
drawn behind players without a heading line. [Recon](RECON.md) controls visibility.
The frame, contacts and terrain use indexed canvas triangles with shared vertices.
Small markers subsample the cached unit circle according to their pixel radius.
A summed-area fog mask merges fully explored interior squares into larger quads.
Boundary cells retain clipping and feathering, and unknown cells stay hidden.

## Verify

`test-hud.py` (`--render`, `--render --weapons`, `--render --countdown`); the render gallery seeds
sample kill feed rows. The countdown option holds the countdown across all gallery viewports.
Use `--render --countdown-sprint` to verify that movement stays frozen and held forward plus
sprint starts a sprint when the countdown ends. Use `--render --countdown-posture` to verify
held Walk and Crouch at unlock. Native: `EclipseRecoil.Player.HUDViewportLayout`.
