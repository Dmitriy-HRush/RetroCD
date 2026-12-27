@echo off
rem Run from BUSNT\TESTS\SCSI in the VC5 x86 command prompt.
if not exist NT08G3_MMC_TEST.C goto wrong
if exist NT08G3_MMC_TEST.EXE del NT08G3_MMC_TEST.EXE
if exist NT08G3_MMC_TEST.EXE goto fail
cl /nologo /TC /W3 /O2 /MT NT08G3_MMC_TEST.C /FeNT08G3_MMC_TEST.EXE /link /subsystem:console,4.0
if errorlevel 1 goto fail
if not exist NT08G3_MMC_TEST.EXE goto fail
NT08G3_MMC_TEST.EXE
if errorlevel 1 goto fail
goto end
:fail
echo NT08G3 MMC FAIL
goto end
:wrong
echo Run from BUSNT\TESTS\SCSI with VC5 available.
:end
