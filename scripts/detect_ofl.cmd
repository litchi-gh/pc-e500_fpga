@echo off
rem Detect the FPGA with openFPGALoader. Requires WinUSB on interface 0.
rem NOTE: keep this file ASCII only. cmd.exe reads it as CP932.
"C:\msys64\ucrt64\bin\openFPGALoader.exe" -c ft2232 --detect
