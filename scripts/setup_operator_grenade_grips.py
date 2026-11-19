"""Bake first-person Field Operator glove poses for the HE and smoke props."""
from datetime import datetime
from hashlib import sha256
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

import unreal as u

root = Path(u.Paths.project_dir()).resolve()
fits = json.loads((root / 'scripts/operator_grenade_grip_fit.json').read_text())
assets = u.EditorAssetLibrary
pose_api = u.AnimPoseExtensions
mesh = u.load_asset('/Game/EclipseRecoil/Characters/Teams/FieldOperator/SK_FieldOperator_Forearms')
runtime = u.AnimPoseEvaluationOptions(optional_skeletal_mesh=mesh, should_retarget=True)
raw = u.AnimPoseEvaluationOptions(optional_skeletal_mesh=mesh, should_retarget=False,
                                 evaluation_type=u.AnimDataEvalType.RAW)


def package(path):
    return (root / 'Content' / path.removeprefix('/Game/')).with_suffix('.uasset')


def archive_asset(archive, path):
    source_file = package(path)
    archive.write(source_file, source_file.relative_to(root))


def verify_arm_motion(source, fitted):
    count = source.controller.get_model_interface().get_number_of_frames()
    assert fitted.get_play_length() == source.get_play_length()
    for frame in range(count + 1):
        time = source.get_play_length() * frame / max(1, count)
        old = pose_api.get_anim_pose_at_time(source, time, runtime)
        new = pose_api.get_anim_pose_at_time(fitted, time, runtime)
        for bone in ('hand_l', 'hand_r', 'lowerarm_r'):
            original = pose_api.get_bone_pose(old, bone, u.AnimPoseSpaces.WORLD)
            current = pose_api.get_bone_pose(new, bone, u.AnimPoseSpaces.WORLD)
            assert current.is_near_equal(original, .01, .03, .001), (fitted.get_name(), frame, bone)


def palm_attachment(idle, original, offset):
    pose = pose_api.get_anim_pose_at_time(idle, 0., runtime)
    socket = pose_api.get_socket_pose(pose, 'HandGrip_R', u.AnimPoseSpaces.WORLD)
    palm = pose_api.get_socket_pose(pose, 'ER_Palm_R', u.AnimPoseSpaces.WORLD)
    obj = u.MathLibrary.compose_transforms(original, socket)
    # The first-person prop has absolute scale. The socket scales its translation.
    obj.set_editor_property('scale3d', original.scale3d)
    center = u.MathLibrary.transform_location(obj, u.Vector(*offset))
    obj.set_editor_property('translation', center)
    result = u.MathLibrary.make_relative_transform(obj, palm)
    result.set_editor_property('scale3d', original.scale3d)
    return result


def fit_clip(archive, source_path, dest_path, offsets):
    source = u.load_asset(source_path)
    assert source and source.get_editor_property('skeleton') == mesh.skeleton, source_path
    digest = sha256(package(source_path).read_bytes()).hexdigest()
    revision = sha256((digest + json.dumps(offsets, sort_keys=True)).encode()).hexdigest()
    clip = u.load_asset(dest_path) if assets.does_asset_exist(dest_path) else None
    if clip:
        assert assets.get_metadata_tag(clip, 'OperatorGrenadeSource') == source_path, dest_path
        archive_asset(archive, dest_path)
        if assets.get_metadata_tag(clip, 'OperatorGrenadeFit') == revision:
            verify_arm_motion(source, clip)
            return clip
    else:
        clip = assets.duplicate_asset(source_path, dest_path)
    assert clip
    controller = clip.controller
    count = source.controller.get_model_interface().get_number_of_frames() + 1
    tracks = {name: [] for name in offsets}
    for frame in range(count):
        time = source.get_play_length() * frame / max(1, count - 1)
        pose = pose_api.get_anim_pose_at_time(source, time, raw)
        for name, rotation in offsets.items():
            local = pose_api.get_bone_pose(pose, name, u.AnimPoseSpaces.LOCAL)
            local.set_editor_property('rotation', local.rotation * u.Quat(*rotation))
            tracks[name].append(local)
    controller.open_bracket('Fit the right glove to the grenade prop', False)
    try:
        for name, keys in tracks.items():
            assert controller.set_bone_track_keys(name, [k.translation for k in keys],
                [k.rotation for k in keys], [k.scale3d for k in keys], False), name
    finally:
        controller.close_bracket(False)
    assets.set_metadata_tag(clip, 'OperatorGrenadeSource', source_path)
    assets.set_metadata_tag(clip, 'OperatorGrenadeFit', revision)
    assert assets.save_loaded_asset(clip, False)
    verify_arm_motion(source, clip)
    assert sha256(package(source_path).read_bytes()).hexdigest() == digest
    return clip


backup = root / 'Saved/AssetBackups' / ('OperatorGrenades-' + datetime.now().strftime('%Y%m%d-%H%M%S-%f') + '.zip')
backup.parent.mkdir(parents=True, exist_ok=True)
with ZipFile(backup, 'x', ZIP_DEFLATED) as archive:
    for key, fit in fits.items():
        folder = f'/Game/EclipseRecoil/Weapons/Sketchfab/{key}'
        path = f'{folder}/DA_{key}'
        data = u.load_asset(path)
        archive_asset(archive, path)
        idle = u.load_asset(f'{folder}/A_{key}_Hands_Idle')
        attach = palm_attachment(idle, data.grip_transform, fit['offset'])
        changed = False
        for suffix in ('Idle', 'Fire'):
            source_path = f'{folder}/A_{key}_Hands_{suffix}'
            dest_path = f'{folder}/A_{key}_Operator_{suffix}'
            field = suffix.lower() + '_animation'
            assert data.get_editor_property(field).get_path_name().split('.')[0] in (source_path, dest_path)
            clip = fit_clip(archive, source_path, dest_path, fit['bones'])
            if data.get_editor_property(field) != clip:
                data.set_editor_property(field, clip)
                changed = True
        if not data.first_person_palm_grip or not data.first_person_grip_transform.is_near_equal(attach):
            data.set_editor_property('first_person_grip_transform', attach)
            data.set_editor_property('first_person_palm_grip', True)
            changed = True
        view = data.view_offset
        if abs(view.z - fit['view_height']) > .001:
            data.set_editor_property('view_offset', u.Vector(view.x, view.y, fit['view_height']))
            changed = True
        if changed:
            assert assets.save_loaded_asset(data, False)
        u.log(f'OPERATOR_GRENADE_FIT {key} changed={changed}')
