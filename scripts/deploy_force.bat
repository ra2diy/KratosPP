@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0deploy_force.ps1"
exit /b %ERRORLEVEL%
