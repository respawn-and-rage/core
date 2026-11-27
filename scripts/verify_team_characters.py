"""Check saved runtime defaults, rig, physics, grip sockets and world LODs."""
import unreal as u

A = u.EditorAssetLibrary
root = '/Game/EclipseRecoil/Characters/Teams/TacticalOperator/'
body = A.load_asset(root+'SK_TacticalOperator')
arms = A.load_asset('/Game/EclipseRecoil/Characters/FirstPerson/SK_ER_OperatorForearms')
assert body.physics_asset == A.load_asset(root+'PA_TacticalOperator')
assert all(body.find_socket(n) for n in ('HandGrip_R','HandGrip_L','ER_Palm_R','ER_Palm_L'))
assert u.SkeletalMeshEditorSubsystem.get_lod_count(body)==4
for i,n in enumerate((29031,17998,9288,4063)):
    mesh = u.DynamicMesh()
    _,result = u.GeometryScript_AssetUtils.copy_mesh_from_skeletal_mesh(body,mesh,
        u.GeometryScriptCopyMeshFromAssetOptions(),u.GeometryScriptMeshReadLOD(lod_type=u.GeometryScriptLODType.RENDER_DATA,lod_index=i))
    assert result==u.GeometryScriptOutcomePins.SUCCESS and mesh.get_triangle_count()==n,(i,n)
assert u.SkeletalMeshEditorSubsystem.get_lod_count(arms)==1
for name in ('Character','TrainingTarget','Corpse'):
    cdo = u.get_default_object(A.load_blueprint_class('/Game/EclipseRecoil/Core/BP_ER'+name))
    component = cdo.body if name=='Corpse' else cdo.mesh
    assert component.get_skeletal_mesh_asset()==body,(name,'world template',component.get_skeletal_mesh_asset())
    assert component.get_editor_property('physics_asset_override')==body.physics_asset
    if name=='Corpse':
        assert component.get_editor_property('animation_data').get_editor_property('anim_to_play')==cdo.alpha_appearance.corpse_pose
    if name!='Corpse':
        assert cdo.first_person_body.get_skeletal_mesh_asset()==arms,(name,'FPS template')
    for team in ('alpha','omega'):
        a = cdo.get_editor_property(team+'_appearance')
        assert a.export_text()==cdo.get_editor_property(team+'_skins')[0].export_text(),(name,team)
        assert a.mesh==body and a.first_person_mesh==arms
        assert a.corpse_pose.get_editor_property('skeleton')==body.skeleton==a.preview_walk.get_editor_property('skeleton')
        assert a.animation_class==A.load_blueprint_class('/Game/Variant_Shooter/Anims/ABP_TP_Rifle')
u.log('ER_TEAM_SAVED_COMPLETE')
