@echo off
setlocal EnableExtensions EnableDelayedExpansion
chcp 65001 >nul

rem Boost 4.0 Core SDK CMD derleme sarmalayicisi (boost-build.cmd)
rem Kullanim: boost-build.cmd <exe|dll|bib|self-test|verify-d3d12|list-api|version> [girdi.bst] [-o cikti]

set "SCRIPT_DIR=%~dp0"
set "SDK_EXE=%SCRIPT_DIR%bibcompiler_sdk.exe"
if not exist "%SDK_EXE%" (
    set "SDK_EXE=%SCRIPT_DIR%..\sdk\build\Release\bibcompiler_sdk.exe"
)
if not exist "%SDK_EXE%" (
    set "SDK_EXE=%SCRIPT_DIR%..\sdk\build\bibcompiler_sdk.exe"
)
if not exist "%SDK_EXE%" (
    echo [HATA] bibcompiler_sdk.exe bulunamadi: "%SDK_EXE%"
    exit /b 1
)

if "%~1"=="" (
    "%SDK_EXE%" --help
    exit /b 1
)

set "ACTION=%~1"
shift

if /I "%ACTION%"=="exe" (
    if "%~1"=="" (
        echo [HATA] Girdi .bst dosyasi gerekli.
        exit /b 1
    )
    "%SDK_EXE%" --build-exe "%~1" %2 %3 %4 %5
    exit /b !ERRORLEVEL!
)

if /I "%ACTION%"=="dll" (
    if "%~1"=="" (
        echo [HATA] Girdi .bst dosyasi gerekli.
        exit /b 1
    )
    "%SDK_EXE%" --build-dll "%~1" %2 %3 %4 %5
    exit /b !ERRORLEVEL!
)

if /I "%ACTION%"=="bib" (
    if "%~1"=="" (
        echo [HATA] Girdi .bst dosyasi gerekli.
        exit /b 1
    )
    "%SDK_EXE%" --build-bib "%~1" %2 %3 %4 %5
    exit /b !ERRORLEVEL!
)

if /I "%ACTION%"=="self-test" (
    "%SDK_EXE%" --self-test
    exit /b !ERRORLEVEL!
)

if /I "%ACTION%"=="verify-d3d12" (
    "%SDK_EXE%" --verify-d3d12
    exit /b !ERRORLEVEL!
)

if /I "%ACTION%"=="list-api" (
    "%SDK_EXE%" --list-api
    exit /b !ERRORLEVEL!
)

if /I "%ACTION%"=="version" (
    "%SDK_EXE%" --version
    exit /b !ERRORLEVEL!
)

rem Bilinmeyen bayraklar dogrudan bibcompiler_sdk.exe'ye iletilir.
"%SDK_EXE%" "%ACTION%" %1 %2 %3 %4 %5 %6
exit /b !ERRORLEVEL!
