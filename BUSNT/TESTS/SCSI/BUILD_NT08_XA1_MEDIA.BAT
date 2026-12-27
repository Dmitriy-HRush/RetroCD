@echo off
rem Run from BUSNT\TESTS\SCSI in the VC5 x86 command prompt, in an empty output folder.
if exist NT08_MAKE_XA1.EXE del NT08_MAKE_XA1.EXE
cl /nologo /W3 /O2 /MT NT08_MAKE_XA1.C /FeNT08_MAKE_XA1.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
NT08_MAKE_XA1.EXE
if errorlevel 1 goto fail
echo NT08 XA1 MEDIA BUILD PASS
goto end
:fail
echo NT08 XA1 MEDIA BUILD FAIL
:end
