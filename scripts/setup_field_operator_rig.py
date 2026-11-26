"""Build the optimized Manny study and its FPS forearms. Run in Unreal Editor Python."""
import gzip
import hashlib
import runpy
import json
from datetime import datetime
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import unreal as u

root=Path(u.Paths.project_dir()).resolve()
source=root/'Assets/characters/SourceAssets/FieldOperatorRig'
build_geometry=runpy.run_path(str(root/'scripts/field_operator_geometry.py'))['build_geometry']
study='/Game/EclipseRecoil/Characters/Studies/FieldOperatorRebuild'
folder=study+'/Rig'
body_path=folder+'/SK_FieldOperator_Manny'
arms_path='/Game/EclipseRecoil/Characters/Teams/Studies/FieldOperator/SK_FieldOperator_Forearms'
donor_path='/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple'
fps_path='/Game/EclipseRecoil/Characters/Teams/FieldOperator/SK_FieldOperator_Forearms'
A=u.EditorAssetLibrary
E=u.MaterialEditingLibrary
tools=u.AssetToolsHelpers.get_asset_tools()
def file(path): return (root/'Content'/path.removeprefix('/Game/')).with_suffix('.uasset')
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
protected=[file(p) for p in [donor_path,fps_path,'/Game/Characters/Mannequins/Meshes/SK_Mannequin','/Game/EclipseRecoil/Characters/FirstPerson/SKEL_ER_FirstPerson']]
protected.append(file(study+'/L_FieldOperatorRebuild_Depot').with_suffix('.umap'))
protected+=list((root/'Content/EclipseRecoil/Core').glob('*.uasset'))+list(file(study+'/SM_FieldOperatorRebuild').parent.glob('*.uasset'))
before={p:sha(p) for p in protected}
backup=root/'Saved/AssetBackups'/('OperatorRig-'+datetime.now().strftime('%Y%m%d-%H%M%S-%f')+'.zip')
backup.parent.mkdir(parents=True,exist_ok=True)
with ZipFile(backup,'w',ZIP_DEFLATED) as z:
    for p in [*file(body_path).parent.glob('*.uasset'),*file(body_path).parent.glob('*.umap'),file(arms_path)]:
        if p.exists():z.write(p,p.relative_to(root))
A.make_directory(folder)
A.make_directory(arms_path.rsplit('/',1)[0])
def existing(path):
    return A.load_asset(path) if A.does_asset_exist(path) else None
def save(asset):assert A.save_loaded_asset(asset,False),asset
def make_materials():
    mask_path=folder+'/T_OP_UniformMask'
    mask=existing(mask_path)
    if not mask:
        task=u.AssetImportTask()
        task.filename=str(source/'T_OP_UniformMask.png');task.destination_path=folder;task.automated=True
        tools.import_asset_tasks([task])
        mask=A.load_asset(mask_path)
        mask.set_editor_property('srgb',False)
        mask.set_editor_property('compression_settings',u.TextureCompressionSettings.TC_MASKS)
        save(mask)
    def connect(a,p,b,q):assert E.connect_material_expressions(a,p,b,q)
    for name in ['RebuildTextile','RebuildShell']:
        path=folder+'/M_OP_Team'+name.removeprefix('Rebuild')
        m=existing(path)
        if not m:
            m=A.duplicate_asset(study+'/M_OP_'+name,path)
            original=E.get_material_property_input_node(m,u.MaterialProperty.MP_BASE_COLOR)
            assert original
            new=lambda cls,x,y:E.create_material_expression(m,cls,x,y)
            tint=new(u.MaterialExpressionVectorParameter,-600,-650)
            tint.set_editor_property('parameter_name','UniformTint')
            tint.set_editor_property('default_value',u.LinearColor(1,1,1,1))
            sample=new(u.MaterialExpressionTextureSample,-600,-400)
            sample.set_editor_property('texture',mask)
            sample.set_editor_property('sampler_type',u.MaterialSamplerType.SAMPLERTYPE_MASKS)
            gray=new(u.MaterialExpressionDesaturation,-420,-750)
            connect(original,'RGB',gray,'')
            multiply=new(u.MaterialExpressionMultiply,-210,-650)
            connect(gray,'',multiply,'A');connect(tint,'',multiply,'B')
            mix=new(u.MaterialExpressionLinearInterpolate,40,-300)
            connect(original,'RGB',mix,'A');connect(multiply,'',mix,'B');connect(sample,'R',mix,'Alpha')
            assert E.connect_material_property(mix,'',u.MaterialProperty.MP_BASE_COLOR)
            E.recompile_material(m);save(m)
        if not m.get_editor_property('used_with_skeletal_mesh'):
            m.set_editor_property('used_with_skeletal_mesh',True)
            E.recompile_material(m);save(m)
        for team,tint in [('Alpha',(.46,1.06,2.12)),('Omega',(2.16,.94,.34))]:
            key=folder+'/MI_OP_'+team+'_'+name
            instance=existing(key) or tools.create_asset(key.rsplit('/',1)[1],folder,u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew())
            E.set_material_instance_parent(instance,m)
            E.set_material_instance_vector_parameter_value(instance,'UniformTint',u.LinearColor(*tint,1))
            E.update_material_instance(instance);save(instance)

