"""Read saved skin FPS assets and verify their rig, grips and culling envelope."""
import json
import math
from pathlib import Path
import unreal as ue

rig = ue.load_asset('/Game/EclipseRecoil/Characters/FirstPerson/SK_ER_OperatorForearms')
assert rig.skeleton.get_path_name() == '/Game/EclipseRecoil/Characters/FirstPerson/SKEL_ER_FirstPerson.SKEL_ER_FirstPerson'
assert rig.get_editor_property('post_process_anim_blueprint') is None
editor = ue.get_editor_subsystem(ue.SkeletalMeshEditorSubsystem)
slots = [str(rig.materials[editor.get_lod_material_slot(rig, 0, section)].material_slot_name)
         for section in range(editor.get_num_sections(rig, 0))]
assert slots == ['Mark_Kitel_1', 'Mark_Gloves_1'], slots
mesh_data = ue.DynamicMesh()
_, result = ue.GeometryScript_AssetUtils.copy_mesh_from_skeletal_mesh(
    rig, mesh_data, ue.GeometryScriptCopyMeshFromAssetOptions(),
    ue.GeometryScriptMeshReadLOD(lod_type=ue.GeometryScriptLODType.RENDER_DATA, lod_index=0))
assert result == ue.GeometryScriptOutcomePins.SUCCESS
assert mesh_data.get_triangle_count() == 3844
catalog = ue.get_default_object(ue.EditorAssetLibrary.load_blueprint_class('/Game/EclipseRecoil/Core/BP_ERCharacter'))

def point(vector):
    return vector.x, vector.y, vector.z

frame = json.loads(Path(__file__).with_name('operator_fps_frame.json').read_text())
authored = ue.Transform()
authored.import_text(frame['palm'])
def socket_frame(socket):
    return ue.Transform(socket.relative_location,socket.relative_rotation,socket.relative_scale)

for team in ['alpha', 'omega']:
    for index, appearance in enumerate(catalog.get_editor_property(team + '_skins')):
        mesh = appearance.first_person_mesh
        assert mesh == rig, (team, index, 'FPS rig')
        assert len(mesh.materials) == len(appearance.materials), (team, index, 'skin materials')
        palm = mesh.find_socket('ER_Palm_R')
        assert palm and str(palm.bone_name) == 'hand_r', (team,index,'FPS palm attachment')
        assert socket_frame(palm).is_near_equal(authored), (team,index,'FPS palm frame')
        actual = mesh.get_bounds()
        frame_origin = ue.Vector(*frame['bounds_origin'])
        frame_extent = ue.Vector(*frame['bounds_extent'])
        imported = mesh.get_imported_bounds()
        for origin, extent in ((frame_origin, frame_extent), (imported.origin, imported.box_extent)):
            lo,hi=origin-extent,origin+extent
            assert all(a<=b+.01 for a,b in zip(point(actual.origin-actual.box_extent),point(lo))), (team,index,'culling min')
            assert all(a>=b-.01 for a,b in zip(point(actual.origin+actual.box_extent),point(hi))), (team,index,'culling max')
        for socket in ('HandGrip_R', 'HandGrip_L'):
            assert mesh.find_socket(socket), (team, index, socket)
        ue.log('ER_FPS_FOREARMS_SAVED_PASS team=%s skin=%d weapons=%d mesh=%s' % (team,index,len(catalog.arsenal),mesh.get_name()))

for path in ['/Game/EclipseRecoil/Core/BP_ERCharacter', '/Game/EclipseRecoil/Core/BP_ERTrainingTarget']:
    defaults = ue.get_default_object(ue.EditorAssetLibrary.load_blueprint_class(path))
    body = defaults.first_person_body
    assert math.dist(point(body.relative_location),(-11.2263,1.4908,-159.9167)) < .001
    assert point(body.relative_scale3d) == (1,1,1)
    assert defaults.first_person_rifle.get_editor_property('absolute_scale')
    for team in ['alpha','omega']:
        assert [x.first_person_mesh for x in defaults.get_editor_property(team+'_skins')] == [x.first_person_mesh for x in catalog.get_editor_property(team+'_skins')]

ue.log('ER_FPS_FOREARMS_SAVED_COMPLETE skins=%d weapons=%d frame_preserved=1' % (len(catalog.alpha_skins)+len(catalog.omega_skins),len(catalog.arsenal)))
