"""Bake Field Operator glove contact on top of the authored FPS clips."""
from pathlib import Path
from datetime import datetime
from hashlib import sha256
from zipfile import ZipFile, ZIP_DEFLATED
import runpy
import json
import gzip
import unreal as u

root = Path(u.Paths.project_dir()).resolve()
assets = u.EditorAssetLibrary
mesh = u.load_asset('/Game/EclipseRecoil/Characters/Teams/FieldOperator/SK_FieldOperator_Forearms')
fit = json.loads((root/'scripts/operator_fps_grip_fit.json').read_text())
options = u.AnimPoseEvaluationOptions(optional_skeletal_mesh=mesh, should_retarget=False,
    evaluation_type=u.AnimDataEvalType.RAW)
world, local = u.AnimPoseSpaces.WORLD, u.AnimPoseSpaces.LOCAL
ext = u.AnimPoseExtensions
weapons = '/Game/EclipseRecoil/Weapons/Sketchfab/'
sources = {'Knife': {'idle': 'ManualReady','fire': 'ManualStab'},
           'Pistol': {'idle': 'SourceIdle','fire': 'SourceFire','reload': 'SourceReload'}}
backup = root/'Saved/AssetBackups'/('OperatorFPSGrips-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f')+'.zip')
backup.parent.mkdir(parents=True,exist_ok=True)

def file(path):
    return (root/'Content'/path.removeprefix('/Game/')).with_suffix('.uasset')

runtime = u.AnimPoseEvaluationOptions(optional_skeletal_mesh=mesh,should_retarget=True)
math = u.MathLibrary
rig = runpy.run_path(str(root/'scripts/retarget_weapon_hands.py'))
xyz = rig['xyz']

def inverse_rotation(q):
    return u.Quat(-q.x,-q.y,-q.z,q.w)

def fit_pistol_wrist(source,time,raw,original_attachment):
    pose = ext.get_anim_pose_at_time(source,time,runtime)
    wrist = ext.get_bone_pose(pose,'hand_r',world)
    palm = ext.get_socket_pose(pose,'ER_Palm_R',world)
    gun = math.compose_transforms(original_attachment,palm)
    gun.set_editor_property('scale3d',original_attachment.scale3d)
    calibration = fit['pistol_wrist']
    position = math.transform_location(gun,u.Vector(*calibration['wrist']))
    turn = gun.rotation*u.Quat(*calibration['rotation'])*inverse_rotation(gun.rotation)
    hand = u.Transform()
    hand.set_editor_property('translation',position)
    hand.set_editor_property('rotation',turn*wrist.rotation)
    hand.set_editor_property('scale3d',wrist.scale3d*calibration['scale'])
    keys = fit_sleeve(pose,raw,hand,calibration['sleeve_width'])
    new_palm = math.compose_transforms(math.make_relative_transform(palm,wrist),hand)
    attachment = math.make_relative_transform(gun,new_palm)
    attachment.set_editor_property('scale3d',original_attachment.scale3d)
    return keys,attachment

