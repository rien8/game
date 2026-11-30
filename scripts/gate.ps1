# gate.ps1 - Run the phase gates (G0-G3 + world matrix) in one shot.
#
# Usage:
#   pwsh -File scripts/gate.ps1              # fast gates: build, tests, style, data
#   pwsh -File scripts/gate.ps1 -Full        # + world_check 5x32 @192, golden check, G5c headless smoke
#                                            #   and G5d five-domain playthrough (P4.6)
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

# --- G4: A9 无启迪 + 确定性单测（P1.9 起纳入快速门禁）------------------------
Invoke-GateStep 'G4a A9 no-inspiration static check' {
	pwsh -NoProfile -File scripts/check-a9.ps1
}
Invoke-GateStep 'G4b determinism unit tests (A6)' {
	& .\build\bin\unit_tests.exe --filter=sim_world
	if ($LASTEXITCODE -ne 0) { throw "determinism tests failed" }
}
# --- G3: data layer ---------------------------------------------------------
Invoke-GateStep 'G3 data_check' {
	& .\build\bin\sim_cli.exe data_check
}

# --- world matrix + golden --------------------------------------------------
if ($Full) {
	Invoke-GateStep 'G5a A4 hundred-year acceptance (5 domains x 4 seeds, 192x192)' {
		& .\build\bin\sim_cli.exe a4 --seeds=4 --size=192 --tag=gate_a4
		if ($LASTEXITCODE -ne 0) { throw "A4 failed" }
	}
	Invoke-GateStep 'G5b A7 performance bench (1500 humans, 192x192)' {
		$log = (& .\build\bin\sim_cli.exe bench --size=192 --ticks=180 --repeats=2 --humans=1450) | Out-String
		Write-Host $log.Trim()
		if ($LASTEXITCODE -ne 0) { throw "bench failed" }
	}
	# P3.3: native tests + Godot import + bridge/battle/menu/headless smoke chain + leak grep.
	Invoke-GateStep 'G5c headless smoke (GDExtension chain + 365d world + leak check)' {
		cmd /c scripts\test-headless.bat
		if ($LASTEXITCODE -ne 0) { throw "headless smoke failed" }
	}
	# P4.6: 五域端到端可玩性验收（世界运营 + 妖王围猎 + 副本 + 报告落盘）。
	Invoke-GateStep 'G5d five-domain playthrough (P4.6)' {
		$playthrough_log = (& "$Root\godot\Godot_v4.7.2-stable_win64_console.exe" --headless --path game --script res://scripts/playthrough_smoke.gd 2>&1) | Out-String
		Write-Host $playthrough_log.Trim()
		if ($LASTEXITCODE -ne 0) { throw "five-domain playthrough failed (exit $LASTEXITCODE)" }
		if ($playthrough_log -notmatch 'PLAYTHROUGH_OK') { throw "PLAYTHROUGH_OK marker missing" }
	}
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
