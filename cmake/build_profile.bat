@echo off
setlocal EnableDelayedExpansion
cd /d "%~dp0.."
if errorlevel 1 exit /b 1
set "PROFILE=%~1"
set "OUT=%~2"
set "WITH_TESTS=%~3"
set "LABEL=%~4"

for %%F in (settings.ini history.ini imgui.ini) do (
    if exist "%OUT%\%%F" (
        echo Unsupported obsolete settings file: %OUT%\%%F
        echo Remove it manually and use the canonical %OUT%\settings layout.
        exit /b 1
    )
)
for %%F in ("%OUT%\*.dll") do (
    if exist "%%~fF" (
        echo Unsupported obsolete root-level DLL: %%~fF
        echo Remove it manually and use the canonical %OUT%\bin layout.
        exit /b 1
    )
)

set CMAKE_ARGS=-S . -B %OUT% -G Ninja -DCMAKE_BUILD_TYPE=%PROFILE% -DBUILD_TESTING=%WITH_TESTS%
if defined NINJA_EXE (
    set "CMAKE_ARGS=!CMAKE_ARGS! -DCMAKE_MAKE_PROGRAM="%NINJA_EXE%""
)
if defined VCPKG_ROOT (
    set "CMAKE_ARGS=!CMAKE_ARGS! -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake""
    if not defined VCPKG_DEFAULT_TRIPLET (
        set VCPKG_TARGET_TRIPLET_NAME=x64-mingw-dynamic
    ) else (
        set VCPKG_TARGET_TRIPLET_NAME=%VCPKG_DEFAULT_TRIPLET%
    )
    set "CMAKE_ARGS=!CMAKE_ARGS! -DVCPKG_TARGET_TRIPLET=!VCPKG_TARGET_TRIPLET_NAME! -DCMAKE_PREFIX_PATH="%VCPKG_ROOT%\installed\!VCPKG_TARGET_TRIPLET_NAME!""
)

cmake %CMAKE_ARGS%
if errorlevel 1 (
    echo cmake configure failed.
    exit /b 1
)

cmake --build %OUT% --config %PROFILE%
if errorlevel 1 (
    echo cmake build failed.
    exit /b 1
)

if not exist "%OUT%\bin\maploader.dll" (
    echo maploader.dll was not generated in %OUT%\bin.
    exit /b 1
)
if not exist "%OUT%\bin\model_loader.dll" (
    echo model_loader.dll was not generated in %OUT%\bin.
    exit /b 1
)
if "%WITH_TESTS%"=="ON" (
    for %%F in (
        "%OUT%\multilanguage_tests.exe"
        "%OUT%\bin\typed_snapshot_tests.exe"
        "%OUT%\canvas3d_camera_tests.exe"
        "%OUT%\route_value_sampling_tests.exe"
    ) do (
        if not exist "%%~fF" (
            echo Debug test executable was not generated: %%~fF
            exit /b 1
        )
    )
) else (
    for /r "%OUT%" %%F in (*_tests.exe) do (
        if exist "%%~fF" (
            echo Unexpected test executable in Release output: %%~fF
            echo Remove the stale test executable manually before packaging this build.
            exit /b 1
        )
    )
)

if not exist "%OUT%\settings\" (
    mkdir "%OUT%\settings"
    if errorlevel 1 (
        echo Failed to create settings directory: "%OUT%\settings"
        exit /b 1
    )
)

for %%F in (LICENSE NOTICE THIRD_PARTY_NOTICES.md) do (
    if exist "%%F" (
        copy /y "%%F" "%OUT%\%%F" >nul
        if errorlevel 1 (
            echo Failed to copy "%%F" to "%OUT%\%%F"
            exit /b 1
        )
    )
)

echo komapedit %LABEL% built: %cd%\%OUT%
echo Runtime DLLs: %cd%\%OUT%\bin
echo Settings: %cd%\%OUT%\settings

rem --- Build completion notification ---
powershell -NoProfile -NonInteractive -Command "$ErrorActionPreference = 'Stop'; New-BurntToastNotification -Text 'Build finished'" >nul 2>&1
if errorlevel 1 (
    msg %USERNAME% /time:10 "build finished" >nul 2>&1
)

pause
exit /b 0