make_materials()
manny=A.load_asset(donor_path)
skeleton=manny.skeleton
body=existing(body_path)
# Jacket and sleeves are one welded garment; see merge_upper_garment.py beside the source files.
skin_file=source/'MannySkinMerged_LOD0.json.gz'
skin_revision=sha(skin_file)
def read_skin(path,bind_skeleton,glove_target=()):
    dm,names,weights=build_geometry(path,glove_target)
    mats={name:A.load_asset(study+'/M_OP_'+name) for name in names}
    bw=u.GeometryScript_BoneWeights
    bw.copy_bones_from_skeleton(bind_skeleton,dm)
    indices={str(b.name):b.index for b in dm.get_all_bones_info()[1]}
    dm.mesh_create_bone_weights()
    for i,ws in enumerate(weights):
        assert dm.set_vertex_bone_weights(i,[u.GeometryScriptBoneWeight(indices[k],v) for k,v in ws.items()])[1]
    return dm,mats

if not body or A.get_metadata_tag(body,'FieldOperatorSkinHash')!=skin_revision:
    dm,mats=read_skin(skin_file,skeleton)
    options=u.GeometryScriptCreateNewSkeletalMeshAssetOptions(materials=mats,enable_recompute_tangents=True)
    if body:
        write=u.GeometryScriptCopyMeshToAssetOptions(replace_materials=True,new_materials=list(mats.values()),new_material_slot_names=list(mats.keys()))
        _,outcome=u.GeometryScript_AssetUtils.copy_mesh_to_skeletal_mesh(dm,body,write,u.GeometryScriptMeshWriteLOD(lod_index=0))
    else:
        body,outcome=u.GeometryScript_NewAssetUtils.create_new_skeletal_mesh_asset_from_mesh(dm,skeleton,body_path,options)
    assert outcome==u.GeometryScriptOutcomePins.SUCCESS and body.skeleton==skeleton
    assert [str(s.material_slot_name) for s in body.materials]==list(mats)
    A.set_metadata_tag(body,'FieldOperatorSkinHash',skin_revision)
    save(body)
