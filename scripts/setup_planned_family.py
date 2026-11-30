"""Turn the Planned family on in every generated template: each match seed then plays an elite of the
map lab's plan archive (ERPlanArchive) in the template's district style and theme.

Run with UnrealEditor-Cmd -run=pythonscript -script=scripts/setup_planned_family.py after building the
editor. Only the seven DA_<template> recipes change (PlannedFamily on, Revision + 1, marker tag);
every other map package is hashed before and after. A verified rollback ZIP of the seven recipes is
kept in Saved/PlannedFamilyBackup. Each recipe must build every sampled seed at every sampled team
size with the flag on before it is saved. Running it again changes nothing.
"""
from pathlib import Path
import hashlib
import json
import zipfile

import unreal as ue

TEMPLATES = ('Town', 'MiddleEasternAlleys', 'Ruins', 'CentralBuilding', 'Village', 'FireTraining', 'Rocky')
MARKER = 'ERPlannedFamilyRevision'
SEEDS = (*range(16), 7919, -17, 2147483647, -2147483648)
TEAMS = (0, 1, 2, 3, 4, 8, 16)

assets = ue.EditorAssetLibrary
root = Path(ue.Paths.project_dir()).resolve()
content = root / 'Assets/maps/Content'
folder = content / 'EclipseRecoil/Art/MapTemplates'
owned = {name: folder / f'DA_{name}.uasset' for name in TEMPLATES}


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


protected = {path: sha(path) for path in content.rglob('*')
             if path.suffix in ('.uasset', '.umap') and path.is_file() and path not in owned.values()}
backup = root / 'Saved/PlannedFamilyBackup/before-planned-family.zip'
backup.parent.mkdir(parents=True, exist_ok=True)
if not backup.exists():
    with zipfile.ZipFile(backup, 'w', zipfile.ZIP_DEFLATED) as archive:
        archive.writestr('hashes.json', json.dumps({path.name: sha(path) for path in owned.values()}))
        for path in owned.values():
            archive.write(path, path.name)
with zipfile.ZipFile(backup) as archive:
    for name, digest in json.loads(archive.read('hashes.json')).items():
        if hashlib.sha256(archive.read(name)).hexdigest() != digest:
            raise RuntimeError('Invalid Planned family rollback ' + name)

changed = []
for name in TEMPLATES:
    template = assets.load_asset(f'/Game/EclipseRecoil/Art/MapTemplates/DA_{name}')
    if not template or template.get_editor_property('archetype') == ue.ERMapArchetype.LEGACY_ASSEMBLY:
        raise RuntimeError('Missing or fixed-layout recipe DA_' + name)
    if assets.get_metadata_tag(template, MARKER) == '1':
        if not template.get_editor_property('planned_family'):
            raise RuntimeError(f'DA_{name} carries the marker with the family off')
        continue
    template.set_editor_property('planned_family', True)
    for team in TEAMS:
        for seed in SEEDS:
            if not template.validate_layout(seed, team):
                raise RuntimeError(f'DA_{name} rejected seed {seed} at team size {team} with the Planned family on')
    template.set_editor_property('revision', template.get_editor_property('revision') + 1)
    assets.set_metadata_tag(template, MARKER, '1')
    if not assets.save_loaded_asset(template, False):
        raise RuntimeError('Cannot save DA_' + name)
    changed.append(name)
for path, digest in protected.items():
    if sha(path) != digest:
        raise RuntimeError('Protected asset changed ' + str(path))
print(f'ER_PLANNED_FAMILY_COMPLETE changed={len(changed)} templates={len(TEMPLATES)} '
      f'seeds={len(SEEDS)} teams={len(TEAMS)} protected={len(protected)}')
