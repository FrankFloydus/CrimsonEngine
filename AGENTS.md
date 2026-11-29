# Crimson project instructions

Crimson is a Windows-first custom Godot engine and its authored RPG project. This repository contains the native engine, the playable project, the local manual, and the installed editor with its Windows runtime dependencies. Apply this file across the repository and read the scoped guide for the area you change.

## Repository map

| Path | Role |
| --- | --- |
| [`crimson-engine/`](crimson-engine/AGENTS.md) | Native engine fork, renderer, resource types, Landscape editor, and authoring tools. |
| [`game/`](game/AGENTS.md) | Godot project rooted at `game/project.godot`. Includes scenes, source assets, editor addons, terrain data, and the test suite. |
| [`manual/`](manual/AGENTS.md) | Static world-authoring manual. Open `manual/dist/index.html` locally. |
| `CrimsonEngine.exe` | Single installed Windows editor. `D3D12Core.dll` and `d3d12SDKLayers.dll` beside it provide the Direct3D 12 Agility runtime. |

## Scope and version control

- Make only the changes the user explicitly requests. Ask in chat before expanding scope or adding a feature, tool, or project file. Preserve existing edits and authored settings.
- Use Git from this root. The existing Crimson history is preserved, and engine-only revisions predating this layout have engine files at their repository root. `origin` is `FrankFloydus/CrimsonEngine`. The Godot upstream remote is for reference and fetches.
- Use Git LFS for the installed executable and the checked-in binary terrain bake resources. After a clone, run `git lfs pull` before opening the game. Keep scene-consumed bakes, source art, `.uid` and `.import` sidecars, native addon runtime dependencies, and the static manual in version control. Keep the `.godot` import cache, incomplete bake staging, temporary link outputs, and SCons products local.
- Some upstream Godot workflows remain under `crimson-engine/.github/` with the engine sources. This layout has local validation through `game/tests/run.ps1`.

## Run, verify, and install

From the repository root in PowerShell, launch the installed editor against the current game folder with:

```powershell
& .\CrimsonEngine.exe --editor --path .\game
```

- Build the candidate from `crimson-engine/` and use `crimson-engine/bin/` for the resulting binaries and intermediates. Use the [engine guide](crimson-engine/AGENTS.md) for dependencies and the verified Windows build command. A build must never publish to the project root. Test and install are separate steps.
- Verify the actual path and build under test. For an editor or renderer change, run the relevant viewport and runtime checks against the internal candidate. Run the full suite from the root using `& .\game\tests\run.ps1 -Engine (Resolve-Path .\crimson-engine\bin\godot.windows.editor.x86_64.exe).Path -Group All`. Use a disposable project or a copy of the authored world for destructive tests, save/reopen checks, or controlled captures.
- Keep exactly one installed engine executable in the project root, `CrimsonEngine.exe`. Update it in place from the verified candidate. Do not add a second installed copy, differently named build, or console launcher.
- Before replacing the installed binary, check whether the editor or game is running. If either is open, ask the user in chat to save and close it. Wait until it has closed. Do not close it yourself. Apply the same care before moving an open project or replacing its scene data.
- Terminal and project-file work are the normal workflow. The user's desktop, running editor, and external reference tools require separate authorization for interactive operation.

## Current verified baseline

- The Windows game uses Forward+ on D3D12. Its entry scene is `res://world/landscape_world.tscn`. The streaming world smoke test also runs `res://world/streaming_world.tscn`.
- The native Landscape editor owns terrain creation, sculpting, paint targets, and streaming-aware authoring. In Sculpt, Shift+wheel adjusts size and Ctrl+wheel adjusts strength. Paint uses Shift+wheel for size. A held stroke remains one Undo action.
- Game-side weather and editor preview drive lighting, cloud layers, precipitation, and wind. Authored ground snow uses Landscape Paint. Legacy materials project mesh snow and can opt in to fading rock paleness during Blizzard. See the scoped guides for entry points and ownership.
- The latest verified installed build passed 2,063 runtime cases and 38 editor fixtures. The saved test terrain has approximately 0.98 m paint-sample spacing. The measured cold Powder Snow first draw still paused for about 2.5 s. An initial terrain bake is a separate long operation. Treat these as baseline measurements rather than guarantees for other worlds or hardware.

When a task changes a documented contract, update the relevant scoped guide and the affected authoring instructions. Keep snapshot measurements dated or tied to the scenario that produced them. [Codex project instruction guidance](https://learn.chatgpt.com/docs/agent-configuration/agents-md)
