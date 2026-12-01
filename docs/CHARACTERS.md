# Characters

**Code:** `ERTeamAppearance.h`, `ERPostureMesh`, `ERCorpse`, `ERMenuPreview`, `scripts/character_catalog.py`.

## Catalog

Alpha and Omega each have ten selectable roles with stable indices. The three
Blueprint catalogs (`BP_ERCharacter`, `BP_ERTrainingTarget`, `BP_ERCorpse`)
use the same Tactical Operator body. Each team's fallback uses slot zero.
`scripts/character_catalog.py` owns the displayed role names and legacy loadout
identifiers. A corpse keeps the team and role worn at death.

## Appearance and LODs

The Tactical Operator world mesh lives under
`/Game/EclipseRecoil/Characters/Teams/TacticalOperator`. Its jacket, trousers and
helmet use a four-tone woodland camouflage in Alpha blue or Omega orange.
The material samples the pattern in the bind pose, so it follows the skin
across UV seams. The saved character catalogs provide the team materials and
share one first-person forearm mesh under
`/Game/EclipseRecoil/Characters/FirstPerson`.

Live Tactical Operators show the replicated player name in uppercase across the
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
- First person uses a separate 3,844-triangle mesh of the Tactical Operator's sleeves and gloves,
  fitted to the FPS skeleton and camera frame. Its mesh socket
  `ER_Palm_R` uses the hand-local frame authored for the knife and pistol.
- After the grip and prone fits, `ERPosturePose::SpreadTwist` gives each forearm twist bone the
  share of the hand's roll about the forearm that matches its place along it (about 1/3 and 2/3
  on Manny), replacing any twist the animation gave it. The wrist skin turns with the hand
  instead of pinching where a support grip rolls the hand under the weapon.
- The Tactical Operator uses a dedicated ragdoll physics asset.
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

`ERMenuScene` stages four local Tactical Operators on `L_MainMenu` in a loading yard
with a night panorama from the outdoor maps. Two standing operators flank two
kneeling operators, one scoped. When the scene is created, it draws four primary weapons with distinct meshes and
reserves a scoped weapon for the scoped pose. All four weapons aim out of the set. Local presentation pawns run the same
rifle animation Blueprint and weapon pose solver as bots, with a separate
upper-body breathing cycle for each operator. Navigating the menu keeps the scene and its animation running.

The FPS palm frame and culling envelope are recorded in
`scripts/operator_fps_frame.json`.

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
