@echo off
cd /d "%~dp0"
sro_ext_cert.exe --validate %*
set "certExitCode=%errorlevel%"
pause
exit /b %certExitCode%
