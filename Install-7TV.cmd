@echo off
setlocal
powershell.exe -NoLogo -NoProfile -File "%~dp0Install-7TV.ps1"
if errorlevel 1 echo Installation failed. Check the message above.
pause
