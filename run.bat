@echo off
rem Windows launcher. Set PYTHON to choose the interpreter; else the py launcher, else python.
cd /d "%~dp0"
if defined PYTHON "%PYTHON%" main.py %* & exit /b
where py >nul 2>nul
if not errorlevel 1 py -3 main.py %* & exit /b
python main.py %*
