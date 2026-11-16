@echo off
rem Program the Tang Nano 20K SRAM with openFPGALoader (libusb/WinUSB path).
rem   usage: scripts\prog_ofl.cmd [fs file]   default: build\impl\pnr\pce500_hw.fs
rem
rem Requires interface 0 of the FT2232 to be bound to WinUSB (use tools\zadig-2.9.exe).
rem openFPGALoader comes from MSYS2 (pacman -S mingw-w64-ucrt-x86_64-openFPGALoader).
rem The cable is given explicitly; this worked even with the old v0.10.0, which had
rem no "tangnano20k" board alias.
rem Writing SRAM is the default; -f would write the SPI flash instead.
rem NOTE: keep this file ASCII only. cmd.exe reads it as CP932.
setlocal
set OFL=C:\msys64\ucrt64\bin\openFPGALoader.exe
set FS=%~1
if "%FS%"=="" set FS=%~dp0..\build\impl\pnr\pce500_hw.fs
if not exist "%FS%" (echo not found: %FS% & exit /b 1)
"%OFL%" -c ft2232 "%FS%"
