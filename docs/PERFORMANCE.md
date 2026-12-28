# Performance settings

**Code:** `ERPerformanceSettings`, `ERResolutionPolicy`, `ERFlickerProbe`, `Mac/ERLabPresentation.mm`,
`Source/HedgehogWSI/ERHedgehogPresenter.mm`.

Setup → Performance saves local preferences under `EclipseRecoil.Performance`.
Graphics changes apply immediately. The experimental Mac presenter requires a restart. Native startup
applies the base profile for local and packaged runs; do not restore launcher overrides.

**VSync (vertical sync)** applies immediately and saves independently of the
presets and frame cap. It defaults to on for Mac and off elsewhere. Launching
with `-VSync` or `-NoVSync` locks the checkbox for that session and preserves
the saved preference.

| Preset | Resolution | Dynamic reflections | Shadow resolution | Effects | Post | Textures | Cap |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Competitive | auto 90 FPS | off | low | minimum | low | medium | 144 |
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

Profiles share light reach, fog settings and tone mapping. Maps retain their own exposure.
Low and Medium share the same sun shadow resolution to limit striping on roofs.
With Low shadows and GI off, Competitive uses stochastic PCSS with 8 samples
and Performance uses 16 for the sun and directional sky fills. Raising shadows,
enabling GI or leaving both budgets restores the platform's shadow group
(SMRT on Balanced and Quality). Local lights keep their own filter.
Legacy Shadows Off loads as Low. Material quality stays High to preserve
authored character layers.

GPU budgets follow the combination of decorative effects and post processing, including
custom profiles with the same pair of levels. Balanced and Competitive reduce bloom and
cap screen-space ambient occlusion quality. Balanced also reduces Lumen irradiance
probe updates and short-range occlusion steps, and limits SSR to smoother surfaces.
Indirect light may take longer to settle after a change. Switching away removes
the matching overrides.

Presets use TSR with flicker rejection and a 100% output-resolution history. Balanced
and Competitive skip resurrection of older frames. Competitive also uses a cheaper
history update. Check fine detail and disocclusion in motion. Fresh profiles,
Set default and legacy Defaults=1 select Balanced. Legacy TAAU profiles move to TSR.
Spatial TAA and newly selected TAAU remain available. At low internal resolutions even TSR
can lose thin details during movement.

Automatic resolution uses `ERResolutionPolicy`. Competitive targets 90 FPS with
an 84–99 FPS band. Other presets target 60 FPS with a 56–66 FPS band. The
frame rate limit is independent of the GPU budget. Selecting a preset updates
the target. Saved manual settings remain manual until changed.
The policy averages newly completed GPU frames, waits for 3s of sustained load or
headroom and keeps at least 130 ms between changes. Larger overloads reduce the
scale faster. The filter responds faster during adjustments and leaves 0.5 ms
for presentation. The 4s hold starts only after an adjustment settles.
The automatic scene output is capped at 1080p and UI stays at viewport resolution.
Competitive keeps the full capped TSR output even at minimum primary resolution.
At 3840×2160 or larger, automatic Balanced TSR can reduce the reconstruction size after at
least three seconds of overload at minimum primary resolution and any active hold.
At 16:9 this gives 1600×900 for Balanced. The primary
percentage rises proportionally to preserve the internal pixel floor. Recovery
requires three seconds of headroom with primary scale at least 80% of its maximum.
Manual scales and other upscalers bypass this step. The final display pass stays native.
`-ERPerformanceAudit` logs the GPU budget, output size and primary fraction.
Lower effect levels bound local debris, decals and block effects and
disable cloth at minimum. No FPS figures are guarantees.

On macOS, Fullscreen starts at desktop size and enters exclusive mode once the
game window is stable and in the foreground. This preserves the Retina mode
without requesting an exclusive resolution at launch. Windowed sizes remain
available. The saved fullscreen preference stays `WindowedFullscreen` so that
Unreal can initialize the correct drawable on restart. `Config/Mac/MacEngine.ini`
defaults to `r.VSync=1` because native Metal can present between refreshes in
exclusive mode. Profiles without a saved VSync choice inherit this default.
Native Metal keeps windowed presentation synchronized even when VSync is off.

The game starts with the mouse free for the menu. Gameplay requests permanent
capture when the menu closes. If window activation captures the viewport again
while the menu is open, the controller releases it once mouse buttons are up.

## Experimental Mac presenter

On Apple Silicon, the standalone Development game and the Development editor
runtime launched with `-game` expose **Setup → Performance → Enable HedgehogWSI**
above the presets. Restart the game to apply changes. Intel, Shipping and
in-editor play do not expose this experiment.

