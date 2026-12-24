# Weapons

**Code:** `ERWeapon.h/.cpp` (`UERWeaponData`, `AERWeapon`, `AERProjectile`), `ERWeaponBallistics.h`, `ERShotTrace`, `ERShotHistory`, `EROperatorHitVolumes.h`, `ERShotEffects`, `ERWounds`, `ERWorldWeaponPose`, `ERLoadout`; fire entry point in `ERCharacter`.

## Add or change a weapon

**Number change only:** edit the owning value, then run its numeric setup script from
Rebuild. Worksheet rows are in [WEAPON_TUNING.md](WEAPON_TUNING.md); kit quantities in
[EQUIPMENT.md](EQUIPMENT.md). Nothing else below applies.

**New weapon:** slots are positional and hardcoded, so update all of these together.

1. **Source:** original and licence in private `Assets/weapons/SourceAssets`, credit in
   `Branding/Credits.txt`.
2. **Art and data:** add a profile in `scripts/import_sketchfab_weapons.py` and
   `bake_sketchfab_weapons.py`, which create `DA_<Key>` in `Weapons/Sketchfab`. Add it to
   `ReferenceArsenal` on `BP_ERCharacter`, through Unreal. Stats come from the worksheet JSON
   or from project values in that import script.
3. **Slot catalog:** `ERLoadouts::WeaponAssetName` and `WeaponName` in `ERLoadout.cpp` (arrays
   and the `I<11` bound); `Resolve` there if a kit carries it.
4. **Input:** `AERPlayerController::SetupInputComponent` and `SelectSlot`.
5. **HUD:** `ERWeaponHUD.cpp`: icon rects, `IconScales`, the `I<11` loop, key labels; art through
   `scripts/setup_hud_weapons.py`.
6. **Server settings:** the weapon ID list in `ERServerSettings.cpp`, with its `Group` label and
   the category branches below it.
7. **Key lists in scripts:** `presentation_labels.py`, `scope_profiles.py` when scoped,
   `setup_world_weapon_pose.py` for firearms, `setup_empty_trigger_audio.py`,
   `prepare_audio_pass.py` plus a palette ([AUDIO.md](AUDIO.md)).
8. **Grips:** `retarget_weapon_hands.py`, `fix_weapon_muzzles.py`, and the firearm key list in
   `setup_fps_support_elbow.py`.
9. **Checks that count slots:** `verify_sketchfab_weapons.py` (`complete_ten_slot_catalog`),
   `ERLoadoutTests.cpp`, `ERServerSettingsTests.cpp`.
10. **Docs:** the Arsenal table below.

Slot order is serialized in saved preferences: append, never insert.

## Arsenal

| Key | Label | Data key | Stat source | Damage | Cycle |
| --- | --- | --- | --- | ---: | ---: |
| 1 | Knife | Knife | project | 40 base | 0.5s |
| 2 | Pistol | Pistol | `deagle` | 53 | .225s |
| 3 | SMG | SMG | `mp9` | 26 | source |
| 4 | Shotgun | Shotgun | `xm1014` + override | 20 × 12 pellets | .35s |
| 5 | Assault Rifle | Assault | `ak47` | 36 | source |
| 6 | Marksman Rifle | Carbine | `scar20` | 80 | source |
| 7 | Sniper Rifle | Sniper | `awp` | 115 | 1.455s |
| 8 | Grenade Launcher | Launcher | project | 140 peak | .5s |
| F / G | HE / Smoke | HE / Smoke | project | [EQUIPMENT](EQUIPMENT.md) | .8s |
| H | Claymore | Claymore | project | [EQUIPMENT](EQUIPMENT.md) | |

Labels come from `scripts/presentation_labels.py`; data keys, asset paths and saved IDs
stay stable. Model names belong only in source credits. Each slot keeps independent ammo
and cooldowns; holstering cancels fire and reload. Ammo, zoom, melee and explosive values are
project choices in `scripts/import_sketchfab_weapons.py`, and
`weapon_gameplay_overrides.py` applies the Shotgun override after reference data.

