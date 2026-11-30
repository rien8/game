# check-env.ps1 - Verify the local toolchain required by sandbox-sim.
# Usage: pwsh -File scripts/check-env.ps1
# Exit code 0 = all required checks passed, 1 = at least one required check failed.

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
Set-Location $Root

$script:failures = 0
$script:results = [System.Collections.Generic.List[object]]::new()

function Add-Check {
	param(
		[string]$Name,
		[bool]$Ok,
		[string]$Detail,
		[bool]$Required = $true
	)
	$state = if ($Ok) { 'PASS' } elseif ($Required) { 'FAIL' } else { 'WARN' }
	if (-not $Ok -and $Required) { $script:failures++ }
	$script:results.Add([pscustomobject]@{ Check = $Name; State = $state; Detail = $Detail })
}

function Get-CommandPath([string[]]$Candidates) {
	foreach ($c in $Candidates) {
		if ($c -and (Test-Path $c)) { return (Resolve-Path $c).Path }
	}
	return $null
}

# --- 1. Python -------------------------------------------------------------
$python = Get-Command python -ErrorAction SilentlyContinue
if ($python) {
	$pyVer = (& python -c "import sys; print('%d.%d' % sys.version_info[:2])" 2>&1) -join ''
	$pyNum = [version]($pyVer.Trim())
	Add-Check 'Python >= 3.10' ($pyNum -ge [version]'3.10') "found $pyVer at $($python.Source)"
} else {
	Add-Check 'Python >= 3.10' $false 'python not found on PATH'
}

# --- 2. SCons (via python -m SCons) ---------------------------------------
if ($python) {
	$sconsOut = (& python -m SCons --version 2>&1) -join "`n"
	if ($sconsOut -match 'SCons') {
		Add-Check 'SCons >= 4.0' $true 'python -m SCons available'
	} else {
		Add-Check 'SCons >= 4.0' $false 'install with: python -m pip install scons'
	}
} else {
	Add-Check 'SCons >= 4.0' $false 'skipped (no python)'
}

# --- 3. MSVC toolchain -----------------------------------------------------
$vswhere = Get-CommandPath @(
	"${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe",
	'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
)
if ($vswhere) {
	$vsPath = (& $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>&1) -join ''
	$vsPath = $vsPath.Trim()
	if ($vsPath) {
		$cl = Get-ChildItem (Join-Path $vsPath 'VC\Tools\MSVC') -Directory -ErrorAction SilentlyContinue |
			Sort-Object Name -Descending |
			ForEach-Object { Join-Path $_.FullName 'bin\Hostx64\x64\cl.exe' } |
			Where-Object { Test-Path $_ } |
			Select-Object -First 1
		# cl.exe = ...\VC\Tools\MSVC\<version>\bin\Hostx64\x64\cl.exe
		$msvcRoot = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $cl)))
		$ver = Split-Path -Leaf $msvcRoot
		Add-Check 'MSVC C++ toolset' ([bool]$cl) $(if ($cl) { "MSVC $ver at $vsPath" } else { "VC tools missing under $vsPath" })
	} else {
		Add-Check 'MSVC C++ toolset' $false 'vswhere found no VC++ installation'
	}
} else {
	Add-Check 'MSVC C++ toolset' $false 'vswhere.exe not found (install Visual Studio with Desktop C++)'
}

# --- 4. Godot 4.x binary (local, gitignored) -------------------------------
$godotExe = Get-ChildItem (Join-Path $Root 'godot') -Filter 'Godot_v*_console.exe' -ErrorAction SilentlyContinue |
	Sort-Object Name -Descending | Select-Object -First 1
if (-not $godotExe) {
	$godotExe = Get-ChildItem (Join-Path $Root 'godot') -Filter 'Godot_v*.exe' -ErrorAction SilentlyContinue |
		Sort-Object Name -Descending | Select-Object -First 1
}
Add-Check 'Godot 4.x binary' ([bool]$godotExe) $(if ($godotExe) { $godotExe.FullName } else { 'godot/Godot_v*_console.exe not found (local SDK, gitignored)' })

# --- 5. godot-cpp prebuilt static libraries --------------------------------
$prebuilt = @('template_debug', 'template_release') | ForEach-Object {
	Join-Path $Root "godot-cpp\bin\libgodot-cpp.windows.$_.x86_64.lib"
}
$missing = $prebuilt | Where-Object { -not (Test-Path $_) }
Add-Check 'godot-cpp prebuilt libs' ($missing.Count -eq 0) $(if ($missing.Count -eq 0) { 'debug + release static libs present' } else { "missing: $($missing -join ', ')" }) -Required $false

# --- 6. Repo layout --------------------------------------------------------
$requiredPaths = @(
	'AGENT.md',
	'SConstruct',
	'core\include',
	'core\src',
	'tests',
	'scripts\build-all.bat'
)
$missingPaths = $requiredPaths | Where-Object { -not (Test-Path (Join-Path $Root $_)) }
Add-Check 'Repo layout' ($missingPaths.Count -eq 0) $(if ($missingPaths.Count -eq 0) { 'required paths present' } else { "missing: $($missingPaths -join ', ')" })

# --- 7. Disk space ---------------------------------------------------------
try {
	$drive = Get-PSDrive -Name ($Root.Substring(0, 1)) -ErrorAction Stop
	$freeGb = [math]::Round($drive.Free / 1GB, 1)
	Add-Check 'Disk free >= 2 GB' ($freeGb -ge 2.0) "$freeGb GB free on $($Root.Substring(0,1)):"
} catch {
	Add-Check 'Disk free >= 2 GB' $false "cannot query drive for $Root" -Required $false
}

# --- 8. build/ writable ----------------------------------------------------
try {
	$probe = Join-Path $Root 'build'
	if (-not (Test-Path $probe)) { New-Item -ItemType Directory -Path $probe -Force | Out-Null }
	$probeFile = Join-Path $probe '.env_probe'
	Set-Content -Path $probeFile -Value 'ok' -Encoding ascii
	Remove-Item $probeFile -Force
	Add-Check 'build/ writable' $true $probe
} catch {
	Add-Check 'build/ writable' $false $_.Exception.Message
}

# --- Summary ---------------------------------------------------------------
$script:results | Format-Table -AutoSize -Property Check, State, Detail
if ($script:failures -gt 0) {
	Write-Host "[FAIL] $script:failures required check(s) failed." -ForegroundColor Red
	exit 1
}
Write-Host '[PASS] environment looks good.' -ForegroundColor Green
exit 0
