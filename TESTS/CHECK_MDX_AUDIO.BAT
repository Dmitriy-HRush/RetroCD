@echo off
rem Run from TESTS with VC5 x86 on Win95/98/NT4. No drivers installed.
if not exist MDX_AUDIO_MAP_TEST.C goto wrong
echo Pure Audio MDX and legacy mixed-mode regression > MDX_AUDIO_TEST.LOG
if exist MDX_AUDIO_DIAG_TEST.EXE del MDX_AUDIO_DIAG_TEST.EXE
if exist MDX_AUDIO_MAP_TEST.EXE del MDX_AUDIO_MAP_TEST.EXE
if exist MDX_COMPARE_MATCH_TEST.EXE del MDX_COMPARE_MATCH_TEST.EXE
if exist NT06_MDX_SUB_TEST.EXE del NT06_MDX_SUB_TEST.EXE
cl /nologo /W3 /O2 /MT MDX_AUDIO_DIAG_TEST.C /FeMDX_AUDIO_DIAG_TEST.EXE /link /subsystem:console,4.0 >> MDX_AUDIO_TEST.LOG 2>&1
if errorlevel 1 goto fail
MDX_AUDIO_DIAG_TEST.EXE >> MDX_AUDIO_TEST.LOG 2>&1
if errorlevel 1 goto fail
cl /nologo /W3 /O2 /MT MDX_AUDIO_MAP_TEST.C /FeMDX_AUDIO_MAP_TEST.EXE /link /subsystem:console,4.0 >> MDX_AUDIO_TEST.LOG 2>&1
if errorlevel 1 goto fail
MDX_AUDIO_MAP_TEST.EXE >> MDX_AUDIO_TEST.LOG 2>&1
if errorlevel 1 goto fail
cl /nologo /W3 /O2 /MT MDX_COMPARE_MATCH_TEST.C /FeMDX_COMPARE_MATCH_TEST.EXE /link /subsystem:console,4.0 >> MDX_AUDIO_TEST.LOG 2>&1
if errorlevel 1 goto fail
MDX_COMPARE_MATCH_TEST.EXE >> MDX_AUDIO_TEST.LOG 2>&1
if errorlevel 1 goto fail
cl /nologo /W3 /O2 /MT ..\BUSNT\TESTS\FORMATS\NT06_MDX_SUB_TEST.C /FeNT06_MDX_SUB_TEST.EXE /link /subsystem:console,4.0 >> MDX_AUDIO_TEST.LOG 2>&1
if errorlevel 1 goto fail
NT06_MDX_SUB_TEST.EXE >> MDX_AUDIO_TEST.LOG 2>&1
if errorlevel 1 goto fail
echo PURE AUDIO MDX AND LEGACY REGRESSION PASS >> MDX_AUDIO_TEST.LOG
type MDX_AUDIO_TEST.LOG
goto end
:fail
echo MDX AUDIO REGRESSION FAIL >> MDX_AUDIO_TEST.LOG
type MDX_AUDIO_TEST.LOG
goto end
:wrong
echo Run from TESTS with VC5 in PATH.
:end
