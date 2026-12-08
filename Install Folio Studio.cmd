@echo off
rem Installs the prebuilt Folio Studio that matches this checkout, with desktop and Start menu shortcuts.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\install_studio.ps1"
set "RESULT=%ERRORLEVEL%"
pause
exit /b %RESULT%
