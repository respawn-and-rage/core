"""Bind the Shotgun firing cue to Freesound 660299 without changing its reload."""
import hashlib
import json
from pathlib import Path
import shutil
import tempfile

import unreal as ue

project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
assets = ue.EditorAssetLibrary
root = '/Game/EclipseRecoil/Audio/Weapons'
folder = root + '/Waves'
name = 'S_ER_Shotgun_Hyperix6'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def shotgun_wave():
    target = folder + '/' + name
    if assets.does_asset_exist(target):
        return ue.load_asset(target)

    source = project / 'Assets/weapons/SourceAssets/Freesound/660299'
    manifest = json.loads((source / 'manifest.json').read_text())
    wav = source / manifest['runtime']
    assert digest(wav) == manifest['runtime_sha256']
    task = ue.AssetImportTask()
    for key, value in dict(filename=str(wav), destination_path=folder, destination_name=name,
                           automated=True, replace_existing=False, save=False).items():
        task.set_editor_property(key, value)
    ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    sound = ue.load_asset(target)
    assert sound and sound.get_editor_property('num_channels') == 1
    sound.set_editor_property('looping', False)
    sound.set_editor_property('loading_behavior', ue.SoundWaveLoadingBehavior.FORCE_INLINE)
    sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
    assets.set_metadata_tag(sound, 'ERAudioSourceSHA256', manifest['runtime_sha256'])
    assets.set_metadata_tag(sound, 'Attribution', (source / 'CREDIT.txt').read_text())
    assert assets.save_loaded_asset(sound, False)
    return sound


weapon = ue.load_asset('/Game/EclipseRecoil/Weapons/Sketchfab/Shotgun/DA_Shotgun')
palette = weapon.get_editor_property('shot_audio')
assert palette == ue.load_asset(root + '/DA_ER_Shot_Shotgun')
cue = palette.get_editor_property('cue')
assert cue == ue.load_asset(root + '/SC_ER_Shot_Shotgun')

content = project / 'Content/EclipseRecoil'
owned = {content / 'Audio/Weapons' / (obj.get_name() + '.uasset') for obj in (cue, palette)}
protected = {p: digest(p) for p in (content / 'Audio').rglob('*.uasset') if p not in owned}
weapon_path = content / 'Weapons/Sketchfab/Shotgun/DA_Shotgun.uasset'
protected[weapon_path] = digest(weapon_path)
sound = shotgun_wave()
assert sound and sound.get_editor_property('num_channels') == 1
if list(palette.get_editor_property('variants')) != [sound]:
    backup = Path(tempfile.mkdtemp(prefix='er-shotgun-audio-'))
    ue.log(f'Shotgun audio backup: {backup}')
    for path in owned:
        shutil.copy2(path, backup / path.name)
    assert ue.ERAudioEditorLibrary.build_one_shot_cue(cue, [sound], .98, 1.02)
    palette.set_editor_property('variants', [sound])
    for obj in (cue, palette):
        assert assets.save_loaded_asset(obj, False)
assert all(digest(path) == sha for path, sha in protected.items())
ue.log('ER_SHOTGUN_AUDIO_READY Freesound=660299 weapon=Shotgun variants=1')
