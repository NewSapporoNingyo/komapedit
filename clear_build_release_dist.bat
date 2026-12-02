@echo off
setlocal
cd /d "%~dp0"
if errorlevel 1 exit /b 1

set "TARGET=%CD%\build_release"

if not exist "%TARGET%\" (
    echo build_release directory was not found: %TARGET%
    exit /b 1
)

for %%F in (settings.ini history.ini imgui.ini) do (
    if exist "%TARGET%\%%F" (
        echo Unsupported obsolete settings file: %TARGET%\%%F
        echo Remove it manually and use the canonical settings layout.
        exit /b 1
    )
)
for %%F in ("%TARGET%\*.dll") do (
    if exist "%%~fF" (
        echo Unsupported obsolete root-level DLL: %%~fF
        echo Remove it manually and use the canonical bin layout.
        exit /b 1
    )
)

for %%F in (komapedit.exe kme-cli.exe) do (
    if not exist "%TARGET%\%%F" (
        echo %%F was not found: %TARGET%\%%F
        exit /b 1
    )
)
if not exist "%TARGET%\bin\maploader.dll" (
    echo maploader.dll was not found: %TARGET%\bin\maploader.dll
    exit /b 1
)
if not exist "%TARGET%\bin\model_loader.dll" (
    echo model_loader.dll was not found: %TARGET%\bin\model_loader.dll
    exit /b 1
)
if not exist "%TARGET%\settings\" (
    mkdir "%TARGET%\settings"
    if errorlevel 1 (
        echo Failed to create settings directory: "%TARGET%\settings"
        exit /b 1
    )
)

for %%F in (LICENSE NOTICE THIRD_PARTY_NOTICES.md) do (
    if exist "%%F" (
        copy /y "%%F" "%TARGET%\%%F" >nul
        if errorlevel 1 (
            echo Failed to copy "%%F" to "%TARGET%\%%F"
            exit /b 1
        )
    )
)

for /f "delims=" %%F in ('dir /b /a-d "%TARGET%" 2^>nul') do (
    set "KEEP="
    if /I "%%F"=="komapedit.exe" set "KEEP=1"
    if /I "%%F"=="kme-cli.exe" set "KEEP=1"
    if /I "%%F"=="LICENSE" set "KEEP=1"
    if /I "%%F"=="NOTICE" set "KEEP=1"
    if /I "%%F"=="THIRD_PARTY_NOTICES.md" set "KEEP=1"
    if not defined KEEP (
        del /f /q "%TARGET%\%%F"
        if exist "%TARGET%\%%F" (
            echo Failed to remove "%TARGET%\%%F"
            exit /b 1
        )
    )
)

for /f "delims=" %%F in ('dir /b /a-d "%TARGET%\bin" 2^>nul') do (
    if /I not "%%~xF"==".dll" (
        del /f /q "%TARGET%\bin\%%F"
        if exist "%TARGET%\bin\%%F" (
            echo Failed to remove "%TARGET%\bin\%%F"
            exit /b 1
        )
    )
)

for /f "delims=" %%D in ('dir /b /ad "%TARGET%\bin" 2^>nul') do (
    rmdir /s /q "%TARGET%\bin\%%D"
    if exist "%TARGET%\bin\%%D\" (
        echo Failed to remove "%TARGET%\bin\%%D"
        exit /b 1
    )
)

for /f "delims=" %%D in ('dir /b /ad "%TARGET%" 2^>nul') do (
    set "KEEP="
    if /I "%%D"=="bin" set "KEEP=1"
    if /I "%%D"=="settings" set "KEEP=1"
    if not defined KEEP (
        rmdir /s /q "%TARGET%\%%D"
        if exist "%TARGET%\%%D" (
            echo Failed to remove "%TARGET%\%%D"
            exit /b 1
        )
    )
)

echo build_release cleaned for distribution.
echo Kept: komapedit.exe, kme-cli.exe, bin\*.dll, settings, LICENSE, NOTICE, THIRD_PARTY_NOTICES.md

pause
