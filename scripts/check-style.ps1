# check-style.ps1 - Machine-checkable version of AGENT.md §5 self-checks (gate G2).
# Usage: pwsh -File scripts/check-style.ps1
# Exit code 0 = clean, 1 = at least one violation (file:line printed).

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
Set-Location $Root

$script:violations = 0

function Report-Violations {
	param(
		[string]$Name,
		[object[]]$Matches,
		[string]$Hint
	)
	if ($null -eq $Matches -or $Matches.Count -eq 0) {
		Write-Host "[PASS] $Name" -ForegroundColor Green
		return
	}
	Write-Host "[FAIL] $Name - $($Matches.Count) hit(s)" -ForegroundColor Red
	$Matches | Select-Object -First 25 | ForEach-Object {
		Write-Host ("       {0}:{1}: {2}" -f $_.Path.Replace("$Root\", ''), $_.LineNumber, $_.Line.Trim())
	}
	if ($Matches.Count -gt 25) { Write-Host "       ... ($($Matches.Count - 25) more)" }
	Write-Host "       fix: $Hint"
	$script:violations += $Matches.Count
}

$sourceRoots = @('core', 'tests') | Where-Object { Test-Path $_ }
$allSources = @(Get-ChildItem $sourceRoots -Recurse -File -Include *.h,*.cpp -ErrorAction SilentlyContinue)
# AGENT.md R2 例外：core/src/bind 是 GDExtension 边界层，允许 Godot 头与 try/catch
# （核心库仍必须无异常；bind 层用 /EHsc 把 Godot 调用包起来，异常不得穿回）。
$bindBoundary = [System.IO.Path]::Combine($Root, 'core', 'src', 'bind')
$allSources = @($allSources | Where-Object { -not $_.FullName.StartsWith($bindBoundary, [System.StringComparison]::OrdinalIgnoreCase) })
$allSourcePaths = @($allSources | Select-Object -ExpandProperty FullName)

# 1. No throw / try / catch anywhere in core + tests (AGENT.md R2).
$throwHits = @()
if ($allSourcePaths.Count -gt 0) {
	$throwHits = @(Select-String -Path $allSourcePaths -Pattern '\bthrow\b|\btry\b|\bcatch\b' -ErrorAction SilentlyContinue)
}
Report-Violations 'no throw/try/catch' $throwHits `
	'use std::expected / std::optional; abort is fine for unrecoverable states'

# 2. No std::pair / std::tuple as return types (AGENT.md R3).
$pairHits = @()
if ($allSourcePaths.Count -gt 0) {
	$pairHits = @(Select-String -Path $allSourcePaths -Pattern 'std::(pair|tuple)\s*<' -ErrorAction SilentlyContinue)
}
Report-Violations 'no std::pair/std::tuple' $pairHits 'use a named aggregate struct instead'

# 3. core/include must never include anything from src/ (AGENT.md §4.4).
$publicHeaders = @(Get-ChildItem 'core/include' -Recurse -File -Include *.h -ErrorAction SilentlyContinue)
$publicPaths = @($publicHeaders | Select-Object -ExpandProperty FullName)
$srcIncludeHits = @()
if ($publicPaths.Count -gt 0) {
	$srcIncludeHits = @(Select-String -Path $publicPaths -Pattern '#include\s+[<"].*\bsrc/' -ErrorAction SilentlyContinue)
}
Report-Violations 'no include of src/ from core/include' $srcIncludeHits `
	'public headers must stay self-contained'

# 4. core/include must only contain headers (AGENT.md §4.4).
$badFiles = @(Get-ChildItem 'core/include' -Recurse -File -ErrorAction SilentlyContinue |
	Where-Object { $_.Extension -ne '.h' })
if ($badFiles.Count -gt 0) {
	Write-Host "[FAIL] core/include contains non-.h files - $($badFiles.Count) hit(s)" -ForegroundColor Red
	$badFiles | Select-Object -First 25 | ForEach-Object { Write-Host ("       " + $_.FullName.Replace("$Root\", '')) }
	$script:violations += $badFiles.Count
} else {
	Write-Host '[PASS] core/include only contains .h files' -ForegroundColor Green
}

# 5. Core modules must not include Godot headers (bind/ is the only exception).
$coreFiles = @(Get-ChildItem 'core' -Recurse -File -Include *.h,*.cpp -ErrorAction SilentlyContinue |
	Where-Object { $_.FullName -notmatch '[\\/]bind[\\/]' })
$corePaths = @($coreFiles | Select-Object -ExpandProperty FullName)
$godotHits = @()
if ($corePaths.Count -gt 0) {
	$godotHits = @(Select-String -Path $corePaths -Pattern '#include\s+[<"](godot|gdextension)' -ErrorAction SilentlyContinue)
}
Report-Violations 'no Godot headers outside bind/' $godotHits `
	'only core/src/bind may include godot/gdextension'

# Summary --------------------------------------------------------------------
if ($script:violations -gt 0) {
	Write-Host "[FAIL] $script:violations style violation(s)." -ForegroundColor Red
	exit 1
}
Write-Host '[PASS] AGENT.md section 5 self-checks are clean.' -ForegroundColor Green
exit 0
