@echo off
rem VC5 x86 command prompt in BUSNT\TESTS\SCSI
if not exist NT08_MODE_TEST.C goto fail
if exist NT08_MODE_TEST.EXE del NT08_MODE_TEST.EXE
if exist NT08_MODE_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT NT08_MODE_TEST.C /FeNT08_MODE_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
NT08_MODE_TEST.EXE
if errorlevel 1 goto fail
goto end
:fail
echo NT08 MODE SELECT CHECK FAIL
:end
