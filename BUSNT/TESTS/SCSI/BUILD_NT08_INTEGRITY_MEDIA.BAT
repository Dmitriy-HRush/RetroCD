@echo off
rem VC5 x86 command prompt in BUSNT\TESTS\SCSI
if not exist NT08_MAKE_INTEGRITY.C goto fail
if exist NT08_MAKE_INTEGRITY.EXE del NT08_MAKE_INTEGRITY.EXE
if exist NT08_MAKE_INTEGRITY.EXE goto fail
cl /nologo /W3 /O2 /MT /TC NT08_MAKE_INTEGRITY.C /FeNT08_MAKE_INTEGRITY.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
echo NT08 INTEGRITY GENERATOR BUILD PASS
echo Run NT08_MAKE_INTEGRITY.EXE in an empty directory.
goto end
:fail
echo NT08 INTEGRITY GENERATOR BUILD FAIL
:end
