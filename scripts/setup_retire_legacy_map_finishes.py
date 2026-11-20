"""Replace retired map finish fallbacks, then delete the audited packages in Unreal.

Set RR_LEGACY_FINISH_MODE to detach, verify or prune. Capture Maps.AssetUsage
and Audio before detach, after detach and after prune in the corresponding Saved/Testing
legacy-map-finishes-*.log files. Each editor run must use a fresh process.
"""
from datetime import datetime
from hashlib import file_digest
import json
import os
from pathlib import Path
import re
from zipfile import ZIP_DEFLATED, ZipFile

import unreal as ue


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


def verify_hashes(root, hashes):
    for relative, expected in hashes.items():
        assert digest(root / relative) == expected, relative


def verify_backup(receipt):
    with ZipFile(receipt['archive']) as archive:
        for name, expected in receipt['backup_hashes'].items():
            with archive.open(name) as stream:
                assert file_digest(stream, 'sha256').hexdigest() == expected, name


def save_receipt(path, receipt):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix('.tmp')
    temporary.write_text(json.dumps(receipt, indent=2) + '\n')
    temporary.replace(path)


def capture(root, name):
    log = (root / 'Saved/Testing' / name).read_text()
    for test in ('EclipseRecoil.Maps.AssetUsage', 'EclipseRecoil.Audio.SurfaceQueries'):
        assert f'Result={{Success}} Name={{{test.rsplit(".", 1)[1]}}} Path={{{test}}}' in log, test
    layouts = sorted(re.findall(r'ER_MAP_ASSET_LAYOUT (\w+ \d+ \d+)', log))
    surfaces = sorted(re.findall(r'ER_MAP_ASSET_SURFACE (\S+ \d+ \S+)', log))
    assert len(layouts) == 28 and len(surfaces) == 41, name
    return dict(layouts=layouts, surfaces=surfaces)


