@echo off
rem Run from BUSNT\TESTS\SCSI in the VC5 x86 command prompt.
if not exist NT08G2_BOUNDS_TEST.C goto wrong
if exist NT08G2_BOUNDS_TEST.EXE del NT08G2_BOUNDS_TEST.EXE
if exist NT08G2_BOUNDS_TEST.EXE goto fail
cl /nologo /TC /W3 /O2 /MT NT08G2_BOUNDS_TEST.C /FeNT08G2_BOUNDS_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
if not exist NT08G2_BOUNDS_TEST.EXE goto fail
NT08G2_BOUNDS_TEST.EXE
if errorlevel 1 goto fail
goto end
:fail
echo NT08G2 BOUNDS FAIL
goto end
:wrong
echo Run from BUSNT\TESTS\SCSI with VC5 available.
:end
