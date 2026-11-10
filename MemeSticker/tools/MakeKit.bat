@echo off
rem Make the plugin author kit (from the Release build). See MakeRelease.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0MakeRelease.ps1" -Config Release -Kit
pause
