@echo off
if exist NT08_SUB_POSITION_TEST.EXE del NT08_SUB_POSITION_TEST.EXE
if exist NT08_SUB_POSITION_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT NT08_SUB_POSITION_TEST.C /FeNT08_SUB_POSITION_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
NT08_SUB_POSITION_TEST.EXE
if errorlevel 1 goto fail
goto end
:fail
echo NT08 SUB POSITION CORE FAIL
:end
