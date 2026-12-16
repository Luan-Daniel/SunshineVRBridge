@echo off
rem Double-click to install or update sunshineVRbridge (asks for administrator rights).
rem setup.cmd -Check      report what is installed
rem setup.cmd -Uninstall  remove it
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\setup.ps1" %*
if errorlevel 1 pause
