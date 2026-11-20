"""Resize the Milkor's imported texture sources to the existing 2048 game limit."""
from datetime import datetime
from hashlib import file_digest
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

import unreal as ue


TARGET = 2048
root = Path(ue.Paths.project_dir()).resolve()
content = root / 'Assets/weapons/Content'
textures = content / 'EclipseRecoil/Weapons/Sketchfab/Launcher/Textures'
files = sorted(textures.glob('*.uasset'))
assets = ue.EditorAssetLibrary
properties = ('compression_settings', 'srgb', 'max_texture_size', 'lod_bias', 'lod_group', 'mip_gen_settings')


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


def dimensions(texture):
    return texture.blueprint_get_size_x(), texture.blueprint_get_size_y()


assert files
pending = []
for path in files:
    package = '/Game/' + path.relative_to(content).with_suffix('').as_posix()
    texture = assets.load_asset(package)
    assert isinstance(texture, ue.Texture2D), package
    assert texture.get_editor_property('max_texture_size') == TARGET, package
    if dimensions(texture) == (TARGET, TARGET):
        continue
    assert dimensions(texture) == (4096, 4096), package
    settings = {name: texture.get_editor_property(name) for name in properties}
    pending.append((path, texture, settings))

if pending:
    protected = {path: digest(path) for path in content.rglob('*.uasset') if path not in files}
    archive = root / 'Saved/AssetBackups' / f'Milkor-textures-{datetime.now():%Y%m%d-%H%M%S-%f}.zip'
    archive.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(archive, 'x', ZIP_DEFLATED, compresslevel=1) as backup:
        for path, _, _ in pending:
            backup.write(path, path.relative_to(root).as_posix())
    with ZipFile(archive) as backup:
        for path, _, _ in pending:
            with backup.open(path.relative_to(root).as_posix()) as stream:
                assert file_digest(stream, 'sha256').hexdigest() == digest(path), path
    changed = []
    for path, texture, settings in pending:
        original_size = path.stat().st_size
        result = ue.TextureAssetActionsBlueprintFns.resize_texture_source(texture, TARGET)
        assert result == ue.TextureAssetActionsBlueprintReturn.SUCCESS, (path, result)
        assert dimensions(texture) == (TARGET, TARGET), (path, dimensions(texture))
        for name, value in settings.items():
            if texture.get_editor_property(name) != value:
                texture.set_editor_property(name, value)
        assert assets.save_loaded_asset(texture, False), path
        changed.append({'path': path.relative_to(root).as_posix(), 'before': original_size,
                        'after': path.stat().st_size})
    for path, expected in protected.items():
        assert digest(path) == expected, path
    receipt = root / 'Saved/AssetAudit/milkor-texture-sources.json'
    receipt.parent.mkdir(parents=True, exist_ok=True)
    receipt.write_text(json.dumps({'archive': str(archive), 'files': changed}, indent=2) + '\n')

ue.log(f'ER_MILKOR_TEXTURE_SOURCES assets={len(files)} resized={len(pending)} max={TARGET}')
