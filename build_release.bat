@echo off
call "%~dp0cmake\build_profile.bat" Release build_release OFF release
exit /b %errorlevel%
