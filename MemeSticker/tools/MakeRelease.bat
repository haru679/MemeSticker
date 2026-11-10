@echo off
rem Make the zip to hand out (from the Release build). See MakeRelease.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0MakeRelease.ps1" -Config Release
pause
