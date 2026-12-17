# Equipment

Loadouts and utility: grenades, launcher, smoke, Claymores.

**Code:** `ERLoadout`, `ERGrenadeBallistics.h`, `ERGrenadeExplosion`, `ERSmokeCloud`, `ERClaymore`; quantities in `Config/DefaultGame.ini`.

Preset shortcuts are 1 for knife, 2 for pistol, 3 for SMG and 4 for the equipped
primary. An absent secondary has no shortcut action. F, G and H select utility.

## Loadouts

Five stable presets, each with `gunner`, `offense`, `defense` variants, resolved by
`ERLoadouts`. `Config/DefaultGame.ini` holds base quantities and skin names; native
fallbacks must match. Rifleman/Offense is the safe default.

| Preset | Alpha skin | Omega skin |
| --- | --- | --- |
| breacher | Wraith · Assault (1) | Drongo · Jackal (1) |
| rifleman | Belica · Arctic Patrol (6) | Drongo · Raider (0) |
| marksman | Wraith · Patrol (2) | Gadget · Mechanic (6) |
| sniper | Wraith · Officer (0) | Gadget · Patrol (7) |
| grenadier | Belica · Armored (8) | Gadget · Field Engineer (8) |

The resolver doubles carried totals: firearm loaded counts stay, extra rounds go to
reserve; utility stacks double directly (offense 4 HE + 2 smoke, defense 4 smoke +
2 Claymores, gunner none). Config values are base quantities, not doubled ones.
Inventory and skin resolve together at spawn; the menu reads the replicated server
catalog, and Apply affects the next spawn only. `?ERLegacyArsenal=1` and
`ERFullArsenalTest` are explicit test fixtures, not play modes.

## Grenades, launcher and smoke

- HE and launched HE: 140 peak, full through 2m, quadratic to zero at 6m, three
  WorldStatic exposure samples against intact cover. Armor absorbs per `ArmorRatio`.
- Fuse 3.5s from press for all hand grenades and launcher rounds; they bounce and
  tumble (server bounce .18–.25, friction .4). Cooking can detonate in hand; death drops
  live ordnance. Launcher fires `AERWeapon::LauncherLobDegrees` (12°) above aim, 1750cm/s; scope multiplies horizontal
  speed ×1.5. Contact with a pawn: launched HE deals 25% base damage once per target.
  Remote clients interpolate the visible grenade's position and tumble between
  replicated updates. The replicated root and shot target stay at the received
  position; flight, collisions and fuse timing are simulated on the server.
- Hand throw (`ERGrenadeBallistics`): `normalize(aim+Z*.35)*ProjectileSpeed`
  with horizontal ×1.2, scaled by `1+.2*clamp(pitch/45,-1,1)`, then character velocity
  added. Right mouse button cooks and throws underhand at half the configured base speed.
  Left mouse button cooks and throws overarm at 11/12 of the configured base speed.
  The client sends only the mode; the server picks speed and origin. Origins are yaw-relative
  from the eye (`AERProjectile::ThrowHandOffset`:
  overarm `(-14,24,-4)`, underhand `(12,22,-35)`), swept against cover; the held grenade and
  the world-mesh throwing arm follow the same point. The first-person right arm stays hidden
  while cooking. Bots never select hand grenades.
  The Standard setting of 12 m/s gives HE and smoke 11 m/s overarm and 6 m/s underhand
  before those trajectory modifiers. Set the base speed in their respective categories in
  **Gameplay settings → Show advanced settings → Launch speed**, or use the
  [server rules](GAMEPLAY.md#server-settings).
- Armed fuse projectiles have a query-only `ShotTarget` (6cm thrown, 12cm held). Only
  positive server bullet damage detonates them. Blasts chain through an explicit
  server path with each hop's intact-cover snapshot.
- Structural blast is separate: radius 350cm, damage ×3 over the base profile.
  HE and launched HE shatter any destructible glass pane intersecting their damage radius,
  including panes behind cover.
- Smoke (`AERSmokeCloud`): server-owned, 24s lifetime, 2.2s growth, 4s fade, 4.4m
  radius, 4m height, 16×16×8 connected containment grid, four clouds. Team-tinted from a
  snapshot taken at arming. Bullets cut temporary wakes (2s recovery), moving ordnance
  smaller ones, blasts clear 400cm until expiry. Never changes aim, damage or bots.
  Containment watches collision chunk revisions intersecting the cloud bounds, including a
  conservative sweep margin. Distant damage does not rebuild the grid; local destruction,
  regeneration and room transforms invalidate it.

## Claymore

Fire starts a server 2.2s placement (deposit at 1.3s, rise at 1.6s), 65cm ahead of the
feet, blocking movement and selection. It is consumed once, on valid deposit.
Mines belong to the session PlayerState, survive death, arm after 2s, expire 60s
after arming, with no count cap. Trigger radius is `damage radius × TriggerPercent`
(8m × 37.5% = 3m), 60° sector, capped by the 3D blast radius, with collision-free
team-colored rays stopping at cover. Damage peaks at 300 HP with quadratic falloff
and extends through a 110° forward cone. Cover and armor still apply, so a fully
armored target at full health can survive near the edge of the activation sector.
A bullet hit or exposure to a damaging grenade blast detonates the mine, even
during arming. Other direct damage is ignored. Every detonation sends its position
and HE effect through a reliable GameState multicast, independent of the mine's
replication lifetime. It uses the HE burst, spatial sound and smoke clearing.
Grenade blasts use the same range and intact-cover checks as for
other grenades in the chain. Each Claymore blast can chain to live grenades and
other Claymores within its damage radius and forward cone, with intact cover
checked before damage. Surface loss disarms mines unless a detonation is already
queued. Logout, team change, round end and regeneration clear mines.
The structural blast uses the default HE falloff and material shielding, filtered
to the forward sector along the placement surface.

## Verify

`test-loadouts.py` (`--network`, `--render`, `--network --mines`, add `--mine-audio` for remote playback), `test-grenades.py` (`--combat`,
`--render --audio`). Native: `EclipseRecoil.Loadout.*`, `EclipseRecoil.Weapons.HandThrow`.
