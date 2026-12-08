@echo off
rem Make the dev zip: base and own plugins as dev builds (from the DevRelease build). See MakeRelease.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0MakeRelease.ps1" -Config DevRelease
pause
