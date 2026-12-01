"""Update the restored corpse Blueprint from the live Tactical Operator catalog."""

import hashlib
from pathlib import Path
import shutil
import tempfile

import unreal as ue


assets = ue.EditorAssetLibrary
core = "/Game/EclipseRecoil/Core/"
player = ue.get_default_object(assets.load_blueprint_class(core + "BP_ERCharacter"))
blueprint = assets.load_asset(core + "BP_ERCorpse")
corpse = ue.get_default_object(blueprint.generated_class())
assert player.get_editor_property("corpse_class") == blueprint.generated_class()

content = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_content_dir()))
packages = content / "EclipseRecoil/Core"
player_package = packages / "BP_ERCharacter.uasset"
player_hash = hashlib.sha256(player_package.read_bytes()).digest()
backup = Path(tempfile.mkdtemp(prefix="er-operator-corpse-"))
shutil.copy2(packages / "BP_ERCorpse.uasset", backup)

for team in ("alpha", "omega"):
    skins = player.get_editor_property(team + "_skins")
    assert len(skins) == 10
    for skin in skins:
        assert skin.mesh and skin.mesh.physics_asset and skin.corpse_pose
        assert skin.corpse_pose.get_editor_property("skeleton") == skin.mesh.skeleton
    corpse.set_editor_property(team + "_skins", skins)
    corpse.set_editor_property(team + "_appearance", skins[0])
    corpse.set_editor_property(team + "_materials", [])

appearance = corpse.get_editor_property("alpha_appearance")
body = corpse.get_editor_property("body")
body.set_skeletal_mesh_asset(appearance.mesh)
body.set_physics_asset(appearance.mesh.physics_asset, True)
body.set_editor_property("relative_location", ue.Vector(0, 0, appearance.feet_offset))
body.set_editor_property("relative_rotation", ue.Rotator(pitch=0, yaw=-90, roll=0))
body.set_editor_property("relative_scale3d", ue.Vector(*([appearance.scale] * 3)))
body.set_editor_property("animation_mode", ue.AnimationMode.ANIMATION_SINGLE_NODE)
animation = body.get_editor_property("animation_data")
animation.set_editor_property("anim_to_play", appearance.corpse_pose)
body.set_editor_property("animation_data", animation)

ue.BlueprintEditorLibrary.compile_blueprint(blueprint)
assert assets.save_loaded_asset(blueprint, False)
assert hashlib.sha256(player_package.read_bytes()).digest() == player_hash
ue.log(f"ER_OPERATOR_CORPSE_READY backup={backup}")
