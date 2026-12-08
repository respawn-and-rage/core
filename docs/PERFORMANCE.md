# Performance settings

**Code:** `ERPerformanceSettings`, `ERResolutionPolicy`.

Setup → Performance, local and immediate, saved under `EclipseRecoil.Performance`. Native startup
applies the base profile for local and packaged runs; do not restore launcher overrides.

| Preset | Resolution | AA | GI | Reflections | Shadows | Effects | Post | Textures | Cap |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Competitive | manual 67% | TAAU | off | off | low | minimum | low | medium | 144 |
| Performance | auto | TAAU | off | off | low | low | medium | medium | 90 |
| **Balanced** (default) | auto | TAAU | Lumen medium | SSR | medium | medium | high | high | 90 |
| Quality | auto | TAAU | Lumen high + HW RT | Lumen | high | high | ultra | ultra | 90 |

Competitive keeps low dynamic shadows so roofs can block direct sunlight. Shadows Off remains a manual option.
With both Lumen GI and Lumen reflections off, group 0 disables distance-field ambient
occlusion. `DefaultScalability.ini` reduces the unoccluded sky contribution and keeps
one screen-space ambient occlusion level at minimum post quality for contact shading.

Fresh profiles, `SetDefaults` and legacy `Defaults=1` select Balanced; saved custom choices stay.
Lumen medium is the engine's group 1 (irradiance-volume final gather) and Lumen high its group 3.
Sun shadows use the engine's top virtual shadow map resolution only at high shadows; medium
keeps the standard resolution.
`r.MaterialQualityLevel` stays High when effects are minimum, a workaround for orange Paragon
skin patches whose root cause was never isolated. Do not claim it was.

Automatic resolution uses `ERResolutionPolicy` on real RHI frame history: 60 FPS target, band
56–66, 3s sustain, 4s hold, and at least 130 ms between scale changes. The scene is capped at 1080p
and UI stays at viewport resolution.
`-ERPerformanceAudit` logs it. Lower effect levels bound local debris, decals and block effects and
disable cloth at minimum. Competitive stays manual because the governor would spend headroom on
resolution. No FPS figures are guarantees.

## Verify

Native: `EclipseRecoil.Menu.PerformancePreferences`, `EclipseRecoil.Player.ResolutionHysteresis`.
