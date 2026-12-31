@echo off
chcp 65001 >nul
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\Install.ps1" -SourceDirectory "%~dp0."
pause
