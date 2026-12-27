@echo off
rem Parent BUILD.BAT recognizes success only from this run's marker.
if exist PDR_BUILD.OK del PDR_BUILD.OK
if exist RCDPRT.OBJ del RCDPRT.OBJ
if exist RCDPRT.PDR del RCDPRT.PDR
if exist RCDPRT.MAP del RCDPRT.MAP
if exist RCDPRT95.OBJ del RCDPRT95.OBJ
if exist RCDPRT95.PDR del RCDPRT95.PDR
if exist RCDPRT95.MAP del RCDPRT95.MAP
if exist PDR_BUILD.OK goto CLEANFAIL
if exist RCDPRT.OBJ goto CLEANFAIL
if exist RCDPRT.PDR goto CLEANFAIL
if exist RCDPRT95.OBJ goto CLEANFAIL
if exist RCDPRT95.PDR goto CLEANFAIL

rem Generate the module description without changing the VxD ABI.
if "%RCD_VERSION%"=="" goto CLEANFAIL
if exist RCDVER.DEF del RCDVER.DEF
if exist RCDVER.DEF goto CLEANFAIL
echo VXD RCDPRT DYNAMIC>RCDVER.DEF
echo DESCRIPTION 'RetroCD IOS Bridge %RCD_VERSION%'>>RCDVER.DEF
find /v "VXD RCDPRT DYNAMIC" <RCDPRT.DEF >>RCDVER.DEF
if errorlevel 1 goto CLEANFAIL
find "DESCRIPTION" <RCDVER.DEF >nul
if errorlevel 1 goto CLEANFAIL
find "RCDPRT_DDB @1" <RCDVER.DEF >nul
if errorlevel 1 goto CLEANFAIL

rem ------------------------------------------------------------
rem Locate Microsoft Macro Assembler.  Win9x COMMAND.COM does not
rem reliably set ERRORLEVEL when a command itself cannot be found,
rem so do not rely on "ml" being present in PATH.
rem
rem Optional override:
rem   SET ML_EXE=C:\path\to\ML.EXE
rem ------------------------------------------------------------
if not "%ML_EXE%"=="" goto USERML

if exist C:\PROGRA~1\DEVSTU~1\VC\BIN\ML.EXE goto VCML
if exist C:\98DDK\BIN\ML.EXE goto DDKML1
if exist C:\98DDK\BIN\WIN98\ML.EXE goto DDKML2
if exist C:\98DDK\BIN\WIN98\I386\ML.EXE goto DDKML3
if exist C:\DDK\BIN\ML.EXE goto OLDML
if exist C:\MASM611\BIN\ML.EXE goto MASMML

goto NOML

:USERML
if not exist %ML_EXE% goto BADUSERML
goto ASSEMBLE

:VCML
set ML_EXE=C:\PROGRA~1\DEVSTU~1\VC\BIN\ML.EXE
goto ASSEMBLE

:DDKML1
set ML_EXE=C:\98DDK\BIN\ML.EXE
goto ASSEMBLE

:DDKML2
set ML_EXE=C:\98DDK\BIN\WIN98\ML.EXE
goto ASSEMBLE

:DDKML3
set ML_EXE=C:\98DDK\BIN\WIN98\I386\ML.EXE
goto ASSEMBLE

:OLDML
set ML_EXE=C:\DDK\BIN\ML.EXE
goto ASSEMBLE

:MASMML
set ML_EXE=C:\MASM611\BIN\ML.EXE
goto ASSEMBLE

:ASSEMBLE
echo Assembling RCDPRT.PDR...
echo Using assembler: %ML_EXE%
%ML_EXE% -coff -nologo -W3 -c -Cx -IC:\98DDK\SRC\BLOCK\INC -IC:\98DDK\INC\WIN98 -FoRCDPRT.OBJ RCDPRT.ASM
if not exist RCDPRT.OBJ goto ASMFAIL

rem ERRORLEVEL is checked too, but existence of OBJ is authoritative on Win9x.
if errorlevel 1 goto ASMFAIL

echo Linking RCDPRT.PDR...
link @RCPRT.LNK
if not exist RCDPRT.PDR goto LINKFAIL
if errorlevel 1 goto LINKFAIL

echo RCDPRT.PDR OK

rem Win95 uses the unchanged D27N PDR code (no D33 async callbacks).
rem Assemble and link that source independently from the Win98 PDR.
echo Assembling original Win95 RCDPRT95.ASM...
%ML_EXE% -coff -nologo -W3 -c -Cx -IC:\98DDK\SRC\BLOCK\INC -IC:\98DDK\INC\WIN98 -FoRCDPRT95.OBJ RCDPRT95.ASM
if not exist RCDPRT95.OBJ goto ASM95FAIL
if errorlevel 1 goto ASM95FAIL
echo Linking original Win95 RCDPRT95.PDR...
link @RCPRT95.LNK
if not exist RCDPRT95.PDR goto LINK95FAIL
if errorlevel 1 goto LINK95FAIL

if exist PATCH95.EXE del PATCH95.EXE
if exist PATCH95.EXE goto CLEANFAIL
cl /nologo /O1 /W3 /ML PATCH95.C /FePATCH95.EXE
if errorlevel 1 goto PATCHFAIL
if not exist PATCH95.EXE goto PATCHFAIL
PATCH95.EXE RCDPRT95.PDR
if errorlevel 1 goto PATCHFAIL
if not exist RCDPRT95.PDR goto PATCHFAIL
echo RCDPRT95.PDR OK
echo PDR build OK >PDR_BUILD.OK
goto END

:CLEANFAIL
echo ERROR: Stale PDR outputs could not be removed.
goto BAD

:PATCHFAIL
echo ERROR: Win95 PDR metadata patch failed.
if exist RCDPRT95.PDR del RCDPRT95.PDR
goto BAD

:NOML
echo ERROR: ML.EXE was not found.
echo Checked Visual C++/DevStudio, Win98 DDK, old DDK and MASM 6.11 paths.
echo If ML.EXE is elsewhere, run:
echo   SET ML_EXE=C:\path\to\ML.EXE
echo then run BUILD 98 again.
goto BAD

:BADUSERML
echo ERROR: ML_EXE points to a file that does not exist:
echo   %ML_EXE%
goto BAD

:ASMFAIL
echo ERROR: RCDPRT.ASM assembly failed - RCDPRT.OBJ was not created.
goto BAD

:ASM95FAIL
echo ERROR: Win95 RCDPRT95.ASM assembly failed.
goto BAD

:LINKFAIL
echo ERROR: RCDPRT.PDR link failed.
goto BAD

:LINK95FAIL
echo ERROR: RCDPRT95.PDR link failed.
goto BAD

:BAD
if exist PDR_BUILD.OK del PDR_BUILD.OK
if exist RCDPRT.OBJ del RCDPRT.OBJ
if exist RCDPRT.PDR del RCDPRT.PDR
if exist RCDPRT.MAP del RCDPRT.MAP
if exist RCDPRT95.OBJ del RCDPRT95.OBJ
if exist RCDPRT95.PDR del RCDPRT95.PDR
if exist RCDPRT95.MAP del RCDPRT95.MAP

:END
if exist RCDVER.DEF del RCDVER.DEF
