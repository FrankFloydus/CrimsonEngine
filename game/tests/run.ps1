param(
    [string] $Engine = (Join-Path $PSScriptRoot '../../CrimsonEngine.exe'),
    [ValidateSet('All', 'Runtime', 'Editor')]
    [string] $Group = 'All',
    [string[]] $Suite
)

$ErrorActionPreference = 'Stop'
if ($Suite -and $Group -ne 'Runtime') {
    throw '-Suite requires -Group Runtime.'
}
foreach ($name in $Suite) {
    if ($name -notmatch '^[a-z0-9_]+$') {
        throw "Invalid runtime suite name: $name"
    }
}
$enginePath = (Resolve-Path -LiteralPath $Engine).Path
$gamePath = Split-Path -Parent $PSScriptRoot
$runPath = Join-Path ([IO.Path]::GetTempPath()) ('crimson-tests-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($runPath)
Write-Host "Crimson test logs in $runPath"

function Invoke-SuiteProcess {
    param([string] $Name, [string[]] $Arguments, [string] $CompletionPattern, [string[]] $UserArguments = @())
    $log = Join-Path $runPath "$Name.log"
    $process = Start-Process -FilePath $enginePath -WindowStyle Hidden -PassThru -ArgumentList (
        $Arguments + '--log-file' + ('"{0}"' -f $log) + $UserArguments
    )
    try {
        $finished = $process.WaitForExit(240000)
        if (-not $finished) {
            $process.Kill()
            $process.WaitForExit()
            Write-Warning "$Name timed out. See $log"
            return $false
        }
        $exitCode = $process.ExitCode
    } finally {
        $process.Dispose()
    }
    if (-not (Test-Path -LiteralPath $log -PathType Leaf)) {
        Write-Warning "$Name produced no log. Exit code $exitCode."
        return $false
    }
    $result = Get-Content -LiteralPath $log -Raw
    if ($exitCode -ne 0 -or $result -notmatch $CompletionPattern -or $result -match '(?m)^\s*(SCRIPT|SHADER) ERROR:') {
        Write-Warning "$Name failed. Exit code $exitCode. See $log"
        Get-Content -LiteralPath $log -Tail 35 | Out-Host
        return $false
    }
    $result -split '\r?\n' |
        Where-Object { $_ -match '^(SUITE |CRIMSON_TESTS |.*\b(failures|failed)[=:]0\s*$)' } |
        Out-Host
    return $true
}

$success = $true
if ($Group -in @('All', 'Runtime')) {
    $options = @('--headless', '--path', ('"{0}"' -f $gamePath), '--script', 'res://tests/run.gd')
    if ($Suite) {
        $suiteFilter = @('--') + $Suite
    } else {
        $suiteFilter = @()
    }
    $success = Invoke-SuiteProcess -Name runtime -Arguments $options -UserArguments $suiteFilter -CompletionPattern '(?m)^CRIMSON_TESTS cases=\d+ passed=\d+ failed=0 assertions=\d+ suite_errors=0 suites=[1-9]\d*'
    if (-not $Suite) {
        $options = @('--headless', '--path', ('"{0}"' -f $gamePath), '--quit-after', '45', 'res://world/streaming_world.tscn')
        if (Invoke-SuiteProcess -Name streaming-world-startup -Arguments $options -CompletionPattern '(?m)^Crimson Engine v') {
            Write-Host 'STREAMING_WORLD_STARTUP passed'
        } else {
            $success = $false
        }
    }
}

if ($Group -in @('All', 'Editor')) {
    $scripts = @(Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'editor') -File -Filter 'test_*.gd')
    if ($scripts.Count -eq 0) {
        throw 'No editor fixtures found.'
    }
    foreach ($script in $scripts) {
        $fixturePath = Join-Path $runPath $script.BaseName
        [void][IO.Directory]::CreateDirectory($fixturePath)
        Copy-Item -LiteralPath $scripts.FullName -Destination $fixturePath
        @'
config_version=5

[application]
config/name="Crimson Landscape Editor Test"

[rendering]
renderer/rendering_method="gl_compatibility"
'@ | Set-Content -LiteralPath (Join-Path $fixturePath 'project.godot') -Encoding ascii
        $options = @('--headless', '--fixed-fps', '60', '--path', ('"{0}"' -f $fixturePath))
        if ($script.BaseName -ne 'test_terrain_transfers') {
            $options += '--editor'
        }
        $options += @('--script', ('res://{0}' -f $script.Name))
        if (-not (Invoke-SuiteProcess -Name $script.BaseName -Arguments $options -CompletionPattern '(?m)^.*\b(failures|failed)[=:]0\s*$')) {
            $success = $false
        }
    }
}
if (-not $success) {
    exit 1
}
