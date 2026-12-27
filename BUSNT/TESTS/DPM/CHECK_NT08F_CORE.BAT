@echo off
rem Portable VC5/C89 regression; no mounted image or driver required.
if exist NT08F_CORE_TEST.EXE del NT08F_CORE_TEST.EXE
cl /nologo /W3 /O2 /MT NT08F_CORE_TEST.C /FeNT08F_CORE_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
NT08F_CORE_TEST.EXE
if errorlevel 1 goto fail
echo NT08F CORE CHECK PASS
goto end
:fail
echo NT08F CORE CHECK FAIL
:end
