"""Unreal commandlet: verify retired warehouse packages and references stay absent."""
import unreal as ue
art='/Game/EclipseRecoil/Art/'
a=ue.EditorAssetLibrary;r=ue.AssetRegistryHelpers.get_asset_registry();r.search_all_assets(True)
options=ue.AssetRegistryDependencyOptions(True,True,True,True,True)
def retired(path):
    return path.startswith(art+'FireTraining/') and not path.startswith(art+'FireTraining/Procedural/')
for item in r.get_assets_by_path('/Game/EclipseRecoil',recursive=True):
    package=str(item.package_name)
    if retired(package):raise RuntimeError('Retired package remains '+package)
    for dependency in r.get_dependencies(package,options):
        if retired(str(dependency)):raise RuntimeError('Retired dependency '+package+' -> '+str(dependency))
catalog=a.load_asset(art+'SharedMaterials/DA_SharedMapSurfaces')
if not catalog:raise RuntimeError('Missing shared surface catalog')
surfaces={asset.get_path_name() for asset in catalog.get_editor_property('surfaces') if asset}
for name in ['CentralBuilding','MiddleEasternAlleys','FireTraining','Rooms','Village']:
    recipe=a.load_asset(art+'MapTemplates/DA_'+name)
    if not recipe:raise RuntimeError('Missing recipe '+name)
    library=recipe.get_editor_property('theme_library')
    if (not library or not recipe.get_editor_property('require_shared_surfaces')
            or not library.get_editor_property('require_shared_surfaces')
            or library.get_editor_property('shared_surfaces') != catalog):
        raise RuntimeError('Missing shared palette binding '+name)
    for theme in library.get_editor_property('themes'):
        for prop in ['wall','floor','ceiling','shell_steel','ladder_steel','deck_steel']:
            finish=theme.get_editor_property(prop)
            if not finish or finish.get_path_name() not in surfaces:
                raise RuntimeError('Missing or foreign shared finish '+name+' '+prop)
print('ER_WAREHOUSE_FRESH_VERIFY_PASS templates=5')