def add_glove_finish(material):
    if A.get_metadata_tag(material,'OperatorGloveFinish')=='1':
        return
    def node(cls,x,y):return E.create_material_expression(material,cls,x,y)
    def wire(a,p,b,q):assert E.connect_material_expressions(a,p,b,q)
    coord=node(u.MaterialExpressionTextureCoordinate,-900,-600)
    channel=node(u.MaterialExpressionComponentMask,-700,-600)
    channel.set_editor_property('r',True);channel.set_editor_property('g',False)
    wire(coord,'',channel,'')
    offset=node(u.MaterialExpressionSubtract,-500,-600);offset.set_editor_property('const_b',1.)
    wire(channel,'',offset,'A')
    selector=node(u.MaterialExpressionSaturate,-290,-600);wire(offset,'',selector,'')
    for row,(suffix,prop,pin,compression,sampler) in enumerate([
        ('',u.MaterialProperty.MP_BASE_COLOR,'RGB',None,None),
        ('_N',u.MaterialProperty.MP_NORMAL,'RGB',u.TextureCompressionSettings.TC_NORMALMAP,u.MaterialSamplerType.SAMPLERTYPE_NORMAL),
        ('_R',u.MaterialProperty.MP_ROUGHNESS,'R',u.TextureCompressionSettings.TC_MASKS,u.MaterialSamplerType.SAMPLERTYPE_MASKS)]):
        key='T_OP_GloveLeather'+suffix
        tex=existing(folder+'/'+key)
        if not tex:
            task=u.AssetImportTask();task.filename=str(source/(key+'.png'))
            task.destination_path=folder;task.automated=True
            tools.import_asset_tasks([task]);tex=A.load_asset(folder+'/'+key)
            if compression:
                tex.set_editor_property('compression_settings',compression);tex.set_editor_property('srgb',False)
            save(tex)
        original=E.get_material_property_input_node(material,prop)
        sample=node(u.MaterialExpressionTextureSample,-450,-310+row*290)
        sample.set_editor_property('texture',tex)
        if sampler:sample.set_editor_property('sampler_type',sampler)
        mix=node(u.MaterialExpressionLinearInterpolate,130,-310+row*290)
        wire(original,pin,mix,'A');wire(sample,pin,mix,'B');wire(selector,'',mix,'Alpha')
        assert E.connect_material_property(mix,'',prop)
    A.set_metadata_tag(material,'OperatorGloveFinish','1')
    E.recompile_material(material);save(material)

def finish_helmet_cover(material):
    if A.get_metadata_tag(material,'OperatorHelmetCloth')=='1':
        return
    color=E.get_material_property_input_node(material,u.MaterialProperty.MP_BASE_COLOR)
    assert isinstance(color,u.MaterialExpressionTextureSample)
    mask=E.create_material_expression(material,u.MaterialExpressionTextureSample,-610,-350)
    mask.set_editor_property('texture',A.load_asset(folder+'/T_OP_UniformMask'))
    mask.set_editor_property('sampler_type',u.MaterialSamplerType.SAMPLERTYPE_MASKS)
    pigment=E.create_material_expression(material,u.MaterialExpressionConstant3Vector,-600,-540)
    pigment.set_editor_property('constant',u.LinearColor(.59,.63,.70,1.))
    dyed=E.create_material_expression(material,u.MaterialExpressionMultiply,-360,-530)
    mix=E.create_material_expression(material,u.MaterialExpressionLinearInterpolate,-110,-420)
    assert E.connect_material_expressions(color,'RGB',dyed,'A')
    assert E.connect_material_expressions(pigment,'',dyed,'B')
    assert E.connect_material_expressions(color,'RGB',mix,'A')
    assert E.connect_material_expressions(dyed,'',mix,'B')
    assert E.connect_material_expressions(mask,'R',mix,'Alpha')
    assert E.connect_material_property(mix,'',u.MaterialProperty.MP_BASE_COLOR)
    E.recompile_material(material)
    A.set_metadata_tag(material,'OperatorHelmetCloth','1')
    save(material)

