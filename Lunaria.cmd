@echo off
where py >nul 2>nul
if errorlevel 1 (
  python "%~dp0iniciar.py"
) else (
  py -3 "%~dp0iniciar.py"
)
if errorlevel 1 pause
