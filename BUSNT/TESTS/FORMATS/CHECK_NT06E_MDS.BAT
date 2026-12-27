@echo off
rem Run from BUSNT\TESTS\FORMATS in VC5 x86 console. No driver installation.
setlocal
if not exist NT06_MDS_TEST.C goto wrong
if not exist "..\..\NTLOGS\nul" md "..\..\NTLOGS"
set RCD_LOG=..\..\NTLOGS\NT06E_MDS.TXT
echo NT06e MDS map adapter check > "%RCD_LOG%"
if not exist "%RCD_LOG%" goto wrong
if exist NT06_MDS_TEST.EXE del NT06_MDS_TEST.EXE
if exist NT06_MDS_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT NT06_MDS_TEST.C /FeNT06_MDS_TEST.EXE /link /subsystem:console,4.0 >> "%RCD_LOG%" 2>&1
if errorlevel 1 goto fail
if not exist NT06_MDS_TEST.EXE goto fail
NT06_MDS_TEST.EXE >> "%RCD_LOG%" 2>&1
if errorlevel 1 goto fail
type "%RCD_LOG%"
echo NT06E PASS
endlocal
goto end
:fail
echo NT06E FAIL >> "%RCD_LOG%"
type "%RCD_LOG%"
endlocal
goto end
:wrong
echo Run from BUSNT\TESTS\FORMATS with VC5 available.
endlocal
goto end
:end
