@echo off
rem SPDX-License-Identifier: GPL-2.0-or-later
chcp 65001 >nul
set PYTHONIOENCODING=utf-8
where py >nul 2>nul
if errorlevel 1 (python "%~dp0montar.py" %*) else (py -3 "%~dp0montar.py" %*)
pause