def fit_sleeve(pose,raw,hand,sleeve_width,keep_elbow_path=False):
    clav, upper, elbow = [ext.get_bone_pose(pose,name,world)
                          for name in ('clavicle_r','upperarm_r','lowerarm_r')]
    # Register the sleeve to the bind orientation of the glove opening.
    # Carry the rotation at the elbow to keep both sides of the cuff aligned.
    bind_wrist = ext.get_ref_bone_pose(pose,'hand_r',local).rotation
    forearm_rotation = hand.rotation*inverse_rotation(bind_wrist)
    forearm = u.Transform()
    forearm.set_editor_property('rotation',forearm_rotation)
    forearm_scale = elbow.scale3d*u.Vector(1,sleeve_width,sleeve_width)
    forearm.set_editor_property('scale3d',forearm_scale)
    wrist_local = ext.get_bone_pose(pose,'hand_r',local)
    keys = {name:ext.get_bone_pose(raw,name,local) for name in ('clavicle_r','upperarm_r','lowerarm_r','hand_r')}
    if keep_elbow_path:
        # Keep the elbow on the authored path so the sleeve continues off
        # the edge of the FPS view. Only roll the forearm around that path.
        cuff_axis = math.transform_location(forearm,wrist_local.translation)
        sleeve_axis = hand.translation-elbow.translation
        turn_lower = u.Quat(*rig['from_to'](xyz(cuff_axis),xyz(sleeve_axis)))
        forearm_rotation = turn_lower*forearm_rotation
    else:
        # Encode pistol shoulder travel on the clavicle. Runtime retargeting
        # uses the reference upper-arm translation.
        elbow_target = hand.translation-math.transform_location(forearm,wrist_local.translation)
        old_span = upper.translation-clav.translation
        new_span = old_span + (elbow_target-elbow.translation)
        ratio = new_span.length()/old_span.length()
        swing = u.Quat(*rig['from_to'](xyz(old_span),xyz(new_span)))
        clav_key = keys['clavicle_r']
        clav_key.set_editor_property('rotation',clav_key.rotation*inverse_rotation(clav.rotation)*swing*clav.rotation)
        clav_key.set_editor_property('scale3d',clav_key.scale3d*ratio)
        upper_key = keys['upperarm_r']
        upper_key.set_editor_property('rotation',inverse_rotation(swing*clav.rotation)*upper.rotation)
        upper_key.set_editor_property('scale3d',upper_key.scale3d/ratio)
    keys['lowerarm_r'].set_editor_property('rotation',inverse_rotation(upper.rotation)*forearm_rotation)
    keys['lowerarm_r'].set_editor_property('scale3d',forearm_scale/upper.scale3d)
    hand_key = keys['hand_r']
    hand_key.set_editor_property('rotation',inverse_rotation(forearm_rotation)*hand.rotation if keep_elbow_path else bind_wrist)
    hand_key.set_editor_property('scale3d',hand.scale3d/forearm_scale)
    return keys

def verify_attachment_path(source,clip,old_attachment,new_attachment,keep_elbow_path):
    count = clip.controller.get_model_interface().get_number_of_frames()
    for i in range(count+1):
        time = clip.get_play_length()*i/max(1,count)
        old = ext.get_anim_pose_at_time(source,time,runtime)
        new = ext.get_anim_pose_at_time(clip,time,runtime)
        if keep_elbow_path:
            for name in ('upperarm_r','lowerarm_r'):
                origin = ext.get_bone_pose(old,name,world).translation
                fitted = ext.get_bone_pose(new,name,world).translation
                assert (fitted-origin).length()<.03,(clip.get_name(),i,name)
        old_gun = math.compose_transforms(old_attachment,ext.get_socket_pose(old,'ER_Palm_R',world))
        new_gun = math.compose_transforms(new_attachment,ext.get_socket_pose(new,'ER_Palm_R',world))
        old_gun.set_editor_property('scale3d',old_attachment.scale3d)
        new_gun.set_editor_property('scale3d',new_attachment.scale3d)
        assert old_gun.is_near_equal(new_gun,.01,.03,.001),(clip.get_name(),i,'weapon path')
        assert ext.get_bone_pose(old,'hand_l',world).is_near_equal(
            ext.get_bone_pose(new,'hand_l',world)),(clip.get_name(),i,'left wrist')

knuckle_name = 'OperatorKnifeIndexKnuckle'

