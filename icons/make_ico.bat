@echo off
python "%~dp0createico.py"
if errorlevel 1 exit /b 1
pause
