# gate.ps1 - Run the phase gates (G0-G3 + world matrix) in one shot.
#
# Usage:
#   pwsh -File scripts/gate.ps1              # fast gates: build, tests, style, data
#   pwsh -File scripts/gate.ps1 -Full        # + world_check 5x32 @192 and golden check
#   pwsh -File scripts/gate.ps1 -SkipBuild   # only run the checks (binaries already built)
#
# Exit code 0 = every gate passed.

param(
	[switch]$Full,
	[switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
Set-Location $Root

$script:failures = 0
$script:step = 0
$script:started = Get-Date

function Invoke-GateStep {
	param([string]$Name, [scriptblock]$Body)

	$script:step += 1
	Write-Host ''
	Write-Host ("== [{0}] {1} ==" -f $script:step, $Name) -ForegroundColor Cyan

	$global:LASTEXITCODE = 0
	$code = 0
	$sw = [System.Diagnostics.Stopwatch]::StartNew()
	try {
		& $Body
		$code = if ($null -eq $global:LASTEXITCODE) { 0 } else { $global:LASTEXITCODE }
	} catch {
		Write-Host ("   " + $_.Exception.Message) -ForegroundColor Red
		$code = 1
	}
	$sw.Stop()
	$elapsed = [math]::Round($sw.Elapsed.TotalSeconds, 1)

	if ($code -ne 0) {
		$script:failures += 1
		Write-Host ("   [FAIL] {0} (exit {1}, {2}s)" -f $Name, $code, $elapsed) -ForegroundColor Red
	} else {
		Write-Host ("   [PASS] {0} ({1}s)" -f $Name, $elapsed) -ForegroundColor Green
	}
}

# --- G0: build both variants -------------------------------------------------
if (-not $SkipBuild) {
	Invoke-GateStep 'G0a build template_debug' {
		cmd /c "python -m SCons target=template_debug gdext=no -j8 2>&1" | Out-Null
	}
	Invoke-GateStep 'G0a build template_release' {
		cmd /c "python -m SCons target=template_release gdext=no -j8 2>&1" | Out-Null
	}
	Invoke-GateStep 'G0b zero compiler warnings' {
		$log = (& cmd /c "python -m SCons target=template_release gdext=no -j8 2>&1") | Out-String
		$hits = @(($log -split "`r?`n") | Where-Object { $_ -match 'warning C' })
		if ($hits.Count -gt 0) {
			$hits | Select-Object -First 10 | ForEach-Object { Write-Host ("   " + $_) }
			throw ('{0} compiler warning(s)' -f $hits.Count)
		}
	}
}

# --- G1: native unit tests (release + debug) --------------------------------
Invoke-GateStep 'G1 unit tests (release)' {
	& .\build\bin\unit_tests.exe --verbose
}
Invoke-GateStep 'G1 unit tests (debug)' {
	& .\build\bin\unit_tests_dbg.exe
}

# --- G2: AGENT.md self-checks ------------------------------------------------
Invoke-GateStep 'G2 style checks' {
	pwsh -NoProfile -File scripts\check-style.ps1
}

# --- G3: data layer ---------------------------------------------------------
Invoke-GateStep 'G3 data_check' {
	& .\build\bin\sim_cli.exe data_check
}

# --- world matrix + golden --------------------------------------------------
if ($Full) {
	Invoke-GateStep 'world_check 5 domains x 32 seeds @192' {
		& .\build\bin\sim_cli.exe world_check --seeds=32 --size=192
	}
	Invoke-GateStep 'tile golden 8/8' {
		& .\build\bin\sim_cli.exe dump-tiles --seeds=8 --size=128 --check-golden
	}
}

$elapsed = [math]::Round(((Get-Date) - $script:started).TotalSeconds, 1)
Write-Host ''
if ($script:failures -gt 0) {
	Write-Host ("[GATE] FAILED: {0} step(s) failed in {1}s" -f $script:failures, $elapsed) -ForegroundColor Red
	exit 1
}
Write-Host ("[GATE] OK: all {0} step(s) passed in {1}s" -f $script:step, $elapsed) -ForegroundColor Green
exit 0
