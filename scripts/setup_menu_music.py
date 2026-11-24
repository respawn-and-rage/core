"""Import the menu playlist through Unreal Python.

Set ER_MENU_MUSIC_SOURCE_DIR to the directory holding the three supplied MP3s.
Existing SoundWaves are reused, so a rerun needs sources only for missing tracks.
"""
from hashlib import sha256
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

import unreal as ue

audio = 'EclipseRecoil/Art/Menu/Audio'
controller = 'EclipseRecoil/Core/BP_ERPlayerController'
original = 'S_RR_MenuLoop'
tracks = {
    'Strike Zone Alpha': 'Strike_Zone_Alpha',
    'Iron Perimeter': 'Iron_Perimeter',
    'Deployment Protocol': 'Deployment_Protocol',
}
assets = ue.EditorAssetLibrary
content = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_content_dir()))
owned = {content / (controller + '.uasset'), content / audio / (original + '.uasset')}
owned.update(content / audio / f'S_RR_{stem}.uasset' for stem in tracks.values())
protected = {path: sha256(path.read_bytes()).digest()
             for folder in (audio, str(Path(controller).parent))
             for path in (content / folder).glob('*.uasset') if path not in owned}

blueprint = assets.load_asset(f'/Game/{controller}')
original_wave = assets.load_asset(f'/Game/{audio}/{original}')
assert blueprint and original_wave
defaults = ue.get_default_object(blueprint.generated_class())
assert defaults.get_editor_property('menu_music') == original_wave

backup_root = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_saved_dir())) / 'AssetBackups'
backup_root.mkdir(parents=True, exist_ok=True)
backup = Path(tempfile.mkdtemp(prefix='MenuMusic-', dir=backup_root))
for path in sorted(owned):
    if path.exists():
        shutil.copy2(path, backup / path.name)
ue.log(f'ER_MENU_MUSIC_BACKUP {backup}')

playlist = {}
with tempfile.TemporaryDirectory(prefix='rr-menu-import-') as scratch:
    imports = []
    for title, stem in tracks.items():
        name = f'S_RR_{stem}'
        package = f'/Game/{audio}/{name}'
        if assets.does_asset_exist(package):
            playlist[title] = assets.load_asset(package)
            continue

        source = Path(os.environ['ER_MENU_MUSIC_SOURCE_DIR']) / (stem + '.mp3')
        wav = Path(scratch) / (stem + '.wav')
        subprocess.run(['/usr/bin/afconvert', '-f', 'WAVE', '-d', 'LEI16',
                        str(source), str(wav)], check=True)
        task = ue.AssetImportTask()
        for key, value in dict(filename=str(wav), destination_path=f'/Game/{audio}',
                               destination_name=name, automated=True, save=False).items():
            task.set_editor_property(key, value)
        imports.append((title, package, task))

    if imports:
        ue.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task for _, _, task in imports])
    for title, package, task in imports:
        sound, = task.get_objects()
        assert sound.get_path_name() == f'{package}.{Path(package).name}'
        sound.set_editor_property('sound_group', ue.SoundGroup.SOUNDGROUP_MUSIC)
        sound.set_editor_property('compression_quality', 80)
        sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.BINK_AUDIO)
        sound.set_editor_property('loading_behavior', ue.SoundWaveLoadingBehavior.PRIME_ON_LOAD)
        playlist[title] = sound

for sound in [original_wave, *playlist.values()]:
    assert sound.get_editor_property('num_channels') == 2
    assert sound.get_editor_property('duration') > 0
    if sound.get_editor_property('looping'):
        sound.set_editor_property('looping', False)
    assert assets.save_loaded_asset(sound)

playlist = {ue.Name(title): sound for title, sound in playlist.items()}
if dict(defaults.get_editor_property('additional_menu_tracks')) != playlist:
    defaults.set_editor_property('additional_menu_tracks', playlist)
    ue.BlueprintEditorLibrary.compile_blueprint(blueprint)
    assert assets.save_loaded_asset(blueprint)

defaults = ue.get_default_object(blueprint.generated_class())
assert defaults.get_editor_property('menu_music') == original_wave
assert dict(defaults.get_editor_property('additional_menu_tracks')) == playlist
assert all(sha256(path.read_bytes()).digest() == digest for path, digest in protected.items())
ue.log('ER_MENU_MUSIC_PLAYLIST_READY')
