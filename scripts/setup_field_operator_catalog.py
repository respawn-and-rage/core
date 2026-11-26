"""Install the approved Field Operator in the world, FPS and corpse catalogs."""
from datetime import datetime
from hashlib import sha256
import json
from pathlib import Path
import runpy
from zipfile import ZipFile, ZIP_DEFLATED
import unreal as u

root = Path(u.Paths.project_dir()).resolve()
A = u.EditorAssetLibrary
rig = '/Game/EclipseRecoil/Characters/Studies/FieldOperatorRebuild/Rig'
teams = '/Game/EclipseRecoil/Characters/Teams'
runtime = teams + '/FieldOperator'
body_path = runtime + '/SK_FieldOperator'
arms_path = runtime + '/SK_FieldOperator_Forearms'
physics_path = runtime + '/PA_FieldOperator'
catalogs = ['/Game/EclipseRecoil/Core/BP_ER' + name for name in ('Character','TrainingTarget','Corpse')]
source_body = rig + '/SK_FieldOperator_Manny'
source_arms = teams + '/Studies/FieldOperator/SK_FieldOperator_Forearms'
donor = '/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple'
data = runpy.run_path(str(Path(__file__).with_name('character_catalog.py')))
palm_surface = runpy.run_path(str(Path(__file__).with_name('palm_geometry.py')))['palm_surface']

def xyz(v):
    return v.x,v.y,v.z

def file(path):
    return (root/'Content'/path.removeprefix('/Game/')).with_suffix('.uasset')

def digest(path):
    return sha256(file(path).read_bytes()).hexdigest()

def load(path):
    asset = A.load_asset(path)
    assert asset, path
    return asset

def save(asset):
    assert A.save_loaded_asset(asset, False), asset

protected = {p:digest(p) for p in (source_body,source_arms,donor)}
backup = root/'Saved/AssetBackups'/('FieldOperatorCatalog-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f')+'.zip')
backup.parent.mkdir(parents=True, exist_ok=True)
with ZipFile(backup,'w',ZIP_DEFLATED) as z:
    for path in [*catalogs,body_path,arms_path,physics_path]:
        f = file(path)
        if f.is_file():
            z.write(f, f.relative_to(root))
A.make_directory(runtime)

def refresh_body(source, target):
    """Carry a revised source mesh into the runtime copy in place, so its references hold."""
    mesh = u.DynamicMesh()
    read = u.GeometryScriptMeshReadLOD(lod_type=u.GeometryScriptLODType.SOURCE_MODEL, lod_index=0)
    _,outcome = u.GeometryScript_AssetUtils.copy_mesh_from_skeletal_mesh(
        source, mesh, u.GeometryScriptCopyMeshFromAssetOptions(), read)
    assert outcome == u.GeometryScriptOutcomePins.SUCCESS, 'read '+source.get_path_name()
    write = u.GeometryScriptCopyMeshToAssetOptions(replace_materials=False)
    _,outcome = u.GeometryScript_AssetUtils.copy_mesh_to_skeletal_mesh(
        mesh, target, write, u.GeometryScriptMeshWriteLOD(lod_index=0))
    assert outcome == u.GeometryScriptOutcomePins.SUCCESS, 'write '+target.get_path_name()
    lods = u.SkeletalMeshEditorSubsystem.get_lod_count(source)
    assert target.get_editor_property('lod_settings') == source.get_editor_property('lod_settings')
    assert u.SkeletalMeshEditorSubsystem.regenerate_lod(target, lods, True, False)
    for bone in ('spine_04','upperarm_l','lowerarm_r','hand_l'):
        assert u.ERCharacter.get_presentation_vertices(target, bone), bone+' lost its skin'
    # Rebuild the ragdoll and palm sockets from the new geometry.
    A.set_metadata_tag(target,'FieldOperatorPresentation','0')

