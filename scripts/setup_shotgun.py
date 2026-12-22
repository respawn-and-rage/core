"""Apply the central R&R XM1014 override to its existing data asset."""
import hashlib
import math
from pathlib import Path
import runpy
import shutil
import tempfile

import unreal as ue

project = Path(ue.Paths.project_dir()).resolve()
content = project / 'Assets/weapons/Content'
package = content / 'EclipseRecoil/Weapons/Sketchfab/Shotgun/DA_Shotgun.uasset'
rules = runpy.run_path(str(project / 'scripts/weapon_gameplay_overrides.py'))
data = ue.load_asset('/Game/EclipseRecoil/Weapons/Sketchfab/Shotgun/DA_Shotgun')
assert data


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


settings = rules['OVERRIDES']['Shotgun']
changes = {prop: value for prop, value in settings.items()
           if not math.isclose(data.get_editor_property(prop), value, abs_tol=1e-6)}

if changes:
    protected = {path: digest(path) for path in content.rglob('*.uasset') if path != package}
    backup = Path(tempfile.mkdtemp(prefix='er-shotgun-tuning-')) / package.name
    shutil.copy2(package, backup)
    assert digest(backup) == digest(package)
    ue.log(f'Shotgun tuning backup: {backup}')
    for prop, value in changes.items():
        ue.log(f'Shotgun {prop}: {data.get_editor_property(prop)} -> {value}')
        data.set_editor_property(prop, value)
    assert ue.EditorAssetLibrary.save_loaded_asset(data, only_if_is_dirty=False)
    assert all(digest(path) == sha for path, sha in protected.items())

assert all(math.isclose(data.get_editor_property(prop), value, abs_tol=1e-6)
           for prop, value in settings.items())
ue.log(f'ER_SHOTGUN_READY changes={list(changes)} {settings}')
