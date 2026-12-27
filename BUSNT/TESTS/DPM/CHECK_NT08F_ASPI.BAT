@echo off
rem VC5 x86 test; no ASPI DLL, virtual drive or media required.
if exist NT08F_ASPI_MOCK_TEST.EXE del NT08F_ASPI_MOCK_TEST.EXE
cl /nologo /W3 /O2 /MT NT08F_ASPI_MOCK_TEST.C /FeNT08F_ASPI_MOCK_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
NT08F_ASPI_MOCK_TEST.EXE
if errorlevel 1 goto fail
echo NT08F ASPI CHECK PASS
goto end
:fail
echo NT08F ASPI CHECK FAIL
:end
