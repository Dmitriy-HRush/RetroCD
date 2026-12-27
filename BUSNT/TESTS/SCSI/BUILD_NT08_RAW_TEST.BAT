@echo off
rem Run from BUSNT\TESTS\SCSI in the VC5 x86 command prompt.
if not exist NT08_RAW_TEST.C goto wrong
if exist NT08_RAW_TEST.EXE del NT08_RAW_TEST.EXE
if exist NT08_RAW_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT NT08_RAW_TEST.C /FeNT08_RAW_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
if not exist NT08_RAW_TEST.EXE goto fail
echo NT08 RAW TEST BUILD PASS
echo Copy NT08_RAW_TEST.EXE to the NT4 test machine.
goto end
:fail
if exist NT08_RAW_TEST.EXE del NT08_RAW_TEST.EXE
echo NT08 RAW TEST BUILD FAIL
goto end
:wrong
echo Run from BUSNT\TESTS\SCSI in the VC5 x86 command prompt.
:end
