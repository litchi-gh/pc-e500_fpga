@echo off
rem Build a bitstream with Gowin gw_sh (synthesis + place and route + bitstream).
rem   usage: scripts\build.cmd [tcl name]   default: pce500_hw
rem   output: build\impl\pnr\<name>.fs
rem NOTE: keep this file ASCII only. cmd.exe reads it as CP932.
setlocal
set GW_SH=C:\Gowin\Gowin_V1.9.11.03_Education_x64\IDE\bin\gw_sh.exe
set ROOT=%~dp0..
set NAME=%~1
if "%NAME%"=="" set NAME=pce500_hw
if not exist "%ROOT%\scripts\%NAME%.tcl" (echo not found: scripts\%NAME%.tcl & exit /b 1)
if not exist "%ROOT%\build" mkdir "%ROOT%\build"
rem The RISC-V firmware image (fw\fw_ram_b0..b3.hex, made by "make" in fw\) is read
rem with $readmemh and a relative path, so it must sit next to where gw_sh runs.
if exist "%ROOT%\fw\fw_ram_b0.hex" copy /y "%ROOT%\fw\fw_ram_b?.hex" "%ROOT%\build\" >nul
pushd "%ROOT%\build"
"%GW_SH%" "%ROOT%\scripts\%NAME%.tcl"
set RC=%ERRORLEVEL%
popd
endlocal & exit /b %RC%