def main():
    root = Path(ue.Paths.project_dir()).resolve()
    art = '/Game/EclipseRecoil/Art/'
    legacy = {art + path for path in (
        'ProceduralTextures/M_ER_PBR_asphalt_02',
        'Industrial/SketchfabTextures/M_ER_SF_concrete_seamless',
        'Industrial/SketchfabTextures/M_ER_SF_steel_irregular',
        'MiddleEasternAlleys/M_ER_AlleyPlaster',
        'MiddleEasternAlleys/M_ER_AlleyRoof',
    )}
    candidates = legacy | {art + path for path in (
        'Industrial/SketchfabTextures/concrete_seamless/T_ER_SF_concrete_seamless_AO',
        'Industrial/SketchfabTextures/concrete_seamless/T_ER_SF_concrete_seamless_Color',
        'Industrial/SketchfabTextures/concrete_seamless/T_ER_SF_concrete_seamless_Normal',
        'Industrial/SketchfabTextures/concrete_seamless/T_ER_SF_concrete_seamless_Roughness',
        'Industrial/SketchfabTextures/steel_irregular/T_ER_SF_steel_irregular_AO',
        'Industrial/SketchfabTextures/steel_irregular/T_ER_SF_steel_irregular_Color',
        'Industrial/SketchfabTextures/steel_irregular/T_ER_SF_steel_irregular_Metallic',
        'Industrial/SketchfabTextures/steel_irregular/T_ER_SF_steel_irregular_Normal',
        'Industrial/SketchfabTextures/steel_irregular/T_ER_SF_steel_irregular_Roughness',
        'ProceduralTextures/asphalt_02/T_ER_asphalt_02_AO',
        'ProceduralTextures/asphalt_02/T_ER_asphalt_02_Color',
        'ProceduralTextures/asphalt_02/T_ER_asphalt_02_Normal',
        'ProceduralTextures/asphalt_02/T_ER_asphalt_02_Roughness',
    )}
    footsteps = '/Game/EclipseRecoil/Audio/Footsteps/DA_ER_Footsteps'
    fence = art + 'Industrial/SM_ER_AluminiumFenceModule'
    registry = ue.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    registry.wait_for_completion()
    options = ue.AssetRegistryDependencyOptions(include_hard_package_references=True,
        include_soft_package_references=True, include_searchable_names=False,
        include_soft_management_references=True, include_hard_management_references=True)
    assets = ue.EditorAssetLibrary
    def load(path):
        asset = assets.load_asset(path)
        assert asset, path
        return asset
    def package(asset):
        return asset.get_path_name().split('.')[0] if asset else None
    def disk(path):
        return root/'Assets'/('weapons' if path == footsteps else 'maps')/'Content'/(path.removeprefix('/Game/')+('.umap' if '/Maps/' in path else '.uasset'))
    recipe_names = ('CentralBuilding', 'FireTraining', 'MiddleEasternAlleys', 'Rooms')
    level_names = ('CentralBuilding', 'FireTraining')
    owned = {art + 'MapTemplates/DA_' + name for name in recipe_names}
    owned |= {fence, footsteps} | {'/Game/EclipseRecoil/Maps/L_' + name for name in level_names}
    receipt_path = root / 'Saved/AssetAudit/legacy-map-finishes.json'
    receipt = json.loads(receipt_path.read_text()) if receipt_path.exists() else None
    mode = os.environ.get('RR_LEGACY_FINISH_MODE', 'verify')
    refs = {p: sorted(set(map(str, registry.get_referencers(p, options) or ())) - candidates)
            for p in sorted(candidates)}
    blockers = {p: refs[p] for p in refs if refs[p]}
    present = {p for p in candidates if disk(p).is_file()}

    if mode in ('verify', 'prune'):
        assert receipt and set(receipt['candidates']) == candidates
        stage = receipt['stage']
        assert stage in ('detached', 'verified', 'pruning', 'pruned'), stage
        assert not blockers, blockers
        verify_hashes(root, receipt['protected'])
        verify_hashes(root, receipt['modified'])
        if stage in ('detached', 'verified'):
            assert present == candidates
        if stage == 'pruned':
            assert not present and not any(registry.get_assets_by_package_name(p) for p in candidates)
            assert capture(root, 'legacy-map-finishes-after-prune.log') == receipt['capture']
        assert capture(root, 'legacy-map-finishes-after-detach.log') == receipt['capture']

        if mode == 'verify' or stage == 'pruned':
            if stage == 'detached':
                receipt['stage'] = 'verified'
                save_receipt(receipt_path, receipt)
            ue.log(f'ER_LEGACY_FINISH_VERIFIED stage={receipt["stage"]} outside_refs=0 present={len(present)}')
            return

        assert stage in ('verified', 'pruning'), 'Verify the detached packages before pruning'
        verify_backup(receipt)
        names = {disk(p).relative_to(root).as_posix() for p in present}
        verify_hashes(root, {name: receipt['backup_hashes'][name] for name in names})
        receipt['stage'] = 'pruning'
        save_receipt(receipt_path, receipt)
        while present:
            leaves = sorted(p for p in present if not
                            (set(map(str, registry.get_referencers(p, options) or ())) & present) - {p})
            assert leaves, 'Unexpected dependency cycle among retired packages'
            assert assets.delete_loaded_assets([load(p) for p in leaves])
            assert not any(disk(p).exists() for p in leaves)
            present.difference_update(leaves)
        verify_hashes(root, receipt['protected'])
        verify_hashes(root, receipt['modified'])
        receipt['stage'] = 'pruned'
        save_receipt(receipt_path, receipt)
        ue.log(f'ER_LEGACY_FINISH_PRUNED packages={len(candidates)} bytes={sum(receipt["candidates"].values())}')
        return

    assert mode == 'detach', mode
    if receipt and receipt['stage'] != 'backup':
        verify_hashes(root, receipt['modified'])
        ue.log('ER_LEGACY_FINISH_DETACHED already_complete=true')
        return
    assert present == candidates
    outside = {r for paths in blockers.values() for r in paths}
    expected = outside <= owned if receipt else outside == owned
    assert expected, blockers
    if receipt:
        verify_backup(receipt)
        verify_hashes(root, receipt['protected'])
    else:
        before = capture(root, 'legacy-map-finishes-before.log')
        touched = {disk(p) for p in candidates | owned}
        for path in touched:
            assert path.is_file() and not any(path.with_suffix(ext).exists()
                for ext in ('.uexp', '.ubulk', '.uptnl')), path
        hashes = {p.relative_to(root).as_posix(): digest(p) for p in sorted(touched)}
        protected = {p.relative_to(root).as_posix(): digest(p)
                     for top in (root / 'Assets/maps/Content', root / 'Assets/weapons/Content')
                     for p in top.rglob('*') if p.suffix in ('.uasset', '.umap') and p not in touched}
        backup = root.parent / 'asset-backups' / f'Legacy-map-finishes-{datetime.now():%Y%m%d-%H%M%S-%f}.zip'
        backup.parent.mkdir(parents=True, exist_ok=True)
        with ZipFile(backup, 'x', ZIP_DEFLATED, compresslevel=1) as archive:
            for name in hashes:
                archive.write(root / name, name)
            archive.writestr('hashes.json', json.dumps(hashes, indent=2))
        receipt = dict(stage='backup', archive=str(backup), backup_hashes=hashes, protected=protected,
                       capture=before,
                       candidates={p: disk(p).stat().st_size for p in sorted(candidates)},
                       before_outside_references=refs, modified_packages=sorted(owned))
        verify_backup(receipt)
        save_receipt(receipt_path, receipt)

    recipes = {name: load(art + 'MapTemplates/DA_' + name) for name in recipe_names}
    changes={}

    def palette(template):
        library = template.get_editor_property('theme_library')
        assert template.get_editor_property('require_shared_surfaces') and library.get_editor_property('require_shared_surfaces')
        selected, = library.get_editor_property('themes')
        materials = selected.get_editor_property('materials')
        return dict(wall=selected.get_editor_property('wall'),floor=selected.get_editor_property('floor'),
                    ceiling=selected.get_editor_property('ceiling'),ladder=selected.get_editor_property('ladder_steel'),
                    wood=materials[3],metal=materials[5],concrete=materials[2],ground=selected.get_editor_property('grounds')[0])

    def replace(obj, owner, prop, role, roles):
        old=obj.get_editor_property(prop)
        if package(old) in legacy:
            new=roles[role]
            assert new and package(new) not in legacy
            obj.set_editor_property(prop,new)
            changes[owner+'.'+prop]={'from':package(old),'to':package(new)}

    for name,field,arrays,scalars in (
        ('CentralBuilding','central_building',('concrete_surfaces',),{'steel_surface':'metal','deck_surface':'ladder'}),
        ('FireTraining','fire_training',('concrete_surfaces',),{'steel_surface':'metal','deck_surface':'ladder','ground_surface':'ground'}),
        ('MiddleEasternAlleys','town',(),{'wall_surface':'wall','roof_surface':'floor','road_surface':'floor','iron_surface':'metal'}),
        ('Rooms','rooms',(),{}),
    ):
        template=recipes[name]
        change_count=len(changes)
        roles=palette(template); recipe=template.get_editor_property(field)
        for key in arrays:
            before = list(recipe.get_editor_property(key))
            after = [a for a in before if package(a) not in legacy]
            if before != after:
                recipe.set_editor_property(key,after)
                changes[name+'.'+key]={'from':[package(a) for a in before],'to':[package(a) for a in after]}
        for key,role in scalars.items():replace(recipe,name,key,role,roles)
        if name=='Rooms':
            themes=list(recipe.get_editor_property('themes'))
            for i,theme in enumerate(themes):
                for role in ('wall','floor','ceiling','wood'):replace(theme,f'Rooms.theme[{i}]',role,role,roles)
            recipe.set_editor_property('themes',themes)
        if len(changes) != change_count:
            template.set_editor_property(field,recipe)
            for seed in (0,42,73,7919):
                assert template.validate_layout(seed,3), (name,seed)
            assert assets.save_loaded_asset(template,False)

    mesh=load(fence)
    for index,slot in enumerate(mesh.get_editor_property('static_materials')):
        old=slot.get_editor_property('material_interface')
        if package(old) in legacy:
            new=palette(recipes['CentralBuilding'])['ladder']
            mesh.set_material(index,new)
            changes[f'fence.material[{index}]']={'from':package(old),'to':package(new)}
    if any(field.startswith('fence.') for field in changes):
        assert assets.save_loaded_asset(mesh,False)

    table=load(footsteps); before=dict(table.get_editor_property('material_surfaces'))
    after={a:v for a,v in before.items() if package(a) not in legacy}
    if before != after:
        changes['footsteps.aliases_removed']=sorted(package(a) for a in before if a not in after)
        table.set_editor_property('material_surfaces',after)
        assert assets.save_loaded_asset(table,False)

    level_editor=ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    editor_actors=ue.get_editor_subsystem(ue.EditorActorSubsystem)
    for name in level_names:
        assert level_editor.load_level('/Game/EclipseRecoil/Maps/L_'+name)
        instances=[a for a in editor_actors.get_all_level_actors() if isinstance(a,ue.ERProceduralMap)]
        assert len(instances)==1,(name,len(instances))
        actor,=instances
        replace(actor,'L_'+name,'floor_surface','ground',palette(recipes[name]))
        if 'L_'+name+'.floor_surface' in changes:
            assert level_editor.save_current_level()
    verify_hashes(root, receipt['protected'])
    receipt['changed_fields'] = {**receipt.get('changed_fields', {}), **changes}
    receipt['modified'] = {disk(p).relative_to(root).as_posix(): digest(disk(p)) for p in sorted(owned)}
    receipt['stage'] = 'detached'
    save_receipt(receipt_path, receipt)
    ue.log(f'ER_LEGACY_FINISH_DETACHED packages={len(owned)} changed_fields={len(changes)}')


main()
