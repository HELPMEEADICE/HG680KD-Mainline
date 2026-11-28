@echo off
setlocal
wpeinit -unattend:"%SystemRoot%\System32\WoaUnattend.xml"
set "WPEINIT_STATUS=%errorlevel%"
echo wpeinit exit code %WPEINIT_STATUS%
call "%SystemRoot%\System32\W2PROBE.CMD"
echo Full probe log in %SystemDrive%\W2-PROBE.LOG