def install_knuckle_sculpt(archive):
    rig_source = root/'Assets/characters/SourceAssets/FieldOperatorRig'
    sculpt = rig_source/'FPSKnifeIndexKnuckle.json.gz'
    arms_source = rig_source/'FPSReferenceArms.json.gz'
    installed = assets.get_metadata_tag(mesh,'KnifeIndexSculpt')
    has_target = knuckle_name in mesh.get_all_morph_target_names()
    if not (sculpt.is_file() and arms_source.is_file()):
        if installed and has_target:
            return
        raise FileNotFoundError(f'Installing the knife knuckle requires {sculpt} and {arms_source}')
    revision = sha256(arms_source.read_bytes()+sculpt.read_bytes()+b'mesh-morph-curve-v1').hexdigest()
    if has_target and installed == revision:
        return
    mesh_file = file(mesh.get_path_name().split('.')[0])
    archive.write(mesh_file,mesh_file.relative_to(root))
    with gzip.open(sculpt,'rt') as stream:
        vertices = json.load(stream)
    build_geometry = runpy.run_path(str(root/'scripts/field_operator_geometry.py'))['build_geometry']
    target,_,_ = build_geometry(arms_source,vertices)
    options_morph = u.GeometryScriptCopyMorphTargetToAssetOptions(overwrite_existing_target=True,copy_normals=True)
    _,outcome = u.GeometryScript_AssetUtils.copy_morph_target_to_skeletal_mesh(
        target,mesh,knuckle_name,options_morph,u.GeometryScriptMeshWriteLOD(lod_index=0))
    assert outcome==u.GeometryScriptOutcomePins.SUCCESS and knuckle_name in mesh.get_all_morph_target_names()
    post_process = mesh.get_editor_property('post_process_anim_blueprint')
    blueprint = u.load_asset(post_process.get_path_name().split('.')[0])
    assert blueprint and u.ERCharacter.build_glove_grip_post_process(blueprint,mesh)
    assets.set_metadata_tag(mesh,'KnifeIndexSculpt',revision)
    assert assets.save_loaded_asset(mesh,False)

