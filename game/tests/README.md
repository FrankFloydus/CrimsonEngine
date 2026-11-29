# Crimson tests

Run the runtime and editor suites from the game project in PowerShell.

```powershell
.\tests\run.ps1
.\tests\run.ps1 -Group Runtime -Suite weather,flatten
.\tests\run.ps1 -Engine 'C:\path\to\candidate.exe' -Group Editor
```

The default executable is the installed `CrimsonEngine.exe`. The runner starts a headless process, gives editor fixtures disposable projects, and prints the directory containing each log. It exits nonzero on assertion failures, missing completion reports, script or shader errors, and test timeouts. Temporary editor projects and logs are retained together in the printed directory for diagnostics.

Runtime suites live in `tests/runtime`. Each `test_*.gd` file implements `run(tests)` and registers named cases through `run_case` or `begin_case` and `end_case`. A case may contain several checks. The report counts cases and checks separately. The runtime runner can also be invoked directly from a console build.

```powershell
& $engine --headless --path . --script res://tests/run.gd -- weather
```

The editor fixtures drive Crimson's viewport and resource Inspector in a fresh project. Their checks complement the runtime suite. Visual rendering, GPU performance, and upstream Godot internals require their own verification.
