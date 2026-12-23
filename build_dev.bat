@echo off
call "%~dp0cmake\build_profile.bat" Debug build ON dev
exit /b %errorlevel%
