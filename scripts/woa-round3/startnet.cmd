@echo off
title WoA Round 3 Command Prompt
echo HG680KD Round 3 WinPE on %SystemDrive%
ver
start "" /b "%ComSpec%" /d /c "%SystemRoot%\System32\WoaInit.cmd"
start "" /d "%SystemDrive%\Program Files\WoA Desktop" "%SystemDrive%\Program Files\WoA Desktop\WoaDesktop.exe" --wait-usb
