"""Migrate the active scope profiles, or just the two optical eyepiece anchors."""
from datetime import datetime
from pathlib import Path
import math
import runpy
from zipfile import ZipFile
import unreal as ue

root = Path(ue.Paths.project_dir()).resolve()
profiles = runpy.run_path(str(root / 'scripts/scope_profiles.py'))['SCOPE_PROFILES']
eyepieces_only = '-EROpticalEyepiecesOnly' in ue.SystemLibrary.get_command_line()
backup = root / 'Saved/AssetBackups' / ('Scopes-' + datetime.now().strftime('%Y%m%d-%H%M%S-%f') + '.zip')
for key, values in profiles.items():
    if eyepieces_only and values['scope_mode'] != 2:
        continue
    path = f'/Game/EclipseRecoil/Weapons/Sketchfab/{key}/DA_{key}'
    data = ue.load_asset(path)
    assert data, path
    changes = {}
    for prop, value in values.items():
        if eyepieces_only and prop != 'iron_sight_offset':
            continue
        if prop == 'iron_sight_offset':
            value = ue.Vector(*value)
        old = data.get_editor_property(prop)
        if not (math.isclose(old, value, abs_tol=1e-6) if isinstance(value, float) else old == value):
            changes[prop] = value
    if changes:
        file = (root / 'Content' / path.removeprefix('/Game/')).with_suffix('.uasset')
        backup.parent.mkdir(parents=True, exist_ok=True)
        with ZipFile(backup, 'a') as archive:
            archive.write(file, file.relative_to(root))
        for prop, value in changes.items():
            data.set_editor_property(prop, value)
        assert ue.EditorAssetLibrary.save_loaded_asset(data), path
    ue.log(f'ER_SCOPE_READY {key} updated={list(changes)}')
