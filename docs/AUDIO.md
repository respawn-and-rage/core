# Audio

**Code:** `ERAudio`, `ERBlastRinging`, `ERFootsteps`, `MulticastConfirmedShot` in `ERCharacter`, `ReleaseVolume` in `ERSmokeCloud`.

`UERWeaponData.ShotAudio` references a `UEROneShotAudio` palette. The server-authorized
`MulticastShot` carries the accepted weapon data; no variant index is replicated. Each emitter
keeps a shuffle bag with its own `FRandomStream`, excluding immediate repeats across bags.
Saved cues use Modulator → Switch → WavePlayers; virtualization off. Pitch .98–1.02, level ±1dB.
Owner plays centred 2D; others spatial (300cm inner, 3700cm falloff). 24 per owner / 96 global.

| Slot | Source |
| --- | --- |
| Pistol, Assault | FreeWeaponSFX_v1.1, three mono mixes of attacks and ambient tails per slot |
| Shotgun | Freesound 660299, hyperix6 (CC0), one mono take via `setup_shotgun_audio.py` |
| SMG | Free Firearm Sound Library (CC0), M45 |
| Marksman | Freesound 855843, serøutōnin//deprivəd (CC0) |
| Sniper | Freesound 398348, EvanBoyerman (CC BY 3.0), attack aligned by 70ms |
| Launcher | One existing Epic sample: never claim more takes |
| Empty trigger | Freesound 387482, CosmicEmbers (CC BY 3.0): owner-only, server-checked, 400ms limit, firearms only |

**Reloads:** Pistol, SMG, Shotgun, Assault, Marksman, Sniper and Launcher use FreeWeaponSFX_v1.1
clips mixed to each weapon's reload duration. SMG, Marksman (Carbine) and Sniper reuse
the four AssaultRifle clips with distinct timing and relative levels. The replicated reload state starts a
single track alongside the animation. The owner hears it centered and nearby players
hear it on the character. Cancellation, switching weapons and death stop playback.
Launcher fire and grenade explosions have separate sources.
Run `scripts/setup_weapon_sfx.py` in Unreal Python with the original folder under
`Assets/weapons/SourceAssets/`. The pack is covered by the GameDev Market Pro Licence.
See [asset distribution limits](ASSETS.md#licences).

**Bullet flybys:** The local player hears one of two recorded passes at the
closest point of another shooter's confirmed bullet paths. Only paths passing within
1.5 m of the live camera and continuing at least 30 cm beyond it qualify, even with
tracers off. The nearest pellet sets direction and gain once per shot. A 90 ms
listener cooldown limits overlap. A burst starts with a random take and alternates
until a pause of about 0.6 seconds. The takes are the first two passes of
[Bullet Fly By by GO_s0unds123](https://freesound.org/people/GO_s0unds123/sounds/730351/)
(CC0). Run `scripts/setup_flyby_audio.py` through Unreal Python with the HQ preview
decoded as 48 kHz stereo PCM16 in `Assets/weapons/SourceAssets/Freesound/Flyby/730351.wav`.
It trims, downmixes and level-matches the two mono samples.

**Skull Hunt:** A confirmed pickup plays a 2D one-shot for the collector, whether it
scores a point or clears a friendly skull. [Collect_Point_00.wav by LittleRobotSoundFactory](https://freesound.org/people/LittleRobotSoundFactory/sounds/270304/)
is licensed under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).
The imported copy is converted to 16-bit PCM. Import it with
`scripts/setup_skull_pickup_audio.py` and `ER_SKULL_PICKUP_WAV` set to the original WAV.

**Footsteps:** `UERFootsteps` emits authority-driven transient multicasts from real travel:
In pools, two trimmed takes from Freesound 560886 by jakubp.jp replace dry steps. The first moving contact plays immediately and resets the stride interval. Water steps and bullet impacts use distance attenuation at their world positions; a dedicated Niagara spray accompanies projectile impacts on submerged surfaces. Freesound 519008 by Sheyvan replaces the ordinary grenade sound only when the detonation point is underwater; a separate Niagara water crown replaces the dry flash and debris. Nearby dry detonations retain the normal sound and effect.
stride 95/130/150cm at 5/10/18 km/h, 80 low, 65 prone, 220ms safety interval, no landing sound.
`DA_ER_Footsteps` maps physical surfaces and cell materials to Hard, Wood, Metal, Grass, Gravel,
LightHard; unknown falls back to Hard. Never change HP or collision for audio.

**Glass break:** When a pane is destroyed by damage or collapse, the authority emits a
spatial one-shot near the first broken cell, once per pane. Each listener randomly selects Freesound 221528 by unfa
(CC0, first 330ms trimmed) or 41348 by datasoundsample (CC BY 4.0).
The owned attenuation has a 125cm full-volume radius and 22m falloff. Import with
`scripts/setup_glass_break_audio.py`; adjust existing installations with
`scripts/setup_glass_break_distance.py` without reimporting the waves.

**Explosions and smoke:** HE and smoke use Sonniss GDC 2024 WAVs. HE: spatial 5m inner, 75m falloff.
Smoke `ReleaseVolume` defaults to about .2055, a Blueprint-editable local gain.
**Menu music:** `BP_ERPlayerController` references four Bink SoundWaves. Setup saves the 0–100%
music volume and track selection. Random is the default and picks a different track at each
completion. A fixed selection repeats that track. The Esc menu plays at half gain.
Use `scripts/setup_menu_music.py` to migrate the original SoundWave and import the three supplied
MP3s from `ER_MENU_MUSIC_SOURCE_DIR`.

**Blast ringing:** A surviving player who loses health or armor to a blast hears
the ring immediately. The world submix is muted on that client while the triggering
blast remains audible. Recovery starts after the blast and the damage-based hold
(up to 10 seconds) have elapsed. The ring fades as the world mix returns over 1.2
seconds. A new hit restarts the sample and can extend the hold. Death and pawn
teardown reset the mix.
The ring uses a single playback of Freesound 377205 by tnturner (CC0). Import
through Unreal on macOS with `scripts/setup_blast_ringing_audio.py` and
`ER_BLAST_RINGING_WAV` set to the original WAV.

**Underwater:** The local camera detects immersion in a generated body of water. The master
submix sounds quieter with reduced high frequencies while immersed and returns to normal at
the surface. Blast ringing continues to manage its separate world submix.

Regenerate with `scripts/prepare_audio_pass.py` then `setup_audio_pass.py`; per-sound scripts
(`setup_weapon_sfx.py`, ...) are reapplied by it. Headless runs never prove listening quality.

## Verify

`test-audio.py` (`--network --render`), `test-network.py --shot-feedback`. Native: `EclipseRecoil.Audio.*`.
The rendered audio probe checks flyby playback and one local and one spatial reload per supported slot on both peers. With headphones, check
left and right passes, decreasing volume with distance, and silence for shots that
stop short or originate from the listener.
In Setup, select each menu track and verify it plays immediately. Check that Random changes
tracks at completion, a fixed track repeats, and the choice survives a restart.
For Skull Hunt, check the pickup sound on the host and a remote collector, including
a friendly skull. Other players should hear no pickup sound.
For blast ringing, listen on both the host and remote client after a survived blast.
Check the start against the explosion, silence during sustain, the recovery fade, and cleanup on death.
