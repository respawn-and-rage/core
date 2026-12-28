"""Migrate the Central Building route preview to native PCG (revision 2)."""
from hashlib import sha256
from pathlib import Path
import math
import shutil

import unreal as ue


def digest(path):
    return sha256(path.read_bytes()).hexdigest()


def backup(path):
    checksum = digest(path)
    copy = root / 'Saved/Backups/CentralRoutesV2' / checksum / path.name
    copy.parent.mkdir(parents=True, exist_ok=True)
    if not copy.exists():
        shutil.copy2(path, copy)
    if digest(copy) != checksum:
        raise RuntimeError('Invalid preview backup ' + str(copy))


def save(asset):
    if not assets.save_loaded_asset(asset, False):
        raise RuntimeError('Cannot save ' + asset.get_path_name())


def record_lengths(preview):
    # Each crossing is an independent open polyline. Store its length in cm
    # as a constant double on the points so the native loader preserves it.
    crossings, _ = preview.get_editor_property('data').get_typed_inputs_by_pin_label('Crossings')
    if not crossings:
        raise RuntimeError('Missing crossing paths')
    changed = False
    for route in crossings:
        points = route.get_points()
        positions = [point.transform.translation for point in points]
        segments = [(b - a).length() for a, b in zip(positions, positions[1:])]
        length = sum(segments)
        if not segments or min(segments) <= 0 or not math.isfinite(length) or length < 100:
            raise RuntimeError('Invalid crossing length')
        metadata = route.mutable_metadata()
        if metadata.bp_has_attribute('PathLength'):
            if not all(math.isclose(ue.PCGMetadataAccessorHelpers.get_double_attribute(
                    point, metadata, 'PathLength'), length) for point in points):
                raise RuntimeError('Unexpected stored crossing length')
            continue
        if not changed:
            backup(directory / (preview.get_name() + '.uasset'))
            preview.modify()
            changed = True
        metadata.modify()
        if not metadata.create_double_attribute('PathLength', length, False):
            raise RuntimeError('Cannot store crossing length')
    if changed:
        save(preview)


root = Path(ue.Paths.project_dir())
directory = root / 'Assets/maps/Content/EclipseRecoil/Art/MapTemplates/IndustrialPCG'
protected = {path: digest(path) for path in [*directory.parents[2].glob('Maps/*.umap'),
             *directory.parent.glob('*.uasset')]}
assets = ue.EditorAssetLibrary
folder = '/Game/EclipseRecoil/Art/MapTemplates/IndustrialPCG'
template = assets.load_asset('/Game/EclipseRecoil/Art/MapTemplates/DA_CentralBuilding')
if not template:
    raise RuntimeError('Create the industrial recipe first')
revision = template.get_editor_property('revision')
versions = {7: 'SketchfabTextures', 6: 'DenseCover', 5: 'FactoryFinishes',
            4: 'PreferredLadders', 3: 'Ladders'}
suffix = versions.get(min(revision, 7), 'Evolution')
data_path = folder + '/DA_CentralBuilding_42_' + suffix
if assets.does_asset_exist(data_path):
    data = assets.load_asset(data_path)
else:
    data = template.save_pcg_preview(data_path, 42)
if not data:
    raise RuntimeError('Cannot load or create PCG preview')

record_lengths(data)
graph_path = folder + '/PCG_CentralBuildingRoutes'
registry = ue.AssetRegistryHelpers.get_asset_registry()
registry.search_all_assets(True)
if assets.does_asset_exist(graph_path):
    graph = assets.load_asset(graph_path)
    nodes = list(graph.get_editor_property('nodes'))
    loaders = [node for node in nodes if isinstance(node.get_settings(), ue.PCGLoadDataAssetSettings)]
    if len(loaders) != 1 or len(nodes) > 2:
        raise RuntimeError('Unexpected route preview graph')
    loader = loaders[0]
    settings = loader.get_settings()
    edges = graph.get_all_edges()
    if len(nodes) == 2:
        analyzer = next(node for node in nodes if node != loader)
        if (not analyzer.get_settings().get_class().get_name().endswith('WritePathPropertiesSettings')
                or len(edges) != 2):
            raise RuntimeError('Unexpected analysis node or wiring')
        if registry.get_referencers(graph_path, ue.AssetRegistryDependencyOptions(True, True, True, True, True)):
            raise RuntimeError('Route graph has external references')
        backup(directory / 'PCG_CentralBuildingRoutes.uasset')
        graph.modify()
        graph.remove_node(analyzer)
    elif (len(edges) != 1 or edges[0].input_pin.get_outer() != loader
          or str(edges[0].input_pin.properties.label) != 'Crossings'
          or edges[0].output_pin.get_outer() != graph.get_output_node()):
        raise RuntimeError('Unexpected route preview wiring')
    elif settings.get_editor_property('asset') == data:
        graph = None
    else:
        backup(directory / 'PCG_CentralBuildingRoutes.uasset')
else:
    graph = ue.AssetToolsHelpers.get_asset_tools().create_asset(
        'PCG_CentralBuildingRoutes', folder, ue.PCGGraph, ue.PCGGraphFactory())
    loader, settings = graph.add_node_of_type(ue.PCGLoadDataAssetSettings)
if graph:
    settings.set_editor_property('asset', data)
    if not graph.get_all_edges() and not graph.add_edge(loader, 'Crossings', graph.get_output_node(), 'Out'):
        raise RuntimeError('Cannot connect crossing paths')
    save(graph)
if any(digest(path) != checksum for path, checksum in protected.items()):
    raise RuntimeError('Protected map or template changed')
print('ER_INDUSTRIAL_PCG_PREVIEW_COMPLETE ' + graph_path)
