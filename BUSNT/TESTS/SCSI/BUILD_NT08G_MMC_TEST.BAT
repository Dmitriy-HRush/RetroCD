@echo off
rem Run from BUSNT\TESTS\SCSI in the VC5 x86 command prompt.
if exist NT08G_MMC_TEST.EXE del NT08G_MMC_TEST.EXE
cl /nologo /W3 /O2 /MT NT08G_MMC_TEST.C /FeNT08G_MMC_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
if not exist NT08G_MMC_TEST.EXE goto fail
echo NT08G MMC TEST BUILD PASS
goto end
:fail
echo NT08G MMC TEST BUILD FAIL
:end
