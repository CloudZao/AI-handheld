@echo off
rem SPDX-License-Identifier: Apache-2.0
rem Modified for the D126 handheld by the AI-handheld project, 2026-12-30.
rem
rem Copyright (C) 2023-2024 ArtInChip Technology Co., Ltd

if "%CD%"=="C:\Windows\system32" (
    echo Current user is administrator, need change path to Luban-Lite ...
    cd /d %~dp0
)

rem The bundled scons.bat checks OS to select its own Python interpreter.
if not defined OS set "OS=Windows_NT"
rem SCons also needs the host architecture in terminals with a filtered environment.
if not defined PROCESSOR_ARCHITECTURE for /f "tokens=3" %%A in ('reg.exe query "HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Environment" /v PROCESSOR_ARCHITECTURE') do set "PROCESSOR_ARCHITECTURE=%%A"
set PYTHONIOENCODING=UTF-8
set SDK_PRJ_TOP_DIR=%cd%
if not defined AIC_UPGCMD if exist "%SDK_PRJ_TOP_DIR%\output\host-tools\AiBurn-2.1.1\app\upgcmd.exe" set "AIC_UPGCMD=%SDK_PRJ_TOP_DIR%\output\host-tools\AiBurn-2.1.1\app\upgcmd.exe"
if not defined AIC_UPGCMD if exist "%SDK_PRJ_TOP_DIR%\output\host-tools\win32\upgcmd.exe" set "AIC_UPGCMD=%SDK_PRJ_TOP_DIR%\output\host-tools\win32\upgcmd.exe"
set "PATH=%SDK_PRJ_TOP_DIR%\toolchain\bin;%SDK_PRJ_TOP_DIR%\tools\env\tools\bin;%PATH%"
rem Select the scons launcher by SDK major version (this win_cmd.bat lives in the
rem shared tools repo used by both 1.0 and 2.0):
rem   2.0 (RT-Thread 5.x) -> Python38\Scripts (scons 4.11 + kconfiglib/guiconfig)
rem   1.0 (RT-Thread 4.1) -> Python27\Scripts (legacy scons 3.1.2)
set SCONS_SCRIPTS=%SDK_PRJ_TOP_DIR%\tools\env\tools\Python27\Scripts
findstr /C:"LUBAN_LITE_2_0" "%SDK_PRJ_TOP_DIR%\kernel\rt-thread\Kconfig" >nul 2>&1
if not errorlevel 1 set SCONS_SCRIPTS=%SDK_PRJ_TOP_DIR%\tools\env\tools\Python38\Scripts
set PATH=%SCONS_SCRIPTS%;%PATH%
set PATH=%SDK_PRJ_TOP_DIR%\tools\env\tools\Python38;%PATH%
set PATH=%SDK_PRJ_TOP_DIR%\tools\scripts\onestep;%PATH%

set ENV_ROOT=%SDK_PRJ_TOP_DIR%\tools\env
set PKGS_ROOT=%ENV_ROOT%\packages
set RTT_ROOT=%SDK_PRJ_TOP_DIR%\kernel\rt-thread

rem OneStep command
doskey list=scons --list-noboot -C %SDK_PRJ_TOP_DIR%
doskey bm=boot_menuconfig
doskey km=app_menuconfig
doskey m=make_boot_and_app
doskey mb=make_boot_and_app
:: make uboot
doskey mu=make_boot
:: make spl
doskey ms=make_boot
doskey ma=make_app
doskey c=clean_boot_and_app
doskey mc=make_boot_and_app clean
doskey i=scons --info -C %SDK_PRJ_TOP_DIR%
doskey aicupg=scons --aicupg -C %SDK_PRJ_TOP_DIR%
doskey croot=cd /d %SDK_PRJ_TOP_DIR%
doskey cr=cd /d %SDK_PRJ_TOP_DIR%
doskey cb=cbuild
doskey co=cout
doskey ct=ctarget
doskey update=sdk_update

chcp 65001 > nul
rem Cursor tasks and cmd /K already have a shell. Do not start a nested cmd.
if /i "%~1"=="--env-only" exit /b 0

if NOT "%3" == "" (
	cmd.exe /K "%2 %3"
	exit /b %errorlevel%
)
if NOT "%2" == "" (
	cmd.exe /K "%2"
	exit /b %errorlevel%
)

echo Luban-Lite command for Windows
echo.
echo      _         _   ___        ___ _     _
echo     / \   _ __^| ^|_^|_ _^|_ __  / __^| ^|__ (_)_ __
echo    / _ \ ^| '__^| __^|^| ^|^| '_ \^| ^|  ^| '_ \^| ^| '_ \
echo   / ___ \^| ^|  ^| ^|_ ^| ^|^| ^| ^| ^| ^|__^| ^| ^| ^| ^| ^|_) ^|
echo  /_/   \_\_^|   \__^|___^|_^| ^|_^|\___^|_^| ^|_^|_^| .__/
echo                                          ^|_^|
echo.

cmd.exe
