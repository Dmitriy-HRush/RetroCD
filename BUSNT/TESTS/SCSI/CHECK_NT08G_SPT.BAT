@echo off
rem VC5 x86 test; no storage IOCTL, virtual drive or media required.
if exist NT08G_SPT_MOCK_TEST.EXE del NT08G_SPT_MOCK_TEST.EXE
cl /nologo /W3 /O2 /MT NT08G_SPT_MOCK_TEST.C /FeNT08G_SPT_MOCK_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
NT08G_SPT_MOCK_TEST.EXE
if errorlevel 1 goto fail
echo NT08G SPT CHECK PASS
goto end
:fail
echo NT08G SPT CHECK FAIL
:end
