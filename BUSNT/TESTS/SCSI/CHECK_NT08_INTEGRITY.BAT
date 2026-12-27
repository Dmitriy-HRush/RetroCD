@echo off
rem VC5 x86 command prompt in BUSNT\TESTS\SCSI. No driver installation.
if not exist NT08_INTEGRITY_TEST.C goto fail
if exist NT08_INTEGRITY_TEST.EXE del NT08_INTEGRITY_TEST.EXE
if exist NT08_INTEGRITY_FAST.EXE del NT08_INTEGRITY_FAST.EXE
if exist NT08_INTEGRITY_TEST.EXE goto fail
if exist NT08_INTEGRITY_FAST.EXE goto fail
cl /nologo /W3 /O2 /MT /TC NT08_INTEGRITY_TEST.C /FeNT08_INTEGRITY_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
NT08_INTEGRITY_TEST.EXE
if errorlevel 1 goto fail
cl /nologo /W3 /O2 /MT /TC /DRCD_FAST_EDC_SLICE4 NT08_INTEGRITY_TEST.C /FeNT08_INTEGRITY_FAST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
NT08_INTEGRITY_FAST.EXE
if errorlevel 1 goto fail
echo NT08 EDC/ECC CORE CHECK PASS
goto end
:fail
echo NT08 EDC/ECC CORE CHECK FAIL
:end
