# Characters

**Code:** `ERTeamAppearance.h`, `ERPostureMesh`, `ERCorpse`, `ERMenuPreview`, `scripts/character_catalog.py`.

## Catalog

Alpha and Omega each have ten selectable roles with stable indices. The three
Blueprint catalogs (`BP_ERCharacter`, `BP_ERTrainingTarget`, `BP_ERCorpse`)
use the same Field Operator body. Each team's fallback uses slot zero.
`scripts/character_catalog.py` owns the displayed role names and legacy loadout
identifiers. A corpse keeps the team and role worn at death.

## Appearance and LODs

The runtime assets live under `/Game/EclipseRecoil/Characters/Teams/FieldOperator`.
Only the camouflage and helmet cover receive the blue Alpha or orange Omega tint.
The field jacket and both sleeves are one welded garment with a rounded, sloping
shoulder and fitted upper sleeves. Along the upper arm, each shoulder cap hands over
from the clavicle and spine to the upper arm: the underside early, at the armpit, the
top late, so a raised arm does not lift the sleeve head above the shoulder line. The plate
carrier, its straps and keepers take the torso and clavicle weights of the garment
beneath them, so the layers deform together; carrier panels that nearly coincided
with the jacket sit just above it, and the straps lie on the shoulder. Jacket faces hidden on every side by the carrier,
collar, belt or trousers are removed.
The approved world LODs have 29,321, 18,179, 9,382 and 4,104 render triangles.
Unreal selects them by projected size. Head, hands and fingers receive extra
weight during mesh reduction.

Live Field Operators show the replicated player name in uppercase across the
upper back in a shallow arc, blue for Alpha and orange for Omega. The
depth-tested lettering follows the upper spine, fits long names to the
available width and is hidden from the pawn's first-person view. The supplied
Alpha or Omega emblem sits high and centered on the chest plate.

## Rig and animation

- The world mesh uses the Unreal mannequin skeleton and rifle animation Blueprint.
  The loadout preview references its Manny walk directly.
- A stationary, grounded operator with a firearm has a subtle breathing motion in the world
  mesh. It fades as the player moves and is reduced while aiming with optics.
  During sprint recovery, the breathing is faster and deeper, including
  while walking, and returns to normal as stamina recovers.
  Weapon grips and hit bodies follow the resulting pose.
- First person uses a separate 6,344-triangle mesh with the fitted FPS skeleton,
  the existing camera frame and the glove grip post-process. Its mesh socket
  `ER_Palm_R` uses the hand-local frame authored for the knife and pistol.
- The Field Operator ragdoll has 16 anatomical bodies and 15 constraints.
- Prone is procedural on team rigs through `UERPostureMesh`. Its extra hit volume stops at death.
- Procedural pose passes cache mesh ancestry, reference transforms and per-skin clearances,
  updating branch-local transforms without copying the entire pose. Mesh changes rebuild the
  cache; authoritative bone and shot-history refresh remains active.
- Prone keeps the torso low, opens the thighs from the hips, and fits the arms
  forward. Ground traces set the leg height and select reachable elbow support
  points. The boot toes turn down across the shins for ground contact. Side probes
  reduce thigh spread near obstacles, and elbows lift when a wall prevents
  ground support.
  Mesh-specific clothing/body clearances live in the `RespawnAndRage.ProneGrounding`
  section of `DefaultGame.ini`. `ProneContactsLeft` and `ProneContactsRight` store
  mesh-specific toe, knee and elbow offsets in centimetres (X, Y, Z).
  `PronePelvisDepth` limits hip drop for meshes with low clothing.
  `calibrate-prone-grounding.py --apply` measures the
  visible torso/leg vertices of all 20 skins and updates only that section; anchored
  hand and foot contacts are excluded from root-height calibration. Recheck
  with `test-world-poses.py --prone --wall` and `test-hit-fidelity.py` afterwards.
- During grounded, upright movement, each boot samples heel and toe vertices against the movement floor plane. Two-bone leg IK lifts a penetrating sole by up to 4 cm and preserves the animated ankle angle. The per-mesh samples live in `RespawnAndRage.RunningHeel` and `RespawnAndRage.RunningToe`.
- Crouch grounding blends a mesh-specific vertical offset from `RespawnAndRage.CrouchGrounding` as the capsule lowers.
- Ground contact: `FeetOffset = -92.5 - soleHeight`, measured from foot vertices across the
  idle clip by `setup_character_grounding.py`. Rerun after an explicit catalog rebuild.
  `UERMovement::ApplyPosturePresentation` lowers live pawns a further 3cm: the capsule walks 2.15cm
  above the floor and the live idle stands about .85cm taller than the clip. Standing
  and crouching have no terrain IK; prone has foot and elbow ground contact.

## Main menu

`ERMenuScene` stages four local Field Operators on `L_MainMenu`. They aim at the
camera from standing, scoped kneeling, prone and unscoped kneeling poses. Each
scene draws four distinct primary weapons. The scene plays
the rifle idle in a loop and adds a separate upper-body breathing cycle to each
operator. Navigating the menu keeps the scene and its animation running.

## Rebuild and verify

`merge_upper_garment.py`, beside the private rig sources in
`SourceAssets/FieldOperatorRig`, builds `MannySkinMerged_LOD0.json.gz` from the
approved `MannySkinArms_LOD0.json.gz` in Blender 3.6 (background, arguments after `--`).
Run `scripts/setup_field_operator_rig.py` to build the approved source rig from it.
`scripts/setup_field_operator_catalog.py` installs the runtime geometry, team
materials, grip sockets, grounded feet and catalog defaults. When the source rig
changes it updates `SK_FieldOperator` in place, then rebuilds its LODs, ragdoll and
palm sockets. It backs up the owned packages before writing them. Run `scripts/setup_vest_emblems.py` in
Unreal Editor to install the chest materials and assign both logos on the
character Blueprint.

The character bundle uses Field Operator for both teams and for the FPS
skeleton's editor preview. The FPS palm frame and culling envelope are recorded
in `scripts/field_operator_fps_frame.json`.

## Verify

`verify_runtime_characters.py` checks the saved catalogs, model bindings and
protected packages. Use `test-team-skins.py` for visible teams and corpses,
`test-target-skins.py` and `test-network.py --skins` for replication,
`test-character-preview.py` for the loadout preview,
`test-lobby.py --gallery` for the main menu scene and its breathing loops, and `test-world-poses.py --prone --wall`
and `test-hit-fidelity.py` for world poses and sole contact.
On Depot, launch with `-ERTeamGallery -ERCharacterShots -ERVestNamePreview`
to capture short and long vest names in both team colors under `Saved/Testing`.
Use `-ERChestEmblemPreview` in place of `-ERVestNamePreview` for front views.
