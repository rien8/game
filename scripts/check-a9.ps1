# A9 验收：代码与公开指令集中不存在「启迪 / 天道权柄」入口。
#
# 规则（plan §5 A9）：玩家只能通过首领视角的 13 条指令影响世界；
# 不允许出现直接改灵气/改煞气/改个体六维/改天道参数的可调用入口。
# 本脚本只做静态 grep：命中任何一条即失败，并打印文件:行号。

$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)

$patterns = @(
	'Inspiration',
	'Enlighten',
	'GodMode',
	'Cheat',
	'DebugSetQi',
	'DebugSetBlight',
	'SetQi\(',
	'SetBlight\(',
	'DebugKill',
	'DebugSpawn',
	'ForceSurge',
	'ForceTribulation'
)

# 只扫描会被玩家/桥接层直接调用的公开头与指令集；私有实现里的内部函数名不在范围内。
$targets = @(
	'core/include'
)

$hits = @()
foreach ($target in $targets) {
	foreach ($pattern in $patterns) {
		$found = Get-ChildItem -Path $target -Recurse -Filter *.h |
			Select-String -Pattern $pattern -SimpleMatch
		foreach ($match in $found) {
			$hits += "{0}:{1}: {2}" -f $match.Path, $match.LineNumber, $match.Line.Trim()
		}
	}
}

# 指令集必须恰好是 13 条首领指令（不含任何调试/天道入口）。
$commands = Get-Content 'core/include/sim/commands.h' -Raw
$commandCount = ([regex]::Matches($commands, 'struct \w+Cmd \{')).Count
$expectedCommands = 13

if ($hits.Count -gt 0) {
	Write-Host '[FAIL] A9: forbidden inspiration/heaven-authority entry points found:' -ForegroundColor Red
	$hits | ForEach-Object { Write-Host "  $_" }
	exit 1
}
if ($commandCount -ne $expectedCommands) {
	Write-Host ("[FAIL] A9: command set has {0} structs, expected {1}" -f $commandCount, $expectedCommands) -ForegroundColor Red
	exit 1
}

Write-Host ("[PASS] A9: no inspiration entry point; command set = {0} leader commands" -f $commandCount)
exit 0
