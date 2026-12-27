@echo off
rem VC5 x86 command prompt in BUSNT\TESTS\SCSI
if exist NT08_READ_RESULT_TEST.EXE del NT08_READ_RESULT_TEST.EXE
if exist NT08_READ_RESULT_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT /TC NT08_READ_RESULT_TEST.C /FeNT08_READ_RESULT_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
NT08_READ_RESULT_TEST.EXE
if errorlevel 1 goto fail
echo NT08 READ RESULT CHECK PASS
goto end
:fail
echo NT08 READ RESULT CHECK FAIL
:end
