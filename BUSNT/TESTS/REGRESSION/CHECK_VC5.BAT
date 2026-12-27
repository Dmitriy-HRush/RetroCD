@echo off
rem Run from BUSNT\TESTS\REGRESSION with the VC5 environment active.
if not exist NT10_CLI_TEST.C goto wrong
if exist NT10_OK.TXT del NT10_OK.TXT
if exist NT10_OK.TXT goto fail
cl /nologo /W3 /WX /O2 NT10_CLI_TEST.C /FeNT10_CLI_TEST.EXE
if errorlevel 1 goto fail
NT10_CLI_TEST.EXE
if errorlevel 1 goto fail
cl /nologo /W3 /WX /O2 NT10_MEDIA_MOCK_TEST.C /FeNT10_MEDIA_MOCK_TEST.EXE
if errorlevel 1 goto fail
NT10_MEDIA_MOCK_TEST.EXE
if errorlevel 1 goto fail
cl /nologo /W3 /WX /O2 NT10_WIN9X_REMOVE_TEST.C /FeNT10_WIN9X_REMOVE_TEST.EXE
if errorlevel 1 goto fail
NT10_WIN9X_REMOVE_TEST.EXE
if errorlevel 1 goto fail
echo NT10 VC5 MOCKS PASS>NT10_OK.TXT
echo NT10 VC5 MOCKS PASS
goto end
:wrong
echo Run this file from BUSNT\TESTS\REGRESSION.
goto end
:fail
echo NT10 VC5 MOCKS FAIL
:end