Development packages with an arm64 slice include the library. For a local
editor build, run `bash scripts/build-hedgehog-mac.sh` and
`scripts/build-editor.command`. The first script verifies a pinned
[HedgehogWSI](https://github.com/masterhej/HedgehogWSI) archive and builds the
optional arm64 library and its MIT notice in `Binaries/Mac`.
It defaults to off. Enabling or disabling saves the choice
immediately for the next launch. Changing maps or graphics presets keeps the
current session's choice. The command-line flag `-ERHedgehogWSI` forces the
experiment on for one launch without changing the saved preference.
The presenter starts when the local player enters gameplay. The log reports
`ER_HEDGEHOG active=1` on success. The same line records the requested
presenter and the VSync setting at startup. The VSync checkbox switches the
child layer between synchronized mailbox and immediate presentation without
restarting the presenter.

The asynchronous presenter samples a private texture after the Unreal graphics
queue has completed rendering it. Metal presentation receipts feed the same
visible-frame history used for aiming. A missing or incompatible library or unsupported format
keeps native presentation. Resize or slot timeout returns the current session to
native presentation. Leave `rhi.Metal.NonBlockingPresent` at zero.

## Verify

Native: `EclipseRecoil.Menu.PerformancePreferences`, `EclipseRecoil.Player.ResolutionHysteresis`.
Run the preferences test with `-MultiprocessSaveConfig` and an isolated user
directory for disk reload, then repeat with `-NoVSync` for the benchmark override.

For a GPU comparison in Development, alternate launches with and without
`-ERBaselineGPU` under `-ERPerformanceAudit`. The flag bypasses the GPU budget changes
and adaptive output reduction for one launch. Both runs include the same CPU optimizations.
Keep presenter, camera, lighting, seed and display mode fixed. Compare GPU time at
fixed scale first, then automatic mode after settling. Check `ER_GPU_BUDGET`,
`ER_RENDER_OUTPUT` and `ER_RENDER_POLICY` alongside frame times and presentation timestamps.
Include a switch from Competitive back to Balanced when checking soft shadows.
Pair the timing runs with the separate [TSR flicker check](#tsr-flicker-check)
for both presets.

Run `python3 scripts/benchmark-hedgehog-mac.py` with both displays connected, or
select one with `--display internal` or `--display external`. The default is a
floating 1280×720 window. When the external display is primary, use
`--display external --fullscreen` for the borderless benchmark control
(`WindowedFullscreen`). Match its drawable size in a window with
`--display external --size 5120x2880` on a 5K monitor. Add `--secondary-percent 25`
to target 1280×720 scene output on that monitor while keeping the UI at 5K.
`ER_REFRESH` reports Metal display synchronization on the Unreal layer
(`ue_sync`) and on the layer that presents frames (`output_sync`).

For exclusive fullscreen on the same primary monitor, use
`--display external --exclusive 5120x2880`. Supply the current desktop size in
pixels. Unreal's direct fullscreen resolution list can omit Retina modes.
The benchmark starts borderless, switches the Slate window to `Fullscreen`
and keeps the original CoreGraphics mode while Unreal owns the display.
The analyzer checks the window mode, shielding level, drawable dimensions,
desktop mode ID, refresh rate stability and Metal synchronization.

The benchmark explicitly disables VSync on both paths to test throughput.
Its results are not a check for tearing with normal game settings.
It alternates native and Hedgehog presentation in ABBA order with a
fixed Central Building view, Competitive effects, manual 67% scale and unlimited FPS. Each run samples
16 seconds after 6 seconds of warm-up by default. Add `--seconds 60 --single-pair`
for a longer stability check. Use the same options with `--analyze <log directory>`.
Logs and CSVs go under `Saved/Testing/Hedgehog`.
Only positive Metal presentation timestamps count toward presented FPS. With
display sync off, multiple presentations can occur within one refresh cycle.
Render-to-present time starts at the render thread marker. Acquisition returns
a drawable for Metal and a private texture slot for Hedgehog. Compare total
time across presenters. Physical mouse and display response require separate measurement.

Use `python3 scripts/test-aim-tracking.py --hedgehog` to check scoped clicks
against the frame history from the asynchronous presenter.
Run `python3 scripts/test-lobby.py --focus` to check Mac fullscreen transitions,
mouse capture and a Slate click on Play Offline after simulated late capture.
Run `python3 scripts/test-lobby.py --settings` for persistence.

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

### Directional shadows

Use the [TSR flicker check](#tsr-flicker-check) with `-ERFlickerCompetitive`
or `-ERFlickerPerformance`. For a matched SMRT control add
`-ExecCmds="r.Shadow.Virtual.ProjectionMethodDirectional 0"` instead of
`-ERBaselineGPU`, which changes other budgets too. This keeps 4 SMRT rays on
Competitive and 8 on Performance. Compare the moving diagonal shadow on the
facade, the fence and the panel edges at the same frame.

For the brick divider, keep seed 8318, change the URL to `?MapSeed=8318?MapCrossing=2`
on the same map and add `-ERFlickerBreach`. This replaces the six passes with
96 TSR frames in `Saved/Testing/Breach-*.png`. Check `ER_SHADOW_BREACH` for
blocked then open. Frame 16 cuts the brick cells. Compare frames 15, 16, 17
and 44. The crate and wall behind the opening should be visible in frame 16,
along with the new patch of light on the grass. Check fine fence detail
separately for temporal trails. Watch for stale shadows through the 4 cm/frame strafe from
frame 49. Keep each run's images separate.

### TSR flicker check

Use the same Development build and Central Building layout
`/Game/EclipseRecoil/Maps/L_CentralBuilding?MapSeed=8318?MapCrossing=3` for all four runs.
Start each with `-ERIndustrialMapProbe -ERFlickerGallery -ERPerformanceAudit -EROutdoorLightingSeed=42 -RenderOffscreen -windowed -ResX=1280 -ResY=720`
and the additional flags below. Leave TSR flicker rejection enabled throughout.

| Preset | Baseline GPU settings | Optimized GPU settings |
| --- | --- | --- |
| Balanced | `-ERBaselineGPU` | No extra flags |
| Competitive | `-ERFlickerCompetitive -ERBaselineGPU` | `-ERFlickerCompetitive` |

The standalone probe
uses a fixed 60 Hz simulation and 67% scale, warms each view for 48 frames, then writes
72 consecutive `Saved/Testing/Flicker-<pass>-<frame>.png` images per pass. Archive
all 432 images and the log separately by preset and GPU settings before each new run.
Check the `ER_GPU_BUDGET` and `ER_FLICKER` entries for the intended settings and matching views.
Passes 0/1 pan across the distant perimeter and 2/3 strafe 3 cm per
frame at 22 m from the divider (TAAU then TSR). Passes 4/5 pan across a controlled
concrete/brick overlap using TSR, first coplanar and then with the fixed-box render
margins. Within each preset, compare the same frames and motion-aligned crops across
the two runs. Report changes in shimmer, lost detail and trails on TSR passes 1, 3
and 5 separately. Use the TAAU passes and coplanar overlap as controls.
Screenshot readback makes wall-clock FPS unsuitable for performance comparisons.
The fixed-scale gallery does not exercise adaptive output. Check motion separately
in automatic mode on 4K/5K displays during reduction and recovery, recording
`ER_RENDER_OUTPUT` transitions when they occur.

For a repeatable automatic-mode strafe, add `-ERFlickerAdaptive` to the gallery
and replace the offscreen and window size flags with the target display settings.
For Mac exclusive fullscreen on the primary external display, use
`-Res=1280x720wf -ERLabTiming -ERPresentBench=external -ERBenchExclusive`.
Start with the same automatic preset as the probe and check `ER_BENCH` and
`ER_EXCLUSIVE`. The probe repeats the divider strafe for 1,026 simulation frames
before saving pass 3 frames 018–053 at display resolution. Check the logged
primary fraction and output size during capture. On the Mac 5K display the
readback itself can trigger an adjustment near frame 050. Compare frames
018–045 only if both scales stay stable, and inspect transitions separately.
Add `-ERFlickerWarmStart` to spend the first 960 of the 1,026 warmup frames
at the benchmark spawn before moving to the divider. This can exercise the
Balanced fallback before readback. On Competitive, verify that the capped
output stays unchanged. Neither sequence guarantees recovery on Balanced.

Add `-ERGhostMesh=<skeletal mesh object path>` to replace the gallery with a
horizontal sweep against a dark wall. Use `-ERBrightWall` for concrete. The camera
is stationary and motion blur is off. Each `History-<pass>-<frame>.png` sequence
has an empty background (0–5), a moving mesh (6–55) and an empty tail (56–63).
Compare vacated pixels with the empty background and a nearby untouched patch.
Passes 0–2 use no AA, TAAU and preset TSR. Passes 3–4 test alternate TSR history
and velocity settings, with flicker rejection disabled in pass 4. These overrides
last only for the probe process. This isolates temporal reconstruction from
gameplay effects, camera movement and network interpolation.
