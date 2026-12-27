@echo off
rem Run from BUSNT\TESTS\FORMATS in VC5 x86 console. No driver installation.
setlocal
if not exist NT06_MDX_TEST.C goto wrong
if not exist "..\..\NTLOGS\nul" md "..\..\NTLOGS"
set RCD_LOG=..\..\NTLOGS\NT06G_MDX.TXT
echo NT06g single-track MDX core check > "%RCD_LOG%"
if not exist "%RCD_LOG%" goto wrong
if exist NT06_MDX_TEST.EXE del NT06_MDX_TEST.EXE
if exist NT06_MDX_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT NT06_MDX_TEST.C /FeNT06_MDX_TEST.EXE /link /subsystem:console,4.0 >> "%RCD_LOG%" 2>&1
if errorlevel 1 goto fail
if not exist NT06_MDX_TEST.EXE goto fail
NT06_MDX_TEST.EXE >> "%RCD_LOG%" 2>&1
if errorlevel 1 goto fail
type "%RCD_LOG%"
echo NT06G PASS
endlocal
goto end
:fail
echo NT06G FAIL >> "%RCD_LOG%"
type "%RCD_LOG%"
endlocal
goto end
:wrong
echo Run from BUSNT\TESTS\FORMATS with VC5 available.
endlocal
goto end
:end