Worksheet source: owner-supplied CS2 workbook dated 2026-03-18. The original XLSX is
private in `Assets/weapons/SourceAssets/References`; public exact values and cells are in
`docs/references/cs2-weapon-ballistics-2026-03-18.json`, extracted read-only by
`scripts/extract-weapon-ballistics.py`. The workbook defines values and envelopes, not
CS2 seeds or spray paths: never claim CS2 parity.

## Damage

- Bullets: server anatomical traces with a 2cm edge tolerance, used only if no exact body
  intersection exists on that target. Exact hits retain their anatomical zone. The Tactical Operator uses
  bone-local convex volumes in `EROperatorHitVolumes.h` for direct weapon traces.
  The bounds approximate the animated LOD0 silhouette including the helmet
  and shoulder clothing. The server clips segments against 13 pairs of
  planes and checks rounded edge contacts against the same distance limit.
  The physics asset supplies the transforms and remains the fallback for
  other meshes and unlisted bones. Ragdoll shapes and movement are independent.
  `UERPostureMesh` pushes its procedural pose to the physics bodies and records server poses.
  In rendered Mac games, trigger presses use the most recent Metal presentation
  before the input event. Held fire refreshes the sample each frame. Other
  platforms use the last completed game tick as an approximation. This applies
  with or without optics. Local bullet queries use that sample's world time.
  The network move carries an optional reference to the movement stamp of that
  frame. Both peers must use the same move format. The server looks up an exact
  match among the pawn's last 64 accepted moves, checking age on both clocks,
  selection revision and zoom. For a missing sample, the server can interpolate
  the two surrounding accepted views within 150 ms of movement time and the
  same 200 ms receipt window. Selection or zoom changes, large turns and large
  position changes disable interpolation. It never extrapolates the camera. It uses its own control rotation history, current
  eye position, recoil and aim punch. No client aim vector or hit result is sent.
  Remote bullet history starts at RTT/2 plus server receipt age. A moving
  character replicates the server snapshot time and a byte representing
  upper-body displacement along travel. The client estimates motion time
  from the rendered mesh's displacement relative to the replicated capsule.
  It derives longitudinal acceleration from successive distinct snapshots,
  discards acceleration across gaps over 200 ms and bounds extrapolation at
  a braking stop. The projection is limited to 100 ms back or 160 ms ahead.
  During hard braking on the ground the client also limits forward mesh
  travel to the estimated stop along the last velocity. The limit is reapplied
  when posture presentation rebuilds the mesh transform. It leaves capsule
  movement, animation playback and server collision unchanged.
  For visible runners at near-constant speed, the difference between the
  rendered and replicated upper-body displacement refines timing by at most
  15 ms.
  The presented frame carries one median scene time across moving proxies.
  The server requires a validated view. Extra rewind is limited to
  50 ms. The server can reduce rewind by 50 ms or up to the accepted move's
  receipt time when that is later. With a valid receipt inside history, projections up to
  33 ms ahead or 67 ms beyond the oldest frame saturate at the history
  boundary before applying the same correction limits. Missing or more
  distant projections fall back to the receipt estimate. The total rewind remains
  capped at 200 ms. Individual animation phases, reversals and packet jitter
  can still produce visible differences.
  Projectile launches use the selected aim and keep their flight time. Timed
  throws and placements retain their separate input paths.
  Wounds map the historical contact back onto the current bone.
  Queries transform rays into bone space without moving live bodies. History
  resets across mesh changes, death and large teleports; missing history falls back to current
  bodies. A bounded ring retains pose allocations, and a synchronous cartridge shares its target
  list and interpolated poses across view, pellet and penetration queries. Alive state and current
  cover are rechecked for each ray, including the actual edge contact point; penetration retains
  its shared HP budget. A remote trigger runs after its accepted move and its transforms are
  flushed, so the shot uses that move's view. Range attenuation
  `damage * RangeModifier^(distance_cm/1270)`. Hit zones on skeletal bodies: head 4
  (deagle 3.9), stomach 1.25, chest/arms 1, legs .75. Fractional damage is preserved.
- Armor: `ArmorRatio/2`, consuming half the prevented damage. Legs bypass armor; head uses
  replicated `Health.bHelmet`. Starting armor 100.
- Cover: each crossed cell subtracts its **current HP** from one shared bullet damage budget,
  stopping at zero or surviving/indestructible cover. Residual damage then gets distance,
  zone and armor once.
