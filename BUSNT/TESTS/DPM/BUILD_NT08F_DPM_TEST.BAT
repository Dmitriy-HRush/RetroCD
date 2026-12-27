@echo off
rem Run from BUSNT\TESTS\DPM in the VC5 x86 command prompt.
if exist NT08F_DPM_TEST.EXE del NT08F_DPM_TEST.EXE
cl /nologo /W3 /O2 /MT NT08F_DPM_TEST.C /FeNT08F_DPM_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
if not exist NT08F_DPM_TEST.EXE goto fail
echo NT08F DPM TEST BUILD PASS
goto end
:fail
echo NT08F DPM TEST BUILD FAIL
:end
