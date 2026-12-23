@echo off
setlocal EnableExtensions DisableDelayedExpansion

rem Set this to the local vcpkg directory that contains vcpkg.exe.
set "VCPKG_ROOT="

if not defined VCPKG_ROOT (
    echo Set VCPKG_ROOT in get_3rd_party_packages.bat. 1>&2
    exit /b 1
)
if not exist "%VCPKG_ROOT%\vcpkg.exe" (
    echo Missing vcpkg.exe under "%VCPKG_ROOT%". Set VCPKG_ROOT in get_3rd_party_packages.bat. 1>&2
    exit /b 1
)

if not defined VCPKG_DEFAULT_TRIPLET set "VCPKG_DEFAULT_TRIPLET=x64-mingw-dynamic"
set "DIRECTXTK_TRIPLET="
if /i "%VCPKG_DEFAULT_TRIPLET:~0,11%"=="x64-windows" set "DIRECTXTK_TRIPLET=x64-windows-static-md"
if /i "%VCPKG_DEFAULT_TRIPLET:~0,10%"=="x64-mingw-" (
    set "DIRECTXTK_TRIPLET=x64-mingw-static"
    if not defined VCPKG_DEFAULT_HOST_TRIPLET set "VCPKG_DEFAULT_HOST_TRIPLET=x64-mingw-dynamic"
)
if not defined DIRECTXTK_TRIPLET (
    echo Set VCPKG_DEFAULT_TRIPLET to an x64 MinGW or MSVC triplet. 1>&2
    exit /b 1
)

rem DirectXTK for MinGW compiles its built-in shaders with fxc.exe from the Windows SDK.
if /i "%DIRECTXTK_TRIPLET:~0,10%"=="x64-mingw-" (
    where fxc >nul 2>nul
    if errorlevel 1 (
        for /f "delims=" %%D in ('dir /b /ad /on "%ProgramFiles(x86)%\Windows Kits\10\bin" 2^>nul') do (
            if exist "%ProgramFiles(x86)%\Windows Kits\10\bin\%%D\x64\fxc.exe" set "PATH=%ProgramFiles(x86)%\Windows Kits\10\bin\%%D\x64;%PATH%"
        )
    )
    where fxc >nul 2>nul
    if errorlevel 1 (
        echo Building DirectXTK for MinGW requires fxc.exe from the Windows SDK ^(https://aka.ms/windowssdk^). 1>&2
        exit /b 1
    )
)

set "THIRD_PARTY_DIR=%~dp0third_party"
if not exist "%THIRD_PARTY_DIR%\" (
    mkdir "%THIRD_PARTY_DIR%" || goto :finish
)
if exist "%THIRD_PARTY_DIR%\imgui\imgui.cpp" (
    echo Dear ImGui source already exists.
) else (
    git clone --branch docking https://github.com/ocornut/imgui.git "%THIRD_PARTY_DIR%\imgui" || goto :finish
)
if exist "%THIRD_PARTY_DIR%\implot\implot.cpp" (
    echo ImPlot source already exists.
) else (
    git clone https://github.com/epezent/implot.git "%THIRD_PARTY_DIR%\implot" || goto :finish
)

"%VCPKG_ROOT%\vcpkg.exe" install --classic "assimp:%VCPKG_DEFAULT_TRIPLET%" "cli11:%VCPKG_DEFAULT_TRIPLET%" "directxtk:%DIRECTXTK_TRIPLET%" "--overlay-triplets=%~dp0cmake\vcpkg-triplets"

:finish
exit /b %errorlevel%
