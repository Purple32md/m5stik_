@echo off
rem purple - M5StickC Plus2 firmware installer v1.5
rem Plug the stick in via USB and double-click this file.
title purple v1.5 - M5StickC Plus2 installer
chcp 65001 >nul
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0installer\install.ps1" %*
echo.
pause
