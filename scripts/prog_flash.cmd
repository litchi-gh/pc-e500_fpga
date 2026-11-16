@echo off
rem Write a bitstream into the board's SPI flash with openFPGALoader.
rem   usage: scripts\prog_flash.cmd [fs file]   default: build\impl\pnr\pce500_hw.fs
rem
rem Unlike prog_ofl.cmd (which loads SRAM and is lost at power off), this
rem keeps the design in flash so the board starts up on its own.
rem Writing takes about a minute and the board reboots when it finishes.
rem NOTE: keep this file ASCII only. cmd.exe reads it as CP932.
setlocal
set OFL=C:\msys64\ucrt64\bin\openFPGALoader.exe
set FS=%~1
if "%FS%"=="" set FS=%~dp0..\build\impl\pnr\pce500_hw.fs
if not exist "%FS%" (echo not found: %FS% & exit /b 1)
echo Writing "%FS%" to flash. This takes about a minute.
"%OFL%" -c ft2232 -f --verify "%FS%"
set RC=%ERRORLEVEL%
endlocal & exit /b %RC%
