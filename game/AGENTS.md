# Crimson game agent guidance

This directory is the Godot project root. Follow the [project instructions](../AGENTS.md) and the [engine guide](../crimson-engine/AGENTS.md) when work crosses into native code. Use the [local manual](../manual/dist/index.html) for designer-facing workflows. Verify exact labels and paths against the live editor or source when a subsystem README describes an older workflow.

## Entry points and ownership

- `project.godot` starts `res://world/landscape_world.tscn`. On Windows it uses Forward+ with D3D12 and Jolt Physics. `res://world/streaming_world.tscn` is the separate streaming smoke scene used by the test runner. Changes to a world need verification against the scene that actually uses the changed data.
- Keep resource references project-relative under `res://`. Preserve existing UIDs and external resource links when moving or replacing assets. Give newly authored materials and scenes their own saved resources when designers need independent overrides.
- `addons/weather_preview/` owns the Weather dock. `addons/legacy_material_tools/` supplies the Legacy Material inspector's **Generate Surface Maps** controls. `addons/water_tools/` adds **Standalone Effects** within native **Landscape → Rivers**. `addons/cave_native/` contains the cave extension manifest, sources and build configuration. Its manifest expects `bin/cave_native.dll` on Windows.

## Landscape and saved terrain

- The primary scene's `StreamingWorld/Terrain` is a native `CrimsonTerrain` with 48×48 cells and saved data at `res://world/landscape`. Check `storage_path` on the target scene before editing terrain data. Other terrain directories require their own scene bindings.
- Treat scene settings, target material resources, and resident terrain data as authored inputs. Saved `cell_*.scn`, `heightfield.res`, `heightfield_lod.res`, `ground_material.res`, and `foliage.res` are written by the landscape workflow and can carry authored data or be required at scene load. Keep them together with the scene that uses them. `.godot/` import and editor caches, temporary `.bake-*` folders, logs, and linker scratch files are local output.
- Use **Landscape → Manage** for terrain and standing water settings, **Sculpt** for heights, **Paint** for automatic materials and named target layers, and **Foliage** for placement. In Sculpt, Shift+wheel adjusts brush size and Ctrl+wheel adjusts strength. In Paint, Shift+wheel adjusts brush size. Verify stroke, Undo, save and reopen behavior when changing authoring code. Test shared vertices with both resident and unloaded adjacent cells.

## Weather, materials and snow

- `world/environment/weather/weather.gd` coordinates the scene-bound sun, environment, player, terrain and streamed world. Nearby resources own climate, region, cloud and effect data. Preserve the assigned node references on the Weather node in each world scene. Validate weather transitions in the Weather dock as well as normal gameplay when touching preview or runtime behavior.
- `world/materials/landscape/` contains reusable Legacy surface resources and map sets. `world/materials/mountains/` contains bedrock materials and snow projections. **Mountain Generator** uses its Base Material inspector, and placeable mountain scenes live in `world/mountains/`.
- Mountain and rock snow use the optional `SnowProjection` resource on `LegacySpecularMaterial3D`. Landscape snow comes from paint weights and material snow masks under `world/materials/landscape/snow-and-frozen-marsh/`. Placeable snow patches, banks, and drifts are in its `drifts/` directory. Weather snowfall and wind run independently of authored surface coverage.
- **Legacy Material → Surface Effects → Rock Weather → Pale in Blizzard** opts a mesh material into exposed-rock tinting. **Weather → Lighting → Blizzard Rock Paleness** controls the amount during the transition. This tint preserves the painted and projected snow settings.

## Reusable world assets

- Use **Landscape → Rivers** to author native `CrimsonRiver` paths and per-point sections. **Standalone Effects** places editable waterfall and rock-contact scenes from `world/environment/water-fx/`. The same folder contains starter scenes, receiving-pool resources, and water profiles. Keep these effects modular so multiple worlds can instance and tune them.
- Use **Landscape → Caves** for native cave authoring. Shared cave modules and surface assets are in `world/caves/`.
- `vegetation/` holds source meshes and textures for plant and tree variants. `world/foliage/` defines the `CrimsonFoliageType` resources available to landscape placement. **Plant Variations** exports reusable mesh scenes and materials. Keep new foliage assignments compatible with the active weather wind inputs.

## Verification

Run the existing headless test runner with the candidate built inside the engine directory. From this game directory use:

```powershell
.\tests\run.ps1 -Engine ..\crimson-engine\bin\godot.windows.editor.x86_64.exe -Group All
.\tests\run.ps1 -Engine ..\crimson-engine\bin\godot.windows.editor.x86_64.exe -Group Runtime -Suite weather,terrain_paint
```

The runner reports the temp log directory, runs runtime cases from `tests/runtime/`, and creates disposable projects for `tests/editor/`. Use its exit status and per-fixture completion reports. Headless tests cover behavior and serialization. For a visual rendering change, also check the affected world and relevant weather on Forward+/D3D12. Keep captures, benchmark logs, and test-only copies outside the live game project.
