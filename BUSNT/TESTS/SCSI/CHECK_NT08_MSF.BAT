@echo off
rem VC5 x86 command prompt in BUSNT\TESTS\SCSI
if not exist NT08_MSF_TEST.C goto fail
if exist NT08_MSF_TEST.EXE del NT08_MSF_TEST.EXE
if exist NT08_MSF_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT NT08_MSF_TEST.C /FeNT08_MSF_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
if not exist NT08_MSF_TEST.EXE goto fail
NT08_MSF_TEST.EXE
if errorlevel 1 goto fail
echo NT08 MSF CHECK PASS
goto end
:fail
echo NT08 MSF CHECK FAIL
:end
