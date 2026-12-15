"""Import the first two passes of Freesound 730351 from its decoded stereo HQ preview."""
import array
import hashlib
import math
from pathlib import Path
import shutil
import tempfile
import wave

import unreal as ue

project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
source = project / 'Assets/weapons/SourceAssets/Freesound/Flyby'
folder = '/Game/EclipseRecoil/Audio/Flyby'
original = source / '730351.wav'
credit = 'Bullet Fly By by GO_s0unds123 (CC0), https://freesound.org/people/GO_s0unds123/sounds/730351/'
assets = ue.EditorAssetLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


protected = digest(original)
with wave.open(str(original), 'rb') as wav:
    assert (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) == (48000, 2, 2)
    raw = array.array('h', wav.readframes(4 * 48000))
mono = [(left + right) / 2 for left, right in zip(raw[::2], raw[1::2])]
backup = None
for index, start_ms in enumerate((1376, 3014), 1):
    name = f'S_ER_Flyby_{index}'
    samples = mono[start_ms * 48:(start_ms + 360) * 48]
    assert len(samples) == 17280 and max(map(abs, samples[:96])) < 200
    # Match the loudest 30 ms of each pass to the audition, retaining the natural tail.
    rms = max(math.sqrt(sum(v*v for v in samples[i:i+1440]) / 1440)
              for i in range(0, len(samples)-1439, 120))
    gain = min(22000 / max(map(abs, samples)), 4300 / rms)
    pcm = array.array('h', (round(v * gain * min(1, i / 96, (len(samples)-1-i) / 1920))
                            for i, v in enumerate(samples)))
    path = source / (name + '.wav')
    with wave.open(str(path), 'wb') as out:
        out.setparams((1, 2, 48000, 0, 'NONE', 'NONE'))
        out.writeframes(pcm.tobytes())
    package = project / 'Content/EclipseRecoil/Audio/Flyby' / (name + '.uasset')
    if package.exists():
        sound = ue.load_asset(f'{folder}/{name}')
        if assets.get_metadata_tag(sound, 'ERAudioSourceSHA256') == digest(path):
            continue
        if not backup:
            backup = tempfile.mkdtemp(prefix='er-flyby-backup-')
            ue.log(f'Flyby backup: {backup}')
        shutil.copy2(package, backup)
    task = ue.AssetImportTask()
    for key, value in dict(filename=str(path), destination_path=folder, destination_name=name,
                           automated=True, replace_existing=True, save=False).items():
        task.set_editor_property(key, value)
    tools.import_asset_tasks([task])
    assert task.get_editor_property('imported_object_paths')
    sound = ue.load_asset(f'{folder}/{name}')
    assert sound.get_editor_property('num_channels') == 1
    sound.set_editor_property('looping', False)
    sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
    sound.set_editor_property('loading_behavior', ue.SoundWaveLoadingBehavior.FORCE_INLINE)
    assets.set_metadata_tag(sound, 'Attribution', credit)
    assets.set_metadata_tag(sound, 'ERAudioSourceSHA256', digest(path))
    assert assets.save_loaded_asset(sound, False)
assert digest(original) == protected
ue.log('ER_FLYBY_READY variants=2')
