"""Detach, verify and retire an audited closed set of SharedMaterials packages."""
from datetime import datetime
from hashlib import file_digest, sha256
import json
import os
from pathlib import Path
import runpy
from zipfile import ZIP_DEFLATED, ZipFile

import unreal as ue


ROOT = Path(ue.Paths.project_dir()).resolve()
CONTENT = ROOT / 'Assets/maps/Content'
ART = '/Game/EclipseRecoil/Art/'
BASE = ART + 'SharedMaterials/'
CATALOG = BASE + 'DA_SharedMapSurfaces'
VENDOR = '/Game/TwinmotionMaterials'
RECEIPT = ROOT / 'Saved/AssetAudit/retired-shared-finishes.json'
MAPS = ('CentralBuilding', 'MiddleEasternAlleys', 'FireTraining', 'Rooms', 'Village', 'Town', 'Rocky')
SEEDS = (0, 42, 7919)
assets = ue.EditorAssetLibrary
registry = ue.AssetRegistryHelpers.get_asset_registry()
options = ue.AssetRegistryDependencyOptions(include_hard_package_references=True,
    include_soft_package_references=True, include_searchable_names=False,
    include_soft_management_references=True, include_hard_management_references=True)
manifest = runpy.run_path(str(ROOT / 'scripts/shared_material_catalog.py'))
sources = sorted({p for group in manifest['CATALOG']['families'].values() for p in group})
revision = manifest['CATALOG_REVISION']


def disk(package):
    return CONTENT / (package.removeprefix('/Game/') + '.uasset')


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


def verify_hashes(hashes):
    for name, expected in hashes.items():
        assert digest(CONTENT / name) == expected, name


def verify_backup(receipt):
    with ZipFile(receipt['archive']) as backup:
        for name, expected in receipt['backup_hashes'].items():
            with backup.open(name) as stream:
                assert file_digest(stream, 'sha256').hexdigest() == expected, name


def write_receipt(receipt):
    RECEIPT.parent.mkdir(parents=True, exist_ok=True)
    temporary = RECEIPT.with_suffix('.tmp')
    temporary.write_text(json.dumps(receipt, indent=2) + '\n')
    temporary.replace(RECEIPT)


def closure(packages):
    pending = list(packages)
    seen = set()
    while pending:
        package = pending.pop()
        if package.startswith(BASE) and package not in seen:
            seen.add(package)
            pending.extend(map(str, registry.get_dependencies(package, options) or ()))
    return seen


def referencers(packages):
    return {p: set(map(str, registry.get_referencers(p, options) or ())) for p in packages}


def verify_catalog(catalog):
    assert list(catalog.get_editor_property('source_packages')) == sources
    assert catalog.get_editor_property('revision') == revision
    expected = [BASE + 'Source' + source.removeprefix(VENDOR) for source in sources]
    surfaces = catalog.get_editor_property('surfaces')
    assert [surface.get_path_name().split('.')[0] for surface in surfaces] == expected
    assert set(map(str, registry.get_dependencies(CATALOG, options))) >= set(expected)


def generations():
    fingerprints = {}
    for name in MAPS:
        template = assets.load_asset(ART + 'MapTemplates/DA_' + name)
        for seed in SEEDS:
            assert template.validate_layout(seed), (name, seed)
            preview = template.create_pcg_preview(seed)
            tagged = preview.get_editor_property('data').get_editor_property('tagged_data')
            fingerprint = sha256()
            points = 0
            for entry in tagged:
                data = entry.get_editor_property('data').get_editor_property('data')
                fingerprint.update((str(entry.get_editor_property('pin')) + '\n').encode())
                points += data.get_num_points()
                for index in range(data.get_num_points()):
                    fingerprint.update((data.get_transform(index).export_text() + '\n').encode())
            assert points, (name, seed)
            fingerprints[f'{name}:{seed}'] = fingerprint.hexdigest()
    return fingerprints


