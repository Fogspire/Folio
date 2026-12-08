@echo off
rem Builds the GitHub release files: Folio with prebuilt Win64 binaries, and Folio Studio. Needs Git for Windows.
setlocal
set "BASH="
set "RESULT=1"
for /f "delims=" %%G in ('where git 2^>nul') do if not defined BASH if exist "%%~dpG..\bin\bash.exe" set "BASH=%%~dpG..\bin\bash.exe"
if not defined BASH if exist "%ProgramFiles%\Git\bin\bash.exe" set "BASH=%ProgramFiles%\Git\bin\bash.exe"
if not defined BASH (
	echo Git for Windows is not installed: https://git-scm.com/download/win
	goto done
)
"%BASH%" "%~dp0scripts/release.sh" %*
set "RESULT=%ERRORLEVEL%"
:done
pause
exit /b %RESULT%
