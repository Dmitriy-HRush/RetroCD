@echo off
rem Run from BUSNT\TESTS\DRIVES in VC5 x86 command prompt.
if not exist NT09_PROBE_TEST.C goto fail
if exist NT09_PROBE_TEST.EXE del NT09_PROBE_TEST.EXE
if exist NT09_PROBE_TEST.EXE goto fail
cl /nologo /TC /W3 /O2 /MT NT09_PROBE_TEST.C /FeNT09_PROBE_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
if not exist NT09_PROBE_TEST.EXE goto fail
NT09_PROBE_TEST.EXE
if errorlevel 1 goto fail
if exist NT09_PERSIST_TEST.EXE del NT09_PERSIST_TEST.EXE
if exist NT09_PERSIST_TEST.EXE goto fail
cl /nologo /TC /W3 /O2 /MT NT09_PERSIST_TEST.C /FeNT09_PERSIST_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
if not exist NT09_PERSIST_TEST.EXE goto fail
NT09_PERSIST_TEST.EXE
if errorlevel 1 goto fail
goto end
:fail
echo NT09 PROBE TEST FAIL
:end
