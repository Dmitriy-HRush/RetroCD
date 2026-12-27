@echo off
rem Run from BUSNT\TESTS\FORMATS with VC5 x86. No driver installation.
setlocal
if not exist NT06_MDX_SUB_TEST.C goto wrong
if not exist ..\..\NTLOGS\nul md ..\..\NTLOGS
set RCD_LOG=..\..\NTLOGS\NT06G5_MDX.TXT
echo NT06g.5 shared MDX physical group regression > "%RCD_LOG%"
if not exist "%RCD_LOG%" goto wrong
if exist NT06_MDX_SUB_TEST.EXE del NT06_MDX_SUB_TEST.EXE
if exist NT06_MDX_SUB_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT NT06_MDX_SUB_TEST.C /FeNT06_MDX_SUB_TEST.EXE /link /subsystem:console,4.0 >> "%RCD_LOG%" 2>&1
if errorlevel 1 goto fail
NT06_MDX_SUB_TEST.EXE >> "%RCD_LOG%" 2>&1
if errorlevel 1 goto fail
del NT06_MDX_SUB_TEST.EXE
if exist NT06_MDX_SUB_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT /DMDX_TEST_FAST NT06_MDX_SUB_TEST.C /FeNT06_MDX_SUB_TEST.EXE /link /subsystem:console,4.0 >> "%RCD_LOG%" 2>&1
if errorlevel 1 goto fail
NT06_MDX_SUB_TEST.EXE >> "%RCD_LOG%" 2>&1
if errorlevel 1 goto fail
echo NT06G5 ALL TESTS PASS >> "%RCD_LOG%"
type "%RCD_LOG%"
endlocal
goto end
:fail
echo NT06G5 FAIL >> "%RCD_LOG%"
type "%RCD_LOG%"
endlocal
goto end
:wrong
echo Run from BUSNT\TESTS\FORMATS with VC5 available.
endlocal
goto end
:end
