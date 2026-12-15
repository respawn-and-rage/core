"""Mix the supplied FreeWeaponSFX_v1.1 clips and import only the approved audio."""
import array
import hashlib
from pathlib import Path
import shutil
import tempfile
import wave

import unreal as ue

project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
source = project / 'Assets/weapons/SourceAssets/FreeWeaponSFX_v1.1'
output = source / 'Mixed'
output.mkdir(exist_ok=True)
root = '/Game/EclipseRecoil/Audio/Weapons'
folder = root + '/FreeWeaponSFX'
assets = ue.EditorAssetLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()
rate = 44100
# Normalized animation positions, shot length, and gain for the two ambience layers.
profiles = {
    'Pistol': ('Handgun', (.01, .18, .35, .54, .74), 1.65, 1.0),
    'Shotgun': ('Shotgun', (.01, .22, .39, .56, .82), 2.1, .48),
    'Assault': ('AssaultRifle', (.02, .22, .47, .71), 1.15, .65),
    'SMG': ('AssaultRifle', (.01, .18, .41, .68), 0, 0),
    # Carbine is the internal slot for the Marksman.
    'Carbine': ('AssaultRifle', (.03, .25, .51, .77), 0, 0),
    'Sniper': ('AssaultRifle', (.02, .19, .43, .76), 0, 0),
    'Launcher': ('GrenadeLauncher', (.03, .24, .55, .81), 0, 0),
}


# Relative levels of the four original clips, before peak normalization.
reload_levels = {
    'SMG': (.88, 1.15, 1.18, .82),
    'Carbine': (1., 1.12, 1.1, .9),
    'Sniper': (.9, .92, 1., 1.15),
}


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def package(obj):
    return project / 'Content' / (obj.get_path_name().split('.')[0].removeprefix('/Game/') + '.uasset')


def read(path):
    with wave.open(str(path), 'rb') as wav:
        assert (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) == (rate, 2, 2)
        raw = array.array('h', wav.readframes(wav.getnframes()))
    return [(l + r) / 2 for l, r in zip(raw[::2], raw[1::2])]


def write(name, samples, peak, fade):
    gain = peak / max(map(abs, samples))
    pcm = array.array('h', (round(x * gain * min(1., (len(samples)-1-i) / (fade*rate)))
                            for i, x in enumerate(samples)))
    path = output / (name + '.wav')
    with wave.open(str(path), 'wb') as wav:
        wav.setparams((1, 2, rate, 0, 'NONE', 'NONE'))
        wav.writeframes(pcm.tobytes())
    return path


def mix(key, duration):
    subdir, offsets, length, level = profiles[key]
    base = source / subdir
    clips = sorted(base.rglob('*_reload_*.wav'))
    assert len(clips) == len(offsets), key
    track = [0.] * round(rate * duration)
    levels = reload_levels.get(key, (1.,) * len(clips))
    for position, clip, weight in zip(offsets, clips, levels, strict=True):
        start = round(position * len(track))
        sound = read(clip)
        # Bring quiet cloth sounds forward while preserving the louder transients.
        gain = min(5., (15000 / max(map(abs, sound))) ** .5)
        for i, value in enumerate(sound[:len(track)-start]):
            track[start+i] += value * gain * weight
    reload_path = write('S_ER_Reload_' + key, track, 21600, .055)
    shots = []
    if length:
        attacks = sorted(base.rglob('*_gunshot_*.wav'))
        tails = [read(path) for path in sorted(base.rglob('*_tail_*.wav'))]
        assert len(attacks) == 3 and len(tails) == 2
        for n, attack in enumerate(attacks):
            # One mono voice per shot, with a different tail blend for each attack.
            dry = read(attack)
            balance = (0., 1., .5)[n]
            samples = [level * (a + (b-a)*balance)
                       for a, b in zip(tails[0][:round(rate*length)], tails[1])]
            for i, value in enumerate(dry[:len(samples)]):
                samples[i] += value
            shots.append(write(f'S_ER_Free_{key}_{n+1}', samples, 25400, length*.38))
    return reload_path, shots


def import_wave(path):
    target = folder + '/' + path.stem
    sha = digest(path)
    if assets.does_asset_exist(target):
        sound = ue.load_asset(target)
        if assets.get_metadata_tag(sound, 'ERAudioSourceSHA256') == sha:
            return sound
    task = ue.AssetImportTask()
    for k, v in dict(filename=str(path), destination_path=folder, destination_name=path.stem,
                     automated=True, replace_existing=True, save=False).items():
        task.set_editor_property(k, v)
    tools.import_asset_tasks([task])
    assert task.get_editor_property('imported_object_paths'), path
    sound = ue.load_asset(target)
    assert sound.get_editor_property('num_channels') == 1
    sound.set_editor_property('looping', False)
    sound.set_sound_asset_compression_type(ue.SoundAssetCompressionType.PCM)
    sound.set_editor_property('loading_behavior', ue.SoundWaveLoadingBehavior.FORCE_INLINE)
    assets.set_metadata_tag(sound, 'ERAudioSourceSHA256', sha)
    assets.set_metadata_tag(sound, 'ERAudioProvenance', 'FreeWeaponSFX_v1.1 / ' + path.stem)
    assert assets.save_loaded_asset(sound, False)
    return sound


def main():
    data = {}
    owned = set()
    for key in profiles:
        weapon = ue.load_asset(f'/Game/EclipseRecoil/Weapons/Sketchfab/{key}/DA_{key}')
        palette = weapon.get_editor_property('shot_audio')
        cue = palette.get_editor_property('cue')
        duration = weapon.get_editor_property('reload_duration')
        reload_path, shots = mix(key, duration)
        data[key] = weapon, palette, cue, reload_path, shots
        owned.add(package(weapon))
        if shots:
            assert palette.get_name() == 'DA_ER_Shot_' + key
            owned.update([package(palette), package(cue)])
        for path in [reload_path] + shots:
            owned.add(project / 'Content/EclipseRecoil/Audio/Weapons/FreeWeaponSFX' / (path.stem + '.uasset'))
    protected = {p: digest(p) for p in (project/'Content/EclipseRecoil/Audio').rglob('*.uasset')
                 if p not in owned}
    backup = Path(tempfile.mkdtemp(prefix='er-weapon-sfx-'))
    ue.log(f'Weapon SFX backup: {backup}')
    for p in owned:
        if p.exists():
            shutil.copy2(p, backup / p.name)
    for key, (weapon, palette, cue, reload_path, shots) in data.items():
        reload_sound = import_wave(reload_path)
        if weapon.get_editor_property('reload_sound') != reload_sound:
            weapon.set_editor_property('reload_sound', reload_sound)
            assert assets.save_loaded_asset(weapon, False)
        waves = [import_wave(path) for path in shots]
        if waves and list(palette.get_editor_property('variants')) != waves:
            assert ue.ERAudioEditorLibrary.build_one_shot_cue(cue, waves, .98, 1.02)
            palette.set_editor_property('variants', waves)
            for obj in [cue, palette]:
                assert assets.save_loaded_asset(obj, False)
        ue.log(f'ER_WEAPON_SFX {key} shots={len(shots)} reload={weapon.get_editor_property("reload_duration")}')
    assert all(digest(path) == sha for path, sha in protected.items())


main()
