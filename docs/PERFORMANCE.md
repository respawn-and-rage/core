# Performance settings

**Code:** `ERPerformanceSettings`, `ERResolutionPolicy`.

Setup → Performance, local and immediate, saved under `EclipseRecoil.Performance`. Native startup
applies the base profile for local and packaged runs; do not restore launcher overrides.

| Preset | Resolution | Dynamic reflections | Shadow resolution | Effects | Post | Textures | Cap |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Competitive | manual 67% | off | low | minimum | low | medium | 144 |
| Performance | auto | off | low | low | medium | medium | 90 |
| **Balanced** (default) | auto | SSR | medium | medium | high | high | 90 |
| Quality | auto | Lumen | high | high | ultra | ultra | 90 |

Competitive and Performance disable Lumen. Balanced and Quality use software Lumen
with the medium diffuse gather. Global illumination can also be switched independently.
When it is off, a saved Lumen reflection preference uses screen space until GI is enabled again.
Below Ultra effects, Lumen spends a quarter of its usual background refresh budget
on cached material pages. Material changes on existing surfaces can take longer to
appear in indirect lighting. New surfaces and explicit invalidations keep their
capture budget. Standalone `-game` skips the editor's missing-sky-pixel diagnostic.

Without Lumen, uniform sky light reaches the inside of sealed structures. On procedural
outdoor levels, `EROutdoorBackdrop` reduces that contribution and approximates sky light
with three broad directional lights. In daylight and at sunset, roofs block the fill even
when viewed from outside. Openings and destroyed geometry change the shadows. At night
the existing shadowless key gets a weak upward fill on walls and ceilings instead.
Daytime shadows cost GPU time. This approximation cannot reproduce all the indirect
bounce, local contrast or colour bleeding of Lumen.

Profiles share light reach, fog settings, ambient occlusion controls and tone mapping.
Maps retain their own exposure. Low and Medium share the same sun shadow resolution
to limit striping on roofs. Legacy Shadows Off loads as Low. Material quality stays High
to preserve authored character layers.

Presets use TSR with flicker rejection and a 100% output-resolution history. Fresh profiles,
Set default and legacy Defaults=1 select Balanced. Legacy TAAU profiles move to TSR.
Spatial TAA and newly selected TAAU remain available. At low internal resolutions even TSR
can lose thin details during movement.

Automatic resolution uses `ERResolutionPolicy` with a 60 FPS target and a 56–66 FPS
band. It averages newly completed GPU frames, waits for 3s of sustained load or
headroom and keeps at least 130 ms between changes. Larger overloads reduce the
scale faster. The filter responds faster during adjustments and leaves 0.5 ms
for presentation. The 4s hold starts only after an adjustment settles.
The automatic scene output is capped at 1080p and UI stays at viewport resolution.
`-ERPerformanceAudit` logs it. Lower effect levels bound local debris, decals and block effects and
disable cloth at minimum. Competitive stays manual because the governor would spend headroom on
resolution. No FPS figures are guarantees.

## Verify

Native: `EclipseRecoil.Menu.PerformancePreferences`, `EclipseRecoil.Player.ResolutionHysteresis`.

For a visual comparison, hold map seed, sky and camera fixed in Central Building. Switch
through all presets, allow temporal history to settle and compare a shaded room and the
sunlit doorway. Pan slowly across distant railings and inspect overlapping panel edges.
Repeat at a fixed internal resolution to isolate lighting from resolution changes.

For repeatable stills, launch the Development game on
`/Game/EclipseRecoil/Maps/L_CentralBuilding?MapSeed=8318?MapCrossing=3` with
`-ERIndustrialMapProbe -ERLightingGallery -EROutdoorLightingSeed=2977142651 -RenderOffscreen -windowed -ResX=1280 -ResY=720`.
The probe cycles presets in menu order at 67% without saving preferences. Check for 24
`Saved/Testing/Lighting-P*-View*-*.png` files, two frames per preset and camera. Exclude
the HUD when comparing brightness. These stationary samples cannot verify motion.

For Wall, use `/Game/EclipseRecoil/Maps/L_Wall?MapSeed=42` with `-ERLightingGallery`
and the same display flags. Lighting seeds 42, 2977142651 and 15 select day, sunset
and night respectively. Each run replaces 32 `Lighting-Wall-P*-View*-*.png` files.
Views 8 and 9 look along the two raised passages, 10 looks out and 11 looks back
from the court. Compare the same crop in each view against preset 2 (Balanced).
Check both openings and shaded surfaces, as a whole-frame average can hide differences.

For motion, launch the same Central Building layout with `-ERIndustrialMapProbe
-ERFlickerGallery -EROutdoorLightingSeed=42 -RenderOffscreen -windowed -ResX=1280 -ResY=720`.
Use `-ERFlickerCompetitive` for Competitive instead of Balanced. The standalone probe
uses a fixed 60 Hz simulation and 67% scale, warms each view for 48 frames, then writes
72 consecutive `Saved/Testing/Flicker-<pass>-<frame>.png` images. Move them before
another run. Passes 0/1 pan across the distant perimeter and 2/3 strafe 3 cm per
frame at 22 m from the divider (TAAU then TSR). Passes 4/5 pan across a controlled
concrete/brick overlap using TSR, first coplanar and then with the fixed-box render
margins. Compare aligned crops to separate camera motion from changes in shading.
Screenshot readback makes wall-clock FPS unsuitable for performance comparisons.

Add `-ERGhostMesh=<skeletal mesh object path>` to replace the gallery with a
horizontal sweep against a dark wall. Use `-ERBrightWall` for concrete. The camera
is stationary and motion blur is off. Each `History-<pass>-<frame>.png` sequence
has an empty background (0–5), a moving mesh (6–55) and an empty tail (56–63).
Compare vacated pixels with the empty background and a nearby untouched patch.
Passes 0–2 use no AA, TAAU and preset TSR. Passes 3–4 test alternate TSR history
and velocity settings, with flicker rejection disabled in pass 4. These overrides
last only for the probe process. This isolates temporal reconstruction from
gameplay effects, camera movement and network interpolation.
