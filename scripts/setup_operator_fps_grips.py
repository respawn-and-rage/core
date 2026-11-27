"""Bake operator glove contact on top of the authored FPS clips."""
from pathlib import Path
from datetime import datetime
from hashlib import sha256
from math import cos, radians
from zipfile import ZipFile, ZIP_DEFLATED
import runpy
import json
import unreal as u

root = Path(u.Paths.project_dir()).resolve()
assets = u.EditorAssetLibrary
mesh = u.load_asset('/Game/EclipseRecoil/Characters/FirstPerson/SK_ER_OperatorForearms')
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

def pistol_dorsal_axis(donor_pose, config):
    # Locate the two central knuckles on the fitted glove in wrist space.
    knuckles = []
    for digit in ('middle','ring'):
        bone = digit+'_metacarpal_r'
        metacarpal = ext.get_bone_pose(donor_pose,bone,local)
        metacarpal.set_editor_property('rotation',metacarpal.rotation*u.Quat(*config[bone]))
        knuckle = ext.get_bone_pose(donor_pose,digit+'_01_r',local).translation
        knuckles.append(math.transform_location(metacarpal,knuckle))
    center = (knuckles[0]+knuckles[1])*.5
    return center/center.length()

def fit_pistol_wrist(source,time,raw,original_attachment,dorsal_axis,he_direction):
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
    # Resize the glove about its authored palm socket to keep contact with the grip.
    socket = math.make_relative_transform(palm, wrist)
    palm_offset = socket.translation * wrist.scale3d * (1.035 - calibration['scale'])
    hand.set_editor_property('translation', position + math.transform_direction(hand, palm_offset))
    hand_direction = math.transform_direction(hand,dorsal_axis)
    forearm_direction = hand_direction*.8 + he_direction*.2
    keys = fit_sleeve(pose,raw,hand,calibration['sleeve_width'],forearm_guide=forearm_direction)
    new_palm = math.compose_transforms(socket,hand)
    attachment = math.make_relative_transform(gun,new_palm)
    attachment.set_editor_property('scale3d',original_attachment.scale3d)
    return keys,attachment

def fit_sleeve(pose,raw,hand,sleeve_width,keep_elbow_path=False,forearm_guide=None):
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
        sleeve_axis = math.transform_location(forearm,wrist_local.translation)
        swing = u.Quat(*rig['from_to'](xyz(sleeve_axis),xyz(forearm_guide)))
        forearm_rotation = swing*forearm_rotation
        forearm.set_editor_property('rotation',forearm_rotation)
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
    hand_key.set_editor_property('rotation',inverse_rotation(forearm_rotation)*hand.rotation)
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
        else:
            wrist = ext.get_bone_pose(new,'hand_r',world).translation
            forearm = wrist-ext.get_bone_pose(new,'lowerarm_r',world).translation
            center = (ext.get_bone_pose(new,'middle_01_r',world).translation +
                      ext.get_bone_pose(new,'ring_01_r',world).translation)*.5
            dorsum = center-wrist
            assert forearm.dot(dorsum) >= cos(radians(15))*forearm.length()*dorsum.length(), (
                clip.get_name(),i,'pistol wrist bend')
        old_gun = math.compose_transforms(old_attachment,ext.get_socket_pose(old,'ER_Palm_R',world))
        new_gun = math.compose_transforms(new_attachment,ext.get_socket_pose(new,'ER_Palm_R',world))
        old_gun.set_editor_property('scale3d',old_attachment.scale3d)
        new_gun.set_editor_property('scale3d',new_attachment.scale3d)
        assert old_gun.is_near_equal(new_gun,.01,.03,.001),(clip.get_name(),i,'weapon path')
        assert ext.get_bone_pose(old,'hand_l',world).is_near_equal(
            ext.get_bone_pose(new,'hand_l',world)),(clip.get_name(),i,'left wrist')

with ZipFile(backup,'x',ZIP_DEFLATED) as archive:
    for weapon,fields in sources.items():
        if weapon != "Pistol" and "-ERPistolGripOnly" in u.SystemLibrary.get_command_line():
            continue
        folder = weapons+weapon
        data_path = folder+'/DA_'+weapon
        data = u.load_asset(data_path)
        archive.write(file(data_path),file(data_path).relative_to(root))
        config = fit[weapon]
        if weapon == 'Pistol':
            donor_path = weapons+'HE/A_HE_Operator_Idle'
            donor = u.load_asset(donor_path)
            assert donor and donor.get_editor_property('skeleton') == mesh.skeleton
            donor_pose = ext.get_anim_pose_at_time(donor, 0., options)
            played_donor = ext.get_anim_pose_at_time(donor, 0., runtime)
            dorsal_axis = pistol_dorsal_axis(played_donor,config)
            donor_wrist = ext.get_bone_pose(played_donor, 'hand_r', world).translation
            donor_elbow = ext.get_bone_pose(played_donor, 'lowerarm_r', world).translation
            forearm_guide = donor_wrist - donor_elbow
            forearm_guide = forearm_guide / forearm_guide.length()
            grip_bones = [
                f'{digit}_{joint}_r'
                for digit in ('index', 'middle', 'ring', 'pinky')
                for joint in ('metacarpal', '01', '02', '03')
            ]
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
            _,frame = fit_pistol_wrist(idle,0,ext.get_anim_pose_at_time(idle,0,options),original_frame,dorsal_axis,forearm_guide)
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
                cuff_stamp = json.dumps(fit['pistol_wrist'],sort_keys=True)+sha256(file(donor_path).read_bytes()).hexdigest()+'dorsal-axis-v1'
            else:
                cuff_stamp = str(fit['knife_sleeve_width'])+'knife-sleeve-v2'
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
                tracks = {name: [] for name in bone_offsets}
                for name in ('clavicle_r','upperarm_r','lowerarm_r','hand_r'):
                    tracks[name]=[]
                if weapon=='Pistol':
                    for name in ('clavicle_l','upperarm_l','lowerarm_l','hand_l'):
                        tracks[name]=[]
                for i in range(count):
                    t = source.get_play_length()*i/max(1,count-1)
                    pose = ext.get_anim_pose_at_time(source,t,options)
                    for name,offset in bone_offsets.items():
                        base = donor_pose if weapon == 'Pistol' and name in grip_bones else pose
                        tx = ext.get_bone_pose(base,name,local)
                        tx.set_editor_property('rotation',tx.rotation*offset)
                        tracks[name].append(tx)
                    if weapon=='Pistol':
                        right,_ = fit_pistol_wrist(source,t,pose,original_frame,dorsal_axis,forearm_guide)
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
