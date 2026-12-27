@echo off
rem Run from BUSNT\TESTS\FORMATS in VC5 x86 console. No driver installation.
setlocal
if not exist NT06_NRG_TEST.C goto wrong
if not exist "..\..\NTLOGS\nul" md "..\..\NTLOGS"
set RCD_LOG=..\..\NTLOGS\NT06F_NRG.TXT
echo NT06f NRG map and shared audio source check > "%RCD_LOG%"
if not exist "%RCD_LOG%" goto wrong
if exist NT06_NRG_TEST.EXE del NT06_NRG_TEST.EXE
if exist NT06_NRG_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT NT06_NRG_TEST.C /FeNT06_NRG_TEST.EXE /link /subsystem:console,4.0 >> "%RCD_LOG%" 2>&1
if errorlevel 1 goto fail
if not exist NT06_NRG_TEST.EXE goto fail
NT06_NRG_TEST.EXE >> "%RCD_LOG%" 2>&1
if errorlevel 1 goto fail
type "%RCD_LOG%"
echo NT06F PASS
endlocal
goto end
:fail
echo NT06F FAIL >> "%RCD_LOG%"
type "%RCD_LOG%"
endlocal
goto end
:wrong
echo Run from BUSNT\TESTS\FORMATS with VC5 available.
endlocal
goto end
:end
