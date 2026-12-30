@echo off
chcp 65001 >nul
setlocal
pushd "%~dp0d126-hubLua" || exit /b 1
cmd /d /c "call win_cmd.bat --env-only && call scons --apply-def=d12p_d126-demo124-nor_baremetal_bootloader_defconfig && call scons -j 12" >boot-build.log 2>&1
if errorlevel 1 (
 type boot-build.log
 popd
 exit /b 1
)
popd