with ZipFile(backup,'x',ZIP_DEFLATED) as archive:
    install_knuckle_sculpt(archive)
    for weapon,fields in sources.items():
        folder = weapons+weapon
        data_path = folder+'/DA_'+weapon
        data = u.load_asset(data_path)
        archive.write(file(data_path),file(data_path).relative_to(root))
        config = fit[weapon]
        # The knife handle moves in its own mesh frame. Attachment translation
        # is inherited from the scaled wrist, while weapon scale is absolute.
        base_key = 'OperatorGripBaseAttachment'
        original = assets.get_metadata_tag(data,base_key)
        if not original:
            original = data.first_person_grip_transform.export_text()
            assets.set_metadata_tag(data,base_key,original)
        frame = u.Transform()
        frame.import_text(original)
        original_frame = u.Transform()
        original_frame.import_text(original)
        if weapon=='Pistol':
            idle = u.load_asset(folder+'/A_Pistol_Hands_SourceIdle')
            _,frame = fit_pistol_wrist(idle,0,ext.get_anim_pose_at_time(idle,0,options),original_frame)
        if weapon=='Knife':
            pose = ext.get_anim_pose_at_time(u.load_asset(folder+'/A_Knife_Hands_ManualReady'),0,options)
            parent = ext.get_socket_pose(pose,'ER_Palm_R',world)
            delta = u.MathLibrary.transform_direction(frame,u.Vector(*fit['knife_shift']))*frame.scale3d.x/parent.scale3d.x
            frame.set_editor_property('translation',frame.translation+delta)
        changed = not data.first_person_grip_transform.is_near_equal(frame)
        if changed:data.set_editor_property('first_person_grip_transform',frame)
        if weapon=='Pistol':
            # Place the fitted rig at the reference muzzle position in camera space.
            offset = u.Vector(*fit['pistol_view_offset'])
            if (data.view_offset-offset).length()>.0001:
                data.set_editor_property('view_offset',offset)
                changed = True
        bone_offsets = {name:u.Quat(*values) for name,values in config.items()}
        for field,suffix in fields.items():
            source_path = folder+'/A_'+weapon+'_Hands_'+suffix
            source = u.load_asset(source_path)
            assert source and source.get_editor_property('skeleton')==mesh.skeleton
            source_hash = sha256(file(source_path).read_bytes()).hexdigest()
            dest_path = folder+'/A_'+weapon+'_Operator_'+field.capitalize()
            if weapon=='Pistol':
                cuff_stamp = json.dumps(fit['pistol_wrist'],sort_keys=True)+'wrist-cuff-v2'
            else:
                cuff_stamp = str(fit['knife_sleeve_width'])+'knife-knuckle-curve-v1'
            stamp = sha256((source_hash+json.dumps(config,sort_keys=True)+cuff_stamp).encode()).hexdigest()
            clip = u.load_asset(dest_path) if assets.does_asset_exist(dest_path) else None
            if clip:
                assert assets.get_metadata_tag(clip,'OperatorGripSource')==source_path, dest_path
                archive.write(file(dest_path),file(dest_path).relative_to(root))
            if not clip or assets.get_metadata_tag(clip,'OperatorGripFit')!=stamp:
                clip = clip or assets.duplicate_asset(source_path,dest_path)
                assert clip
                controller = clip.get_editor_property('controller')
                model = controller.get_model_interface()
                count = model.get_number_of_frames()+1
                tracks = {name:[] for name in bone_offsets}
                for name in ('clavicle_r','upperarm_r','lowerarm_r','hand_r'):
                    tracks[name]=[]
                if weapon=='Pistol':
                    for name in ('clavicle_l','upperarm_l','lowerarm_l','hand_l'):
                        tracks[name]=[]
                for i in range(count):
                    t = source.get_play_length()*i/max(1,count-1)
                    pose = ext.get_anim_pose_at_time(source,t,options)
                    for name,offset in bone_offsets.items():
                        tx = ext.get_bone_pose(pose,name,local)
                        tx.set_editor_property('rotation',tx.rotation*offset)
                        tracks[name].append(tx)
                    if weapon=='Pistol':
                        right,_ = fit_pistol_wrist(source,t,pose,original_frame)
                        for name in ('clavicle_l','upperarm_l','lowerarm_l','hand_l'):
                            tracks[name].append(ext.get_bone_pose(pose,name,local))
                    else:
                        played = ext.get_anim_pose_at_time(source,t,runtime)
                        wrist = ext.get_bone_pose(played,'hand_r',world)
                        right = fit_sleeve(played,pose,wrist,fit['knife_sleeve_width'],keep_elbow_path=True)
                    for name,tx in right.items():
                        tracks[name].append(tx)
                controller.open_bracket('Fit glove contact to the animated handle',False)
                try:
                    for name,keys in tracks.items():
                        assert controller.set_bone_track_keys(name,[k.translation for k in keys],[k.rotation for k in keys],[k.scale3d for k in keys],False),name
                finally:controller.close_bracket(False)
                if weapon=='Knife':
                    if not u.AnimationLibrary.does_curve_exist(clip,knuckle_name,u.RawCurveTrackTypes.RCT_FLOAT):
                        u.AnimationLibrary.add_curve(clip,knuckle_name)
                    u.AnimationLibrary.add_float_curve_key(clip,knuckle_name,0.,1.)
                assets.set_metadata_tag(clip,'OperatorGripFit',stamp)
                assets.set_metadata_tag(clip,'OperatorGripSource',source_path)
                assert assets.save_loaded_asset(clip,False)
            path_attachment = original_frame if weapon=='Pistol' else frame
            verify_attachment_path(source,clip,path_attachment,frame,weapon=='Knife')
            assert sha256(file(source_path).read_bytes()).hexdigest()==source_hash
            if data.get_editor_property(field+'_animation')!=clip:
                data.set_editor_property(field+'_animation',clip)
                changed = True
        if changed:assert assets.save_loaded_asset(data,False)
        u.log('OPERATOR_GRIP_INSTALLED '+weapon+' changed='+str(changed))
