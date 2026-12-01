#!/usr/bin/env python3
"""Собирает install.bat из tools/install_source.ps1.

install.bat целиком ASCII: код PowerShell лежит внутри в base64 (UTF-8), без chcp.
Так cmd не ломается ни от кириллицы, ни от переводов строк LF при скачивании с GitHub.
Запуск из корня репозитория:  python3 tools/build_installer.py
"""
import base64, pathlib, textwrap

root = pathlib.Path(__file__).resolve().parent.parent
ps = (root / 'tools' / 'install_source.ps1').read_text(encoding='utf-8')
b64 = base64.b64encode(ps.encode('utf-8')).decode('ascii')

head = r'''@echo off
rem ============================================================
rem  purple - M5StickC Plus2: install latest firmware from GitHub
rem  1. Plug the stick in via USB-C and turn it on
rem  2. Double-click this file (works from any folder)
rem  Source of the PowerShell part: tools/install_source.ps1
rem ============================================================
title purple - M5StickC Plus2 installer
set "M5_SELF=%~f0"
powershell -NoProfile -ExecutionPolicy Bypass -Command "$t=[IO.File]::ReadAllText($env:M5_SELF); $b=($t.Substring($t.IndexOf('::B64'+'START')+10) -replace '[^A-Za-z0-9+/=]',''); Invoke-Expression ([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($b)))"
echo.
pause
exit /b
::B64START
'''
body = '\n'.join(textwrap.wrap(b64, 76))
out = (head + body + '\n').replace('\n', '\r\n')
assert out.isascii()
(root / 'install.bat').write_bytes(out.encode('ascii'))
print('install.bat:', len(out), 'байт')
