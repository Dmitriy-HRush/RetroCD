@echo off
rem VC5 x86 command prompt in BUSNT\TESTS\SCSI
if exist NT08_RAW_MAP_TEST.EXE del NT08_RAW_MAP_TEST.EXE
cl /nologo /W3 /O2 /MT NT08_RAW_MAP_TEST.C /FeNT08_RAW_MAP_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
if not exist NT08_RAW_MAP_TEST.EXE goto fail
NT08_RAW_MAP_TEST.EXE
if errorlevel 1 goto fail
echo NT08 RAW MAP CHECK PASS
goto end
:fail
echo NT08 RAW MAP CHECK FAIL
:end
