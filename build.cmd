@echo off
chcp 65001 >nul
setlocal
pushd "%~dp0d126-hubLua" || exit /b 1
python -B application\rt-thread\md345\tools\make_fonts.py
if errorlevel 1 (
 popd
 exit /b 1
)
python -B application\rt-thread\md345\tools\build_id.py
if errorlevel 1 (
 popd
 exit /b 1
)
cmd /d /c "call win_cmd.bat --env-only && call scons --apply-def=d12p_d126-demo124-nor_rt-thread_md345_defconfig && call scons -j 12" >hub-build.log 2>&1
if errorlevel 1 (
 type hub-build.log
 popd
 exit /b 1
)
popd
python -B "%~dp0发布固件.py"