def owned_copy(source, target, refresh=None):
    if A.does_asset_exist(target):
        obj = load(target)
        if A.get_metadata_tag(obj,'FieldOperatorSource') != digest(source):
            assert refresh, target+' source revision differs'
            refresh(load(source), obj)
            A.set_metadata_tag(obj,'FieldOperatorSource',digest(source))
            save(obj)
        return obj
    obj = A.duplicate_asset(source, target)
    assert obj, target
    A.set_metadata_tag(obj,'FieldOperatorSource',digest(source))
    save(obj)
    return obj

body = owned_copy(source_body, body_path, refresh_body)
arms = owned_copy(source_arms, arms_path)
# The authored knife and pistol grip transforms use this hand-local frame.
frame = json.loads(Path(__file__).with_name('field_operator_fps_frame.json').read_text())
palm_name = 'ER_Palm_R'
palm_bone = 'hand_r'

def socket_frame(socket):
    return u.Transform(socket.relative_location,socket.relative_rotation,socket.relative_scale)

expected_palm = u.Transform()
expected_palm.import_text(frame['palm'])
existing_palm = arms.find_socket(palm_name)
if (not existing_palm or str(existing_palm.bone_name) != palm_bone or
        not socket_frame(existing_palm).is_near_equal(expected_palm)):
    assert u.ERCharacter.set_palm_contact_socket(arms,palm_name,palm_bone,expected_palm)
    save(arms)
# The FPS skin can leave its bind-pose box during a reload. Include the
# camera rig's full authored envelope as well as the glove mesh itself.
bounds = arms.get_imported_bounds()
frame_origin = u.Vector(*frame['bounds_origin'])
frame_extent = u.Vector(*frame['bounds_extent'])
for key,delta in (
    ('negative_bounds_extension', (bounds.origin-bounds.box_extent)-(frame_origin-frame_extent)),
    ('positive_bounds_extension', (frame_origin+frame_extent)-(bounds.origin+bounds.box_extent)),
):
    value = u.Vector(*(max(0.,v) for v in xyz(delta)))
    if (arms.get_editor_property(key)-value).length()>.001:
        arms.set_editor_property(key,value)
        save(arms)
if A.get_metadata_tag(body,'FieldOperatorPresentation') != '1':
    physics = A.load_asset(physics_path) if A.does_asset_exist(physics_path) else None
    if not physics:
        factory = u.PhysicsAssetFactory()
        factory.set_editor_property('target_skeletal_mesh', body)
        physics = u.AssetToolsHelpers.get_asset_tools().create_asset(
            'PA_FieldOperator', runtime, u.PhysicsAsset, factory)
    assert u.ERCorpse.build_team_ragdoll_physics(physics,body)
    assert u.ERCharacter.copy_training_grip_sockets(body,load(donor))
    for side in ('l','r'):
        bone = 'hand_'+side
        ref = u.ERCharacter.get_weapon_reference_bone(body,bone)
        fingers = {f:xyz(u.MathLibrary.inverse_transform_location(ref,u.ERCharacter.get_weapon_reference_bone(
            body,f+'_01_'+side).translation)) for f in ('thumb','index','middle','ring','pinky')}
        fit = palm_surface([xyz(v) for v in u.ERCharacter.get_presentation_vertices(body,bone)],fingers)
        basis = u.MathLibrary.make_rot_from_xz(u.Vector(*fit['x']),u.Vector(*fit['z']))
        assert u.ERCharacter.set_palm_contact_socket(body,'ER_Palm_'+side.upper(),bone,
            u.Transform(location=u.Vector(*fit['position']),rotation=basis))
    A.set_metadata_tag(body,'FieldOperatorPresentation','1')
    save(physics)
    save(body)