def detach(catalog):
    installed_sources = list(catalog.get_editor_property('source_packages'))
    if installed_sources == sources:
        verify_catalog(catalog)
        ue.log('ER_SHARED_FINISHES_DETACHED already_complete=true')
        return
    assert len(installed_sources) == len(set(installed_sources)) == 72
    assert len(sources) == 43 and set(sources) < set(installed_sources)
    prior_revision = catalog.get_editor_property('revision')
    assert revision == prior_revision + 1, (revision, prior_revision)
    installed = dict(zip(installed_sources, catalog.get_editor_property('surfaces'), strict=True))
    paths = {source: surface.get_path_name().split('.')[0] for source, surface in installed.items()}
    assert all(path == BASE + 'Source' + source.removeprefix(VENDOR) for source, path in paths.items())
    retired = {paths[source] for source in set(installed_sources) - set(sources)}
    batch = closure(retired) - closure(paths[source] for source in sources)
    assert retired <= batch
    blockers = {p: sorted(rr - batch - {CATALOG}) for p, rr in referencers(batch).items()
                if rr - batch - {CATALOG}}
    assert not blockers, blockers
    for p in batch:
        path = disk(p)
        assert path.is_file() and not any(path.with_suffix(ext).exists() for ext in ('.uexp', '.ubulk', '.uptnl')), p

    fingerprints = generations()
    touched = {disk(p) for p in batch | {CATALOG}}
    backup_hashes = {f.relative_to(CONTENT).as_posix(): digest(f) for f in sorted(touched)}
    protected = {f.relative_to(CONTENT).as_posix(): digest(f) for f in CONTENT.rglob('*')
                 if f.suffix in ('.uasset', '.umap') and f not in touched}
    backup_path = ROOT.parent / 'asset-backups' / f'Shared-finishes-{datetime.now():%Y%m%d-%H%M%S-%f}.zip'
    backup_path.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(backup_path, 'x', ZIP_DEFLATED, compresslevel=1) as backup:
        for name in backup_hashes:
            backup.write(CONTENT / name, name)
        backup.writestr('hashes.json', json.dumps(backup_hashes, indent=2))
    receipt = dict(stage='backup', archive=str(backup_path), backup_hashes=backup_hashes,
                   protected=protected, packages=sorted(batch), finishes=sorted(retired),
                   bytes=sum(disk(p).stat().st_size for p in batch), prior_revision=prior_revision,
                   revision=revision, generations=fingerprints)
    verify_backup(receipt)
    write_receipt(receipt)

    catalog.set_editor_property('source_packages', sources)
    catalog.set_editor_property('surfaces', [installed[source] for source in sources])
    catalog.set_editor_property('revision', revision)
    assert generations() == fingerprints
    assert assets.save_loaded_asset(catalog, False)
    verify_hashes(protected)
    receipt.update(stage='detached', catalog_hash=digest(disk(CATALOG)))
    write_receipt(receipt)
    ue.log(f'ER_SHARED_FINISHES_DETACHED finishes={len(retired)} candidates={len(batch)} bytes={receipt["bytes"]}')


def verify_or_prune(catalog, mode):
    receipt = json.loads(RECEIPT.read_text())
    assert receipt['stage'] in ('backup', 'detached', 'verified', 'pruning', 'pruned')
    verify_catalog(catalog)
    if receipt['stage'] == 'backup':
        # The catalog save may have completed before the receipt was replaced.
        verify_backup(receipt)
        receipt.update(stage='detached', catalog_hash=digest(disk(CATALOG)))
    assert digest(disk(CATALOG)) == receipt['catalog_hash']
    verify_hashes(receipt['protected'])
    packages = set(receipt['packages'])
    batch = {p for p in packages if disk(p).is_file()}
    stage = receipt['stage']
    if stage in ('detached', 'verified'):
        assert batch == packages
    if stage == 'pruned':
        assert not batch
        assert not any(registry.get_assets_by_package_name(p) for p in packages)
    assert all(registry.get_assets_by_package_name(p) for p in batch)
    refs = referencers(packages)
    blockers = {p: sorted(rr - batch) for p, rr in refs.items() if rr - batch}
    assert not blockers, blockers
    assert generations() == receipt['generations']
    if mode == 'verify':
        if stage == 'detached':
            receipt['stage'] = 'verified'
            write_receipt(receipt)
        ue.log(f'ER_SHARED_FINISHES_VERIFIED stage={receipt["stage"]} outside_refs=0 recipes={len(MAPS)} seeds={len(SEEDS)} present={len(batch)}')
        return

    assert stage in ('verified', 'pruning', 'pruned'), 'Run verify in a fresh Unreal session before pruning'
    verify_backup(receipt)
    names = {disk(p).relative_to(CONTENT).as_posix() for p in batch}
    verify_hashes({name: receipt['backup_hashes'][name] for name in names})
    deletion_order = []
    while batch:
        leaves = {p for p in batch if not (refs[p] & batch) - {p}}
        assert leaves, 'Unexpected cycle in the retirement set'
        deletion_order.extend(sorted(leaves))
        batch -= leaves
    receipt['stage'] = 'pruning'
    write_receipt(receipt)
    for p in deletion_order:
        assert assets.delete_asset(p) and not disk(p).exists(), p
    verify_hashes(receipt['protected'])
    assert digest(disk(CATALOG)) == receipt['catalog_hash']
    receipt['stage'] = 'pruned'
    write_receipt(receipt)
    ue.log(f'ER_SHARED_FINISHES_PRUNED packages={len(packages)} bytes={receipt["bytes"]}')


registry.search_all_assets(True)
registry.wait_for_completion()
catalog = assets.load_asset(CATALOG)
assert catalog
mode = os.environ.get('ER_RETIRE_SHARED_FINISHES', 'verify')
if mode == 'detach':
    detach(catalog)
elif mode in ('verify', 'prune'):
    verify_or_prune(catalog, mode)
else:
    raise ValueError(mode)
