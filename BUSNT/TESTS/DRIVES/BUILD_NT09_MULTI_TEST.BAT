@echo off
rem VC5 x86 command prompt, BUSNT\TESTS\DRIVES.
if not exist NT09_MULTI_TEST.C goto fail
if exist NT09_MULTI_TEST.EXE del NT09_MULTI_TEST.EXE
if exist NT09_MULTI_TEST.EXE goto fail
cl /nologo /TC /W3 /O2 /MT NT09_MULTI_TEST.C /FeNT09_MULTI_TEST.EXE /link /subsystem:console,4.0 advapi32.lib
if errorlevel 1 goto fail
if not exist NT09_MULTI_TEST.EXE goto fail
echo NT09 MULTI TEST BUILD PASS
goto end
:fail
echo NT09 MULTI TEST BUILD FAIL
:end