anim = A.load_blueprint_class('/Game/Variant_Shooter/Anims/ABP_TP_Rifle')
idle = load('/Game/Characters/Mannequins/Anims/Rifle/MF_Rifle_Idle_ADS')
walk = load('/Game/Characters/Mannequins/Anims/Unarmed/Walk/MF_Unarmed_Walk_Fwd')
assert anim and body.skeleton == idle.get_editor_property('skeleton') == walk.get_editor_property('skeleton')
slots = [str(m.material_slot_name) for m in body.materials]
assert slots == [str(m.material_slot_name) for m in arms.materials]

# Find the world sole offset on the animated boots, in the capsule's frame.
points = {b:list(u.ERCharacter.get_presentation_vertices(body,b)) for b in ('foot_l','foot_r','ball_l','ball_r')}
assert all(points.values())
options = u.AnimPoseEvaluationOptions(optional_skeletal_mesh=body)
soles = []
for sample in range(17):
    pose = u.AnimPoseExtensions.get_anim_pose_at_time(idle,idle.get_play_length()*sample/16,options)
    for bone,vertices in points.items():
        frame = u.AnimPoseExtensions.get_bone_pose(pose,bone,u.AnimPoseSpaces.WORLD)
        soles.append(min(u.MathLibrary.transform_location(frame,v).z for v in vertices))
offset = -92.5-min(soles)
choices = {}
for team in ('Alpha','Omega'):
    materials = [load(rig+'/MI_OP_'+team+'_'+s) if s in ('RebuildTextile','RebuildShell') else m.material_interface
                 for s,m in zip(slots,body.materials)]
    choices[team] = [u.ERTeamAppearance(display_name=name,legacy_loadout_id=legacy,mesh=body,first_person_mesh=arms,
        animation_class=anim,corpse_pose=idle,preview_walk=walk,materials=materials,scale=1.,feet_offset=offset)
        for name,legacy in zip(data['NAMES'][team],data['LEGACY_IDS'][team])]

for path in catalogs:
    bp = load(path)
    cdo = u.get_default_object(bp.generated_class())
    corpse = path.endswith('Corpse')
    changed = False
    def set_default(obj,key,value):
        global changed
        current = obj.get_editor_property(key)
        if isinstance(value,u.ERTeamAppearance):
            matches = current.export_text() == value.export_text()
        elif key.endswith('_skins'):
            matches = [a.export_text() for a in current] == [a.export_text() for a in value]
        elif isinstance(value,(list,u.Array)):
            matches = list(current) == list(value)
        else:
            matches = current == value
        if not matches:
            obj.set_editor_property(key,value)
            changed = True
    for team,appearances in choices.items():
        prefix = team.lower()
        set_default(cdo,prefix+'_skins',appearances)
        set_default(cdo,prefix+'_appearance',appearances[0])
        if corpse:
            set_default(cdo,prefix+'_materials',appearances[0].materials)
        else:
            for suffix in ('_body_materials','_first_person_materials'):
                set_default(cdo,prefix+suffix,appearances[0].materials)
    world = cdo.body if corpse else cdo.mesh
    for component,mesh in [(world,body)]+([] if corpse else [(cdo.first_person_body,arms)]):
        if component.get_skeletal_mesh_asset()!=mesh:
            component.set_skeletal_mesh_asset(mesh)
            changed = True
        set_default(component,'override_materials',choices['Alpha'][0].materials)
    set_default(world,'physics_asset_override',body.physics_asset)
    if corpse:
        single_node = world.get_editor_property('animation_data')
        if single_node.get_editor_property('anim_to_play') != idle:
            single_node.set_editor_property('anim_to_play',idle)
            world.set_editor_property('animation_data',single_node)
            changed = True
    else:
        set_default(world,'anim_class',anim)
    if changed:
        u.BlueprintEditorLibrary.compile_blueprint(bp)
        save(bp)
    u.log('FIELD_OPERATOR_CATALOG '+path+' changed='+str(changed))
assert all(digest(p)==h for p,h in protected.items())
u.log('FIELD_OPERATOR_INSTALLED offset='+str(offset))
