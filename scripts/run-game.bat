@echo off
setlocal
cd /d "%~dp0\.."

if not exist "game\bin\libdahuang.windows.template_debug.x86_64.dll" (
	echo [INFO] GDExtension DLL not found, building first...
	call scripts\build-all.bat
	if errorlevel 1 exit /b 1
)

if not exist "game\.godot\extension_list.cfg" (
	echo [INFO] Importing Godot project to register GDExtension...
	.\godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game --import --quit
	if errorlevel 1 exit /b 1
)

echo === Launching DaHuang TianDao ===
start "" ".\godot\Godot_v4.7.2-stable_win64.exe" --path game
exit /b 0
