@echo off
rem Run from TESTS with VC5 x86 in PATH. No driver installation.
if not exist SUB96_TEST.C goto fail
if exist SUB96_TEST.EXE del SUB96_TEST.EXE
if exist SUB96_TEST.EXE goto fail
cl /nologo /W3 /O2 /MT SUB96_TEST.C /FeSUB96_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
SUB96_TEST.EXE
if errorlevel 1 goto fail
echo SUB96 CORE PASS
goto end
:fail
echo SUB96 CORE FAIL
:end
