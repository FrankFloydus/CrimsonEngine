# Crimson engine agent guide

The [project instructions](../AGENTS.md) apply here. This directory contains the native Godot-based engine source. The [game project](../game/) owns the authored scenes, assets, runtime scripts and project-specific tests. For authoring workflows, see the [local manual](../manual/dist/index.html).

## Where to work

| Area | Entry points |
| --- | --- |
| Native class and editor registration | [`modules/crimson_world/register_types.cpp`](modules/crimson_world/register_types.cpp), [`modules/crimson_world/SCsub`](modules/crimson_world/SCsub), and [`scene/register_scene_types.cpp`](scene/register_scene_types.cpp). |
| Landscape editor and viewport input | [`crimson_terrain_editor.cpp`](modules/crimson_world/crimson_terrain_editor.cpp), its `crimson_terrain_editor_*` files, and [`crimson_landscape_brush_settings.cpp`](modules/crimson_world/crimson_landscape_brush_settings.cpp). Height strokes, region tools and brush application live in the native terrain implementation. |
| Landscape data, paint and streaming | [`crimson_terrain.h`](modules/crimson_world/crimson_terrain.h), [`crimson_terrain_bake.cpp`](modules/crimson_world/crimson_terrain_bake.cpp), [`crimson_terrain_paint_targets.cpp`](modules/crimson_world/crimson_terrain_paint_targets.cpp), [`streaming_world.cpp`](modules/crimson_world/streaming_world.cpp), and [`streaming_world_terrain_lod.cpp`](modules/crimson_world/streaming_world_terrain_lod.cpp). |
| Terrain materials and snow | [`crimson_terrain_ground_material.cpp`](modules/crimson_world/crimson_terrain_ground_material.cpp), [`LegacySpecularMaterial3D`](doc/classes/LegacySpecularMaterial3D.xml), [`SnowProjection`](doc/classes/SnowProjection.xml), and the [Forward+ snow pass](servers/rendering/renderer_rd/forward_clustered/render_forward_clustered_snow.cpp). |
| Water and landscape authoring tools | [`crimson_water_profile.h`](modules/crimson_world/crimson_water_profile.h), [`crimson_river.cpp`](modules/crimson_world/crimson_river.cpp), [`crimson_landscape_spline.cpp`](modules/crimson_world/crimson_landscape_spline.cpp), [`crimson_mountain_generator.cpp`](modules/crimson_world/crimson_mountain_generator.cpp), and the native foliage and plant variation sources in [`modules/crimson_world`](modules/crimson_world/). |
| Game weather and cave tooling | The game [weather controller](../game/world/environment/weather/weather.gd) and [Weather Preview addon](../game/addons/weather_preview/) own weather behavior. Cave tooling is a separate [GDExtension](../game/addons/cave_native/) with its own CMake build. |

## Landscape editing and persistence

- In Sculpt, Shift+wheel adjusts brush size and Ctrl+wheel adjusts tool strength. Brush size uses the current Landscape units and Paint's scroll increment. In Paint, Shift+wheel adjusts brush size. A captured stroke keeps the initiating viewport and input device, and an accepted held gesture remains one Undo action. Ordinary scroll zooms between strokes. Keep modified wheel dispatch ahead of the captured-input guard.
- Paint sweeps between eligible cursor samples. The residency check applies to the whole captured footprint, and a later valid dab can recover after an unloaded-boundary rejection in the same stroke. Verify the shared edge, released stroke, and Undo behavior when changing this path. A finer brush control alone leaves the stored sample grid unchanged. The saved landscape was tested at about 0.98 m paint-sample spacing.
- Keep existing terrain data readable and preserve saved layer weights, scene transforms, and cell ownership across editor changes. Named paint layers share the ground shader for a matching configuration. Terrain baking also writes backing resources for height, distant height and ground materials. The editor skips thumbnail generation when it recognizes that backing set. Ordinary material and image previews still work.
- Reproduce changes to save or paint routing on a disposable project or a copy of the authored world, including reopen, streamed component boundaries, and Undo. A full initial terrain bake remains a separate long operation.

## Rendering and materials

- The game currently uses Forward+ with the D3D12 Windows driver. Inspect the game's `project.godot` and test the intended renderer when modifying shader outputs, render passes, or pipeline setup. Update the relevant material bindings, shader variants and renderer interfaces together. For the full material interface, start with [`legacy_specular_material_3d.cpp`](scene/resources/3d/legacy_specular_material_3d.cpp) and [`snow_projection.cpp`](scene/resources/3d/snow_projection.cpp).
- Projected mountain snow uses mesh-relative coordinates. Ground snow uses authored paint layers and terrain-anchored texture coordinates. The terrain anti-tiling path blends fixed texture scales, preserving the paint weights and avoiding the stretched noise caused by the previous UV warp. Validate texture, lighting and transitions in Clear and Blizzard where applicable.
- **Pale in Blizzard** is a Legacy material opt-in under **Surface Effects → Rock Weather**. The game weather controller drives the `crimson_blizzard_rock_paleness` shader global and exposes **Blizzard Rock Paleness** under **Lighting**, with a default of 0.22. It fades with the storm and leaves authored snow coverage intact.
- The cold saved-world Powder Snow replacement test fell from about 52 seconds to 2.5 seconds for the first draw and held about 82 FPS after that. These are measurements on the tested world and machine. The cold first shader draw still pauses appreciably. Headless tests cover behavior and validation errors. Screenshot and GPU timing checks are separate.

## Build and verify

Build from this directory. Build revision metadata follows the Git root one level up in the monorepo and also supports older engine-only checkouts.

Use Python with SCons 4.11.1, an MSVC 14.5 Windows x64 toolchain and Windows SDK 10.0.26100.0 to reproduce the verified Windows editor build. Confirm the Python environment with `python -m SCons --version`. For D3D12, [`platform/windows/detect.py`](platform/windows/detect.py) checks the required Mesa/NIR library dependency. [`misc/scripts/install_d3d12_sdk_windows.py`](misc/scripts/install_d3d12_sdk_windows.py) provisions the Windows D3D12 build dependencies when needed. The Agility SDK path is an optional build setting. The Microsoft-signed Agility runtime pair `D3D12Core.dll` and `d3d12SDKLayers.dll` beside the installed engine matches the verified candidate's `bin/` copies. These runtime DLLs and the Mesa/NIR link library serve different build and runtime roles. The verified build uses `accesskit=no`.

From `crimson-engine/` in PowerShell:

```powershell
python -m SCons platform=windows target=editor arch=x86_64 msvc_version=14.5 accesskit=no optimize=speed_trace lto=none progress=no -j16 bin/godot.windows.editor.x86_64.exe
$engineCandidate = (Resolve-Path -LiteralPath .\bin\godot.windows.editor.x86_64.exe).Path
& ..\game\tests\run.ps1 -Engine $engineCandidate -Group All
```

The [test guide](../game/tests/README.md) explains group and suite selection. Check the runner's exit status and its runtime and editor completion reports. Latest verified baseline for the installed candidate is 2,063 runtime cases across 24 suites, 12,924 runtime assertions and 38 editor fixtures. The Sculpt and Paint viewport fixtures reported 373 and 29 assertions respectively with zero failures.

Keep internal binaries and intermediates under `crimson-engine/bin`. Native source and the installed binary can be at different revisions during a change. Compare hashes to confirm which candidate was tested and installed. Follow the [project's installation rules](../AGENTS.md) before replacing the single root `CrimsonEngine.exe`.
