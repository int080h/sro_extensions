@echo off
cd /d "%~dp0"
sro_ext_cert.exe %*
set "certExitCode=%errorlevel%"
if not "%certExitCode%"=="0" pause
exit /b %certExitCode%
