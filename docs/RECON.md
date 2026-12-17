# Recon

Team vision, fog of war, drones and graffiti.

**Code:** `ERRecon.h/.cpp`.

## Recon

Owner-only `UERReconComponent` snapshots carry each team's 64×64 explored mask and currently
visible contacts: never derive enemy markers by enumerating client pawns.

- Server sight: living players and bots (120°, map extent), active drone (360°, 42m
  horizontal footprint), through real geometry. Contacts and snapshots update at 4Hz with
  two head/torso samples: sample player poses once and evaluate each target once per
  observing team; owner snapshots reuse the result without exposing the other team's
  visibility.
- A skull enters a team's snapshot only while a player or drone sees its centre.
  The server applies the same sight cone, range, geometry and smoke checks as for players.
- Terrain fog is traced in a slice on every server tick (`ExploreFog`): one grid pass per
  0.25s and at most one trace per two cells, never a whole pass in a single frame.
- Contacts expire on lost sight (1s HUD stale timeout); terrain persists within a round. Late
  join and respawn keep fog and stock; round reset or generation epoch clears them.
- Smoke hides sightings and new terrain by integrating 48 density samples along the ray, with
  optical depth 1 as threshold. Keep shader and `ReconDensity` coefficients aligned. Bot AI
  ignores this.
- Rooms disables launch cases and drones; player vision remains active.
- Each team has one indestructible Pelican case and five drones in total, including the first.
  An authorized bullet hit destroys a drone; replacement after 30s. Flight evaluates replicated
  parameters against server time. Case lid plays original FBX keys from `LaunchAt`.
- Five source fragments on each hit, capped at 24, WorldStatic only, cleared on epoch and exit.
- Graffiti: sparse team wall decals fade toward a 30% central exclusion, 36 per team.
  Drone underside carries the team emblem as an attached decal. The central area can have
  one Respawn & Rage logo flanked by two game icons on a single wall with room for all three.
  Central Building tries the main building first. `setup_central_branding.py` binds the
  decals to `BP_ReconDirector`.

Sources: S9 drone (blockv_lb), Pelican Case (polbrainstorm), CC BY 4.0, private in
`SourceAssets/ReconDrones`, runtime under `Art/Recon`.

## Verify

`test-recon.py` (`--automation`, default, `--render`), `test-team-graffiti.py` (add `--central-branding --seed 42` for the central wall). Native: `EclipseRecoil.Recon.*`.