def add_lens_reflection(material):
    path=folder+'/T_OP_LensVillage'
    cube=existing(path)
    if not cube:
        task=u.AssetImportTask()
        task.filename=str(source/'T_OP_LensVillage.hdr')
        task.destination_path=folder
        task.automated=True
        task.save=True
        tools.import_asset_tasks([task])
        cube=existing(path)
        save(cube)
    assert isinstance(cube,u.TextureCube)
    if cube.get_editor_property('lod_bias')!=2:
        cube.set_editor_property('lod_bias',2)
        save(cube)
    reflection_gain=.027
    if A.get_metadata_tag(material,'OperatorLensReflection')=='1':
        intensity=E.get_material_property_input_node(material,u.MaterialProperty.MP_EMISSIVE_COLOR)
        sample=E.get_inputs_for_material_expression(material,intensity)[0]
        if sample.get_editor_property('texture')!=cube or abs(intensity.get_editor_property('const_b')-reflection_gain)>1.e-5:
            sample.set_editor_property('texture',cube)
            intensity.set_editor_property('const_b',reflection_gain)
            E.recompile_material(material)
            save(material)
        return
    ray=E.create_material_expression(material,u.MaterialExpressionReflectionVectorWS,-800,660)
    sample=E.create_material_expression(material,u.MaterialExpressionTextureSample,-560,660)
    sample.set_editor_property('texture',cube)
    sample.set_editor_property('sampler_type',u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    assert E.connect_material_expressions(ray,'',sample,'UVs')
    intensity=E.create_material_expression(material,u.MaterialExpressionMultiply,-240,660)
    intensity.set_editor_property('const_b',reflection_gain)
    assert E.connect_material_expressions(sample,'RGB',intensity,'A')
    assert E.connect_material_property(intensity,'',u.MaterialProperty.MP_EMISSIVE_COLOR)
    E.recompile_material(material)
    A.set_metadata_tag(material,'OperatorLensReflection','1')
    save(material)

# Own the skeletal shader permutations without changing the static study.
slots=list(body.materials)
for slot in slots:
    name=str(slot.material_slot_name)
    path=folder+'/M_OP_Skin'+name.removeprefix('Rebuild')
    material=existing(path) or A.duplicate_asset(study+'/M_OP_'+name,path)
    if not material.get_editor_property('used_with_skeletal_mesh'):
        material.set_editor_property('used_with_skeletal_mesh',True)
        E.recompile_material(material);save(material)
    if name=='RebuildShell':
        finish_helmet_cover(material)
    if name=='RebuildOptic':
        add_lens_reflection(material)
    if name=='RebuildHide':
        add_glove_finish(material)
        if not material.get_editor_property('used_with_morph_targets'):
            material.set_editor_property('used_with_morph_targets',True)
            E.recompile_material(material);save(material)
    slot.material_interface=material
body.set_editor_property('materials',slots);save(body)
rig=A.load_asset(fps_path)
arms=existing(arms_path) or A.duplicate_asset(body_path,arms_path)
fps_file=source/'FPSReferenceArms.json.gz'
grip_file=source/'FPSGloveGripTargets.json.gz'
grip_path=folder+'/ABP_FieldOperator_GloveGrip'
fps_revision=sha(fps_file)+sha(grip_file)+'_grip2'
if A.get_metadata_tag(arms,'FieldOperatorFPSHash')!=fps_revision:
    assert u.ERCharacter.build_first_person_forearms(arms,body,rig,[],[]) and arms.skeleton==rig.skeleton
    dm,_=read_skin(fps_file,rig.skeleton)
    write=u.GeometryScriptCopyMeshToAssetOptions(replace_materials=True,new_materials=[s.material_interface for s in body.materials],new_material_slot_names=[s.material_slot_name for s in body.materials])
    _,outcome=u.GeometryScript_AssetUtils.copy_mesh_to_skeletal_mesh(dm,arms,write,u.GeometryScriptMeshWriteLOD(lod_index=0))
    assert outcome==u.GeometryScriptOutcomePins.SUCCESS and arms.skeleton==rig.skeleton
    with gzip.open(grip_file,'rt') as stream:
        grip_targets=json.load(stream)
    for target_name,vertices in grip_targets.items():
        target,_=read_skin(fps_file,rig.skeleton,vertices)
        options=u.GeometryScriptCopyMorphTargetToAssetOptions(overwrite_existing_target=True,copy_normals=True)
        _,outcome=u.GeometryScript_AssetUtils.copy_morph_target_to_skeletal_mesh(target,arms,target_name,options,u.GeometryScriptMeshWriteLOD(lod_index=0))
        assert outcome==u.GeometryScriptOutcomePins.SUCCESS,target_name
    grip_bp=existing(grip_path)
    if not grip_bp:
        factory=u.AnimBlueprintFactory()
        factory.set_editor_property('target_skeleton',rig.skeleton)
        grip_bp=tools.create_asset(grip_path.rsplit('/',1)[1],folder,u.AnimBlueprint,factory)
    assert grip_bp and u.ERCharacter.build_glove_grip_post_process(grip_bp,arms),'Glove post-process graph'
    save(grip_bp)
    assert set(grip_targets) <= set(arms.get_all_morph_target_names())
    A.set_metadata_tag(arms,'FieldOperatorFPSHash',fps_revision);save(arms)
# Generate each distance mesh directly from the approved skinned LOD0.
lod_profile = ((1., 1., 0.), (.62, .42, .018), (.32, .215, .010), (.14, .102, .005))
priority_bones = ['head', 'hand_l', 'hand_r']
priority_bones += [f'{digit}_{joint:02d}_{side}' for digit in ('thumb','index','middle','ring','pinky')
                   for joint in range(1,4) for side in ('l','r')]
lod_path = folder+'/LOD_FieldOperator_Manny'
settings = existing(lod_path)
lod_revision = skin_revision + str(lod_profile) + '_hands_head_2'
rebuild_body_lods = (not settings or body.get_editor_property('lod_settings') != settings
        or A.get_metadata_tag(body,'FieldOperatorLODHash') != lod_revision
        or u.SkeletalMeshEditorSubsystem.get_lod_count(body) != len(lod_profile))
if rebuild_body_lods:
    if not settings:
        factory = u.DataAssetFactory()
        factory.set_editor_property('data_asset_class',u.SkeletalMeshLODSettings)
        settings = tools.create_asset(lod_path.rsplit('/',1)[1],folder,u.SkeletalMeshLODSettings,factory)
    groups = []
    for index,(fraction,screen,hysteresis) in enumerate(lod_profile):
        group = u.SkeletalMeshLODGroupSettings()
        group.set_editor_property('screen_size',u.PerPlatformFloat(default=screen))
        group.set_editor_property('lod_hysteresis',hysteresis)
        if index:
            group.set_editor_property('bones_to_prioritize',priority_bones)
            group.set_editor_property('weight_of_prioritization',2.)
        reduction = group.get_editor_property('reduction_settings')
        reduction.set_editor_property('num_of_triangles_percentage',fraction)
        reduction.set_editor_property('num_of_vert_percentage',1.)
        reduction.set_editor_property('recalc_normals',False)
        reduction.set_editor_property('base_lod',0)
        group.set_editor_property('reduction_settings',reduction)
        groups.append(group)
    settings.set_editor_property('lod_groups',groups)
    save(settings)
    # Unreal copies group settings only into LOD slots that already exist.
    if u.SkeletalMeshEditorSubsystem.get_lod_count(body) != len(lod_profile):
        assert u.SkeletalMeshEditorSubsystem.regenerate_lod(body,len(lod_profile),True,False)
    body.set_editor_property('lod_settings',settings)
    assert u.SkeletalMeshEditorSubsystem.regenerate_lod(body,len(lod_profile),True,False)

body_triangles=29321
def count(mesh,lod=0):
    dm=u.DynamicMesh()
    res=u.GeometryScript_AssetUtils.copy_mesh_from_skeletal_mesh(mesh,dm,u.GeometryScriptCopyMeshFromAssetOptions(),u.GeometryScriptMeshReadLOD(lod_type=u.GeometryScriptLODType.RENDER_DATA,lod_index=lod))
    assert res[-1]==u.GeometryScriptOutcomePins.SUCCESS
    return dm.get_triangle_count()
stats={m.get_name():count(m) for m in [body,arms]}
assert stats[body.get_name()]==body_triangles and stats[arms.get_name()]==6344,stats
assert u.SkeletalMeshEditorSubsystem.get_lod_count(body)==len(lod_profile)
assert u.SkeletalMeshEditorSubsystem.get_lod_count(arms)==1
lod_counts=[count(body,i) for i in range(len(lod_profile))]
assert all(abs(n-body_triangles*ratio)<40 for n,(ratio,_,_) in zip(lod_counts,lod_profile)),lod_counts
if rebuild_body_lods:
    A.set_metadata_tag(body,'FieldOperatorLODHash',lod_revision)
    save(body)
u.log('FIELD_OPERATOR_BODY_LODS '+str(lod_counts))
# An isolated playable comparison with no catalog or pawn changes.
level_path=folder+'/L_FieldOperator_RigPreview'
if not A.does_asset_exist(level_path):
    levels=u.get_editor_subsystem(u.LevelEditorSubsystem)
    actors=u.get_editor_subsystem(u.EditorActorSubsystem)
    assert levels.load_level(study+'/L_FieldOperatorRebuild_Depot')
    world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
    static=next(a for a in actors.get_all_level_actors() if isinstance(a,u.StaticMeshActor)
                and a.static_mesh_component.static_mesh and a.static_mesh_component.static_mesh.get_name()=='SM_FieldOperatorRebuild')
    origin=static.get_actor_location()
    assert actors.destroy_actor(static)
    camera=next(a for a in actors.get_all_level_actors() if isinstance(a,u.CameraActor) and a.get_actor_label()=='Field Operator - Figure')
    eye=origin+u.Vector(-355,-4,110)
    camera.set_actor_location_and_rotation(eye,u.MathLibrary.find_look_at_rotation(eye,origin+u.Vector(0,0,94)),False,True)
    camera.get_component_by_class(u.CameraComponent).set_field_of_view(53.)
    light=actors.spawn_actor_from_class(u.PointLight,origin+u.Vector(-105,-65,140))
    lamp=light.get_component_by_class(u.PointLightComponent)
    lamp.set_mobility(u.ComponentMobility.MOVABLE);lamp.set_attenuation_radius(430);lamp.set_intensity(6);lamp.set_source_radius(28);lamp.set_cast_shadows(False)
    jog=A.load_asset('/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd')
    for team,y in [('Alpha',-57),('Omega',57)]:
        actor=actors.spawn_actor_from_class(u.SkeletalMeshActor,origin+u.Vector(0,y,0),u.Rotator(pitch=0,yaw=85,roll=0))
        actor.set_actor_label('Field Operator - '+team)
        comp=actor.skeletal_mesh_component
        comp.set_skeletal_mesh_asset(body)
        comp.set_editor_property('animation_mode',u.AnimationMode.ANIMATION_SINGLE_NODE)
        data=comp.get_editor_property('animation_data')
        data.set_editor_property('anim_to_play',jog)
        data.set_editor_property('saved_looping',True);data.set_editor_property('saved_playing',True)
        comp.set_editor_property('animation_data',data)
        for i,slot in enumerate(body.materials):
            name=str(slot.material_slot_name)
            if name in ('RebuildTextile','RebuildShell'):
                comp.set_material(i,A.load_asset(folder+'/MI_OP_'+team+'_'+name))
    assert u.EditorLoadingAndSavingUtils.save_map(world,level_path)
else:
    levels=u.get_editor_subsystem(u.LevelEditorSubsystem)
    assert levels.load_level(level_path)
    world=u.get_editor_subsystem(u.UnrealEditorSubsystem).get_editor_world()
    lights=u.GameplayStatics.get_all_actors_of_class(world,u.PointLight)
    fill,=[a for a in lights if (a.get_actor_location()-u.Vector(-970,-380,140)).length()<1.]
    lamp=fill.get_component_by_class(u.PointLightComponent)
    if abs(lamp.get_editor_property('intensity')-6.)>.01:
        lamp.set_intensity(6.)
        assert u.EditorLoadingAndSavingUtils.save_map(world,level_path)
assert all(sha(p)==v for p,v in before.items())
u.log('FIELD_OPERATOR_RIG_VERIFIED '+str(stats))
