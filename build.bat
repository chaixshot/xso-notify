@echo off
setlocal enabledelayedexpansion

cd /d "%~dp0"

echo ============================================
echo   XS Notify - Native C++ Release Build
echo ============================================
echo.

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VS_PATH="

if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        set "VS_PATH=%%i"
    )
    if not defined VS_PATH (
        for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -property installationPath`) do (
            set "VS_PATH=%%i"
        )
    )
)

if not defined VS_PATH (
    echo [ERROR] Visual Studio with C++ build tools was not found.
    echo Please install Visual Studio 2022/2026 or Build Tools with the
    echo "Desktop development with C++" workload and Windows 10/11 SDK.
    goto :fail
)

set "VCVARS=%VS_PATH%\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    echo [ERROR] Could not find vcvars64.bat at:
    echo   "%VCVARS%"
    echo Ensure the MSVC x64/x86 build tools component is installed.
    goto :fail
)

echo [1/3] Initializing MSVC x64 environment...
call "%VCVARS%"
if errorlevel 1 (
    echo [ERROR] Failed to initialize Visual Studio environment.
    goto :fail
)

set "CMAKE_EXE="
if exist "%VS_PATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" (
    set "CMAKE_EXE=%VS_PATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
)
if not defined CMAKE_EXE (
    for /f "delims=" %%i in ('where cmake.exe 2^>nul') do (
        if not defined CMAKE_EXE set "CMAKE_EXE=%%i"
    )
)
if not defined CMAKE_EXE (
    echo [ERROR] cmake.exe not found in Visual Studio installation or PATH.
    goto :fail
)

set "NINJA_EXE="
if exist "%VS_PATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe" (
    set "NINJA_EXE=%VS_PATH%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
)
if not defined NINJA_EXE (
    for /f "delims=" %%i in ('where ninja.exe 2^>nul') do (
        if not defined NINJA_EXE set "NINJA_EXE=%%i"
    )
)

set "BUILD_DIR=%~dp0build\release"
set "OUT_DIR=%BUILD_DIR%"

echo.
echo [2/3] Configuring CMake Release build...
if defined NINJA_EXE (
    "%CMAKE_EXE%" -S "%~dp0." -B "%BUILD_DIR%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl.exe "-DCMAKE_MAKE_PROGRAM=%NINJA_EXE%"
    if errorlevel 1 goto :fail
) else (
    echo [INFO] Ninja not found; falling back to Visual Studio MSBuild generator.
    "%CMAKE_EXE%" -S "%~dp0." -B "%BUILD_DIR%"
    if errorlevel 1 goto :fail
    set "OUT_DIR=%BUILD_DIR%\Release"
)

echo.
echo [3/3] Building xso-notify (Release)...
"%CMAKE_EXE%" --build "%BUILD_DIR%" --config Release --parallel
if errorlevel 1 goto :fail

echo.
echo ============================================
echo   Build succeeded!
echo   Output: "%OUT_DIR%\xso-notify.exe"
echo ============================================

if /i "%~1" neq "--no-pause" (
    echo %cmdcmdline% | find /i """%~f0""" >nul 2>&1
    if not errorlevel 1 pause
)
exit /b 0

:fail
echo.
echo [FAILED] Build did not complete. See errors above.
if /i "%~1" neq "--no-pause" (
    echo %cmdcmdline% | find /i """%~f0""" >nul 2>&1
    if not errorlevel 1 pause
)
exit /b 1