- Knife: server anatomical trace with cover, 160cm reach, 0.5s cooldown. Base 40; head/neck
  80, torso 40, limbs 25; +20 on head/neck/torso from the rear 120° ground sector.
  Unknown bones keep 40 with no rear bonus. The server checks current bodies along the
  reticle first. On a miss it samples 4° and then 8° around that line, keeping the nearest
  visible contact on the first successful ring. Each sample respects cover and the central
  obstruction distance. A swing applies damage once.
- Tracers: every authorized bullet shot uses server endpoints. The first-person streak
  travels along a fixed world-space path, starting from the muzzle sampled at prediction
  when available. Third-person segments stay fixed with a speed-dependent gap, shortened
  for close impacts.
  The shot multicast carries up to 16 pellet endpoints. Audio, recoil and the brief muzzle
  flash stay one event per cartridge. Rockets and thrown utility stay physical.
- Decals: 128 marks, 20s, on surfaces only. Player wounds are replicated bone-local state
  (32 marks) copied to the corpse; health loss uses four wound PNGs, armor-only damage
  four fabric tears. Weapons and Claymores reject decals at runtime.

## Scopes

Only Assault (iron), Carbine and Sniper (optical) opt in through `ScopeMode`. Right click
toggles; optical cycles 40/10/off FOV. Launcher has iron-style ADS at 75 FOV.
Iron aim moves the complete FPS rig over .2s, smoothstepped, with integration capped at 50ms.
Assault and Launcher hold the gun low (`iron_sight_drop`) with its barrel converging on the
screen centre, leaving the reticle clear; Assault also sits closer (`iron_sight_eye_distance`).
Optical rifles hide the centre reticle, keeping the ammo ring. While an optic is up, bullets
leave from the eye along the scope axis with no muzzle obstruction check, so near cover that the
scope looks past cannot stop them; every other shot starts at the hip muzzle. Carbine keeps zoom after
shots; Sniper unscopes (`bUnscopeAfterShot`). `scope_profiles.py` preserves values through
setup scripts.

## World poses

Third-person firearms use `ERWorldWeaponPose`: per-weapon absolute scale and geometry-derived
palm contacts, independent of the FPS rig and of damage, muzzle and spread data.
Scales: Pistol .92, SMG .92, Shotgun .90, Assault 1.0, Carbine .95, Sniper .78, Launcher .95.

Long guns: stock passes under the upper arm at half shoulder span minus 1cm; chest 30°
neutral / 15° ADS plus clavicles 25° / 30°, neck counterturned; two-hand bounded IK on all
20 skins, with the elbows bending low and close to the body. Left palm on the guard underside,
wrist yaw 60° toward the muzzle, palm normal +Z.
The Launcher instead seats the left palm on the left flank of its vertical foregrip, facing it,
with the fingers leading across the front. The left forearm must align with the palm's long axis. `FERTeamAppearance.
WorldSupportPalmOffsetCm` is a per-skin correction.
The pistol world pose uses the first frame of the recovered original sequence.
`setup_pistol_world_source_pose.py` extracts both palm frames, elbow bend directions
and normalized ready reach. The right arm follows the source pose and obstacle
tuck. The free left hand rests by the hip when standing and beside the chest
when prone. Its palm follows the forearm and its fingers curl loosely at rest. Use `test-world-poses.py --pistol`
to check this pose on all 20 skins.

`setup_world_weapon_pose.py` updates only the seven firearm presentation profiles.
The server and headless peers refresh these bones every frame (hit bodies, probes); a rendering
client refreshes a remote pawn's bones only while it is drawn, and its pose still ticks.

Items without a reference pose (knife, hand grenades, Claymore) share a two-hand aim base clip.
`UERPostureMesh` carries them one-handed instead: right hand in a low guard ahead of the ribs with
the authored wrist rotation, so the grip on `HandGrip_R` is unchanged, and the empty left arm
relaxed at the hip. The carry fades out with the prone blend; the grenade throw pose applies on top.

The FPS rig uses the camera's separate FirstPerson scale. Prone carry
keeps the stock at shoulder height and changes the elbow bend pole. During prone optical ADS,
the head faces along the sights and the rear ocular follows the same line as the player’s view. The prone torso
and per-mesh ground clearance are described in [CHARACTERS](CHARACTERS.md). These cosmetic
queries do not change shot direction or authoritative muzzle obstruction checks.

### Cover and players

A held weapon never stops movement and stays usable against walls and players: firing, aiming and
reloading continue, and the authoritative eye-to-muzzle sweep decides what a shot hits.

- **World pose:** `UERPostureMesh::RetractWeapon` always keeps the gun parallel to the aim. It lifts a long
  gun over low cover when that line is free. Otherwise the gun slides back: the stock passes under the arm,
  the chest turns, and the hand stops 10cm behind the shoulder (a pistol stops beside the chest).
  A longer gun ends inside the cover. The model is shortened about the grip, by at most 40%, only as far as its
  muzzle would leave the far side. `test-world-poses.py --wall` checks this against a 10cm wall.
- **First person:** the rig pulls back and dips; the offset fades out with iron sights.
- **Knives, grenades and Claymore** have no fitted pose, so other players do not see them while they overlap cover.
- **Launcher:** `UERMovement::IsLaunchObstructed` refuses the shot when cover on the aim line is within
  the weapon's reach. The reticle turns amber. Players do not count as cover here.

Ladders, climbable rocks and mantling still stow weapons, see [GAMEPLAY](GAMEPLAY.md).

## FPS presentation

Player trigger intent travels with saved movement: a persistent press counter and held state
recover a lost press/release and preserve a tap whose press and release occur in one frame.
The press also captures its inventory slot and server selection revision. A delayed press cannot
fire a different weapon or survive switching away and back; rejected presses are still consumed.
A press or held trigger can reuse a vacant old-move slot to retransmit the
unacknowledged movement shown on screen. This never displaces a pending or
important move, and the same server movement validation applies.
Move combining preserves input edges, important moves are retransmitted, and accepted counters
ignore duplicates and stale sequences. Bots and development callers retain authority RPC entry points.

The owning client immediately predicts bullet sound, muzzle flash and firing animation, bounded by
known ammo and cooldown. With a visible flash and a tracer on every shot, it also draws a short
cosmetic streak along the rendered barrel. The confirmed streak reuses that muzzle position and
continues toward the server endpoint. Prediction does not change ammo, smoke cuts, hits, damage or
worksheet recoil. A press/shot identity deduplicates the accepted multicast and an owner-only
replicated acknowledgement; this acknowledgement can recover the last presentation when a multicast
is lost. Automatic acknowledgements may coalesce. Rejection, release, reload, weapon switching,
death or pending map readiness stops ongoing prediction. A rejected prediction can already have
played a cosmetic event; authority remains the source of actual shots.

Bullet flashes combine an elongated core and two uneven jets. Length, jet rotation, duration
and warm light color vary per shot using a cosmetic random stream. One short-range point light
per shooter lights the weapon and nearby surfaces and fades with the flash.

The rig lives in `Characters/FirstPerson`; skin forearms come from `Teams/{Alpha,Omega}/
FirstPerson`. Component transform `(-11.2263,1.4908,-159.9167)`, yaw -90, scale 1. Grip data lives
in project-owned weapon data and poses, never edited in source meshes.

Hand clips must hand over to the idle pose without a jump. The support arm bends toward the idle
elbow in every fire and reload frame (`retarget_weapon_hands.py`), and `setup_fps_support_elbow.py`
re-solves saved `A_<Key>_Hands_Fire/Reload` clips that way, fading out any start or end residual
of either hand. It saves only those clips, after a backup in `Saved/FPSSupportElbowBackup`.
The pistol reload is generated by `setup_pistol_source_reload.py` from the recovered
`OriginalPreview/...Original_Reload` sequence (source frames 13–83 at 30fps).
`A_Pistol_Hands_SourceReload` uses our shared FPS skin rig, source elbow poles and
finger articulation, with anatomical length fitting. The weapon root is matched to
the original animation through the existing grip attachment; mechanical reload and
hand motion remain synchronized. The left palm follows a contact point measured
on the magazine mesh during the source carry. Transferring that point through the
source wrist and animated magazine preserves the original approach and release.
The reload encodes shoulder travel on the hidden clavicle so the rig can retain
its fixed upper-arm translation during gameplay. The setup verifies the
palm-to-magazine gap on compressed poses with runtime retargeting enabled.
Backups and measurements are in `Saved/PistolSourceReload`. The idle/fire setup
preserves this reload.

The pistol's first-person ready pose uses the first frame of the original sequence.
Run `setup_pistol_source_reload.py` with `-ERSetupPistolSourceIdle` to generate
`A_Pistol_Hands_SourceIdle` on the shared skin rig. It fits both arms to the
source elbow directions and aligns the support palm to the original grip, using
the pistol's existing right-hand attachment frame. This mode verifies the
compressed pose with gameplay retargeting and protects both reload packages
and references. The backup and fit report are in `Saved/PistolSourceIdle`.

The `-ERSetupPistolSourceFire` mode uses the matching source firing frames for
the arms and checks their transitions into the ready pose. The mechanical firing
clip retains its existing timing. `apply_manual_pistol_grip.py` respects both
source poses. `open_pistol_grip_editor.py` and
`open_pistol_reload_start_editor.py` provide isolated editing copies.

The knife uses a user-set manual pose (`ERKnifeManualGripApproved` metadata,
`apply_manual_knife_grip.py`), FPS scale .65, and takes precedence over all automatic fitting.
Its final pass, `setup_knife_outer_fingers.py`, shifts the right ring and little
knuckles toward the pommel and relaxes their proximal joints on the shared FPS rig.
It uses the baseline wrist and its matching palm attachment at rest and the archived
wrist track through the stab, keeping the handle aligned to the palm. The final index
joint is capped at 65 degrees from bind to avoid folding its tip over the glove.

For the operator forearms, run `scripts/setup_operator_fps_grips.py` in the Unreal
Python commandlet after rebuilding either source pose. It bakes the glove fit in
`operator_fps_grip_fit.json` onto the knife ready/stab and pistol ready/fire/reload
clips, then assigns the corresponding `A_*_Operator_*` sequences to the two weapon
data assets. The pistol is held in the right hand. Its left arm is visible in first
person during the original reload. Its FPS right wrist has a pistol-specific
scale and orientation fitted to the animated glove. The hand scales about its palm socket.
The ready, fire and reload clips fit the four finger rows from the HE idle pose to
the pistol's narrower grip. Each row has its own knuckle and fingertip fit. The
thumb follows the pistol source animation with a local correction at each joint.
The right forearm tracks the line from the wrist to the two central knuckles on the
fitted glove through ready, fire and reload. A small contribution from the HE idle
direction keeps a slight bend at the wrist. For both weapons, the right
forearm follows the glove opening with a per-weapon sleeve width. The knife
retains its authored wrist position and rotation through the ready and stab clips.
Its palm offset is specific to the knife. The four finger rows wrap around the
handle using both metacarpal and finger rotations. The setup checks the weapon
and left wrist trajectories on every compressed frame.

For HE and smoke, `scripts/setup_operator_grenade_grips.py` bakes separate
right-finger rotations into the operator idle and fire clips. Each prop
has its own first-person palm offset and thumb curve fitted to its outer surface. The world model uses the shared grip
transform from the weapon data asset.

## Rebuild

`bake_pistol_original_preview.py` and `setup_pistol_original_preview.py` recover a
combined source-arms/weapon preview in `Pistol/OriginalPreview` from the private
`bd896.../original/source/arms@beretta.fbx`. The original full sequence (frames
1–265) and reload (13–83), at 30fps, use their own skeleton and materials. The
preview does not change gameplay references; the bake checks deformed vertices
against the source and the import protects existing package hashes.

`setup_muzzle_flash.py` updates the owned additive flash material used by the character
Blueprint, with a backup in `Saved/Testing/MuzzleFlashBackup`.

The SMG bake excludes the loose `Pmag_2` reload prop and helper cube, retaining
the inserted `Pmag`. After baking only SMG, `setup_smg_mesh.py` updates its V4
mesh with a backup and protected-package hash checks, preserving clips and data.

Numeric tuning: `setup_weapon_hit_zones.py`, `setup_weapon_accuracy.py`,
`setup_weapon_recoil.py`, `setup_grenade_combat.py`, `setup_scopes.py`. Each saves only owned
data. `import_sketchfab_weapons.py` is the art import; do not rerun it for tuning. Keep
each model's licence, including Milkor's CC BY-NC. Sources: private
`SourceAssets/SketchfabWeapons`, runtime `Weapons/Sketchfab`.

`scripts/setup_retire_weapon_imports.py` audits superseded Sketchfab revisions
and the Milkor materials specific to them. With `ER_RETIRE_WEAPON_IMPORTS=1`,
it archives the candidates and removes only packages whose referencers are
also in the removal set.

Run `scripts/setup_milkor_texture_sources.py` after reimporting the Milkor.
It resizes the imported texture sources to 2K in place and verifies an archive
of the original packages. The texture paths and build settings are preserved.

## Verify

Always `test-reference-weapons.py` (`--render` for viewmodels), then as relevant:
`-ERFPSPoseGallery` on a standalone `?ERFullArsenalTest` map (idle, scrubbed fire and reload frames
and iron aim per slot, written to `Saved/Testing/FPSPoses`),
`test-arsenal.py`, `test-scopes.py --render`, `test-world-poses.py`, `test-network.py --shot-feedback`,
`test-hit-fidelity.py` (rendered figure against hit bodies; `--lag 0 25 50` for two-peer shot timing).
Native: `EclipseRecoil.Weapons.OperatorVolumes`, `EclipseRecoil.Weapons.ReferenceBallistics`, `EclipseRecoil.Weapons.ShotHistory`. Saved assets: `verify_sketchfab_weapons.py`.
Transport: `EclipseRecoil.Network.FireInput`, `EclipseRecoil.Weapons.ShotContext`,
`test-hit-fidelity.py --fire-input --lag 0 50 100`, and
`test-hit-fidelity.py --fire-input --lag 50 --jitter 20 --loss 5 --client-fps 20`.
Use `python3 scripts/test-hit-fidelity.py --zones` for front, side, diagonal
and rear silhouette checks. `Saved/Testing/HitZones/zones.csv` counts 2 cm
grid cells. Head and neck visibility is approximated by at least 50% combined
skin weight at the nearest triangle. The trace uses the production edge
tolerance. Center is the rounded centroid of the visible head and neck,
left blank if it falls outside the mask. Core cells are the last nonempty layer after repeated
eight-neighbor erosion of the visible head. The top gap compares the two highest rows,
which may be in different columns. Shoulder counts use visible non-head
surface points within 14 cm of either upper arm joint. The `shoulder_legacy` column
traces the same points against the physics asset with the same margin.
These are geometry checks without weapon occlusion, material opacity, world cover or network delay.
Use `test-hit-fidelity.py --presentation --lag 30 --client-fps 20` with the Mac
client visible to compare displayed frames with accepted movement references.
Use `--visible-target --lag 30 --client-fps 20` to keep the runner on screen
in a clear lane. This pairs the presented head bone with the historical head
body origin in 3D and separately measures horizontal spine displacement.
Both server estimates use the same shots. The camera deliberately aims above
the runner so the measurements do not count hits or kills.
Add `--jitter 20 --loss 5` for irregular delivery. Run
`python3 scripts/compare-tracking-poses.py Saved/Testing/*presented-lane-host.log --csv Saved/Testing/pose-errors.csv`
on fresh lane logs. The script replays the constant-velocity estimate on the
same server history and splits signed lateral error into mesh displacement
and head motion relative to the mesh. The baseline removes any recorded
braking offset along the lane. It uses actual accepted moves and
cannot reconstruct how a different packet delivery order would have played out. The turn zone is within the outer
part of the lane (absolute Y at least 275 cm). A repeated snapshot or a
gap over 100 ms flags irregular sampling, which can include a slow tick.
Use `test-hit-fidelity.py --tracer-strafe --lag 50` for a rendered remote burst during lateral
movement and matching muzzle and confirmation events.
Use `-ERMuzzleGallery` on standalone `L_FireTraining?ERFullArsenalTest?ERAlphaBots=0?EROmegaBots=0`
with rendering enabled for before, two shot frames and after captures in `Saved/Testing`.
Use `test-world-poses.py --prone --wall` for elbow and full weapon bounds against
a collision floor and thin cover on both peers. Omit `--prone` or use `--crouch` for the other postures; `EclipseRecoil.Movement.BodyClearance` covers thin walls.
