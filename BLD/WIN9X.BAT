@echo off
rem Internal driver stage. Use BUILD.BAT from the root.
if "%RCD_OUTPUT%"=="" goto WRONGDIR
if not exist C:\98DDK\BIN\SETENV.BAT goto NODDK
if not exist C:\RETROCD\BUS95\RCDBUS.C goto WRONGDIR
if not exist C:\RETROCD\BUS98\RCDBUS.C goto WRONGDIR
if not exist C:\RETROCD\AUDIO\CDDA_PLAYER.C goto WRONGDIR
if not exist C:\RETROCD\AUDIO\CDDA_PLAYER.H goto WRONGDIR
if not exist C:\RETROCD\SETUP\INSTALL.C goto WRONGDIR
if not exist C:\RETROCD\SETUP\UNINSTALL.C goto WRONGDIR
if not exist C:\RETROCD\GENERAL\RCD_CONTROL_CODES.H goto WRONGDIR
if not exist C:\RETROCD\GENERAL\RCD_UNIT_ABI.H goto WRONGDIR
if not exist C:\RETROCD\GENERAL\BUS_SRB.H goto WRONGDIR
if not exist C:\RETROCD\GENERAL\BUS_SCSI_DISPATCH.H goto WRONGDIR
if not exist C:\RETROCD\GENERAL\BUS_SRB_LAYOUT.H goto WRONGDIR
if not exist C:\RETROCD\GENERAL\BUS_AUDIO_CDB_LOG.H goto WRONGDIR
if not exist C:\RETROCD\GENERAL\RCDDISC.H goto WRONGDIR
if not exist C:\RETROCD\FORMATS\CCD\CCD_PARSER.C goto WRONGDIR
if not exist C:\RETROCD\FORMATS\NRG\NRG_DISC_MAP.C goto WRONGDIR
if not exist C:\RETROCD\FORMATS\MDS\MDS_PARSER.C goto WRONGDIR
if not exist C:\RETROCD\FORMATS\MDX\IMAGE.C goto WRONGDIR
if not exist C:\RETROCD\SECTOR\CD_INTEGRITY.H goto WRONGDIR
if not exist C:\RETROCD\SECTOR\SECTOR_ERROR.H goto WRONGDIR
if not exist C:\RETROCD\CONTROL\AUTORUN_POLICY.H goto WRONGDIR
if not exist C:\RETROCD\DIAG\SUBCHANNEL_Q_DIAG.H goto WRONGDIR
if "%OS%"=="Windows_NT" call BLD\VCENV.BAT
if "%OS%"=="Windows_NT" if not "%RCD_VC_OK%"=="1" goto NOENV
set BASEDIR=
call C:\98DDK\BIN\SETENV.BAT C:\98DDK FREE
C:
cd \RETROCD
if not exist AUDIO\CDDA_PLAYER.C goto WRONGDIR

rem Refuse to build a stale C:\RETROCD tree.
find "WIN95_R0_STREAM_1" BUS95\RCDBUS.C >nul
if errorlevel 1 goto WRONGSRC

if "%BASEDIR%"=="" goto NOENV
if not exist %RCD_OUTPUT%\Win95\NUL mkdir %RCD_OUTPUT%\Win95
if not exist %RCD_OUTPUT%\Win98\NUL mkdir %RCD_OUTPUT%\Win98

rem Remove stale outputs before compiling drivers.
for %%F in (RcdBus.sys RcdPrt.pdr RcdBus.inf RcdPrt.inf) do if exist %RCD_OUTPUT%\Win95\%%F del %RCD_OUTPUT%\Win95\%%F
for %%F in (RcdBus.sys RcdPrt.pdr RcdBus.inf RcdPrt.inf) do if exist %RCD_OUTPUT%\Win98\%%F del %RCD_OUTPUT%\Win98\%%F
for %%F in (RcdBus.sys RcdPrt.pdr RcdBus.inf RcdPrt.inf) do if exist %RCD_OUTPUT%\Win95\%%F goto CLEANFAIL
for %%F in (RcdBus.sys RcdPrt.pdr RcdBus.inf RcdPrt.inf) do if exist %RCD_OUTPUT%\Win98\%%F goto CLEANFAIL

rem ------------------------------------------------------------
rem Win98/ME bus: proven backend.
rem ------------------------------------------------------------
echo.
echo Building Win98\RcdBus.sys...
if exist C:\98DDK\LIB\I386\FREE\RCDBUS.SYS del C:\98DDK\LIB\I386\FREE\RCDBUS.SYS
if exist C:\98DDK\LIB\I386\FREE\RCDBUS.SYS goto B98FAIL
cd BUS98
build.exe -c
if errorlevel 1 goto B98FAILINBUS
cd ..
if not exist C:\98DDK\LIB\I386\FREE\RCDBUS.SYS goto B98FAIL
copy C:\98DDK\LIB\I386\FREE\RCDBUS.SYS %RCD_OUTPUT%\Win98\RcdBus.sys >nul
if errorlevel 1 goto B98FAIL
if not exist %RCD_OUTPUT%\Win98\RcdBus.sys goto B98FAIL

rem ------------------------------------------------------------
rem Win95 bus: restricted NTKERN import set + streaming R0 backend.
rem ------------------------------------------------------------
echo.
echo Building Win95\RcdBus.sys...
if exist C:\98DDK\LIB\I386\FREE\RCDBUS.SYS del C:\98DDK\LIB\I386\FREE\RCDBUS.SYS
if exist C:\98DDK\LIB\I386\FREE\RCDBUS.SYS goto B95FAIL
cd BUS95
build.exe -c
if errorlevel 1 goto B95FAILINBUS
cd ..
if not exist C:\98DDK\LIB\I386\FREE\RCDBUS.SYS goto B95FAIL
copy C:\98DDK\LIB\I386\FREE\RCDBUS.SYS %RCD_OUTPUT%\Win95\RcdBus.sys >nul
if errorlevel 1 goto B95FAIL
if not exist %RCD_OUTPUT%\Win95\RcdBus.sys goto B95FAIL

echo Patching Win95 NTKERN import hints...
if exist BUS95\PATCHIMP.EXE del BUS95\PATCHIMP.EXE
if exist BUS95\PATCHIMP.EXE goto B95PATCHFAIL
cl /nologo /O1 /W3 /ML BUS95\PATCHIMP.C /FeBUS95\PATCHIMP.EXE
if errorlevel 1 goto B95PATCHFAIL
if not exist BUS95\PATCHIMP.EXE goto B95PATCHFAIL
BUS95\PATCHIMP.EXE %RCD_OUTPUT%\Win95\RcdBus.sys
if errorlevel 1 goto B95PATCHFAIL
del BUS95\PATCHIMP.EXE >nul

rem ------------------------------------------------------------
rem IOS port bridge. PDR.BAT creates normal and Win95-patched variants.
rem Package both under the same final filename in their OS directories.
rem ------------------------------------------------------------
echo.
echo Building RCDPRT.PDR...
if exist PDR\PDR_BUILD.OK del PDR\PDR_BUILD.OK
if exist PDR\PDR_BUILD.OK goto PFAIL
cd PDR
call PDR.BAT
cd ..
rem Win95 COMMAND.COM lacks EXIT /B; check an explicit success marker.
if not exist PDR\PDR_BUILD.OK goto PFAIL
del PDR\PDR_BUILD.OK
if not exist PDR\RCDPRT.PDR goto PFAIL
if not exist PDR\RCDPRT95.PDR goto PFAIL
copy PDR\RCDPRT.PDR %RCD_OUTPUT%\Win98\RcdPrt.pdr >nul
if errorlevel 1 goto PFAIL
copy PDR\RCDPRT95.PDR %RCD_OUTPUT%\Win95\RcdPrt.pdr >nul
if errorlevel 1 goto PFAIL
if not exist %RCD_OUTPUT%\Win98\RcdPrt.pdr goto PFAIL
if not exist %RCD_OUTPUT%\Win95\RcdPrt.pdr goto PFAIL

rem ------------------------------------------------------------
rem Per-OS INF files.
rem ------------------------------------------------------------
if exist %RCD_OUTPUT%\Win98\RcdBus.inf del %RCD_OUTPUT%\Win98\RcdBus.inf
if exist %RCD_OUTPUT%\Win95\RcdBus.inf del %RCD_OUTPUT%\Win95\RcdBus.inf
if exist %RCD_OUTPUT%\Win98\RcdPrt.inf del %RCD_OUTPUT%\Win98\RcdPrt.inf
if exist %RCD_OUTPUT%\Win95\RcdPrt.inf del %RCD_OUTPUT%\Win95\RcdPrt.inf
find /v "DeviceDesc=" <INF\RCDBUS98.INF >%RCD_OUTPUT%\Win98\RcdBus.inf
if errorlevel 1 goto INFFAIL
echo DeviceDesc="RetroCD WDM Backend %RCD_VERSION%">>%RCD_OUTPUT%\Win98\RcdBus.inf
find "DeviceDesc=" <%RCD_OUTPUT%\Win98\RcdBus.inf >nul
if errorlevel 1 goto INFFAIL
find /v "DeviceDesc=" <INF\RCDBUS95.INF >%RCD_OUTPUT%\Win95\RcdBus.inf
if errorlevel 1 goto INFFAIL
echo DeviceDesc="RetroCD WDM Backend %RCD_VERSION%">>%RCD_OUTPUT%\Win95\RcdBus.inf
find "DeviceDesc=" <%RCD_OUTPUT%\Win95\RcdBus.inf >nul
if errorlevel 1 goto INFFAIL
find /v "DeviceDesc=" <INF\RCDPRT.INF >%RCD_OUTPUT%\Win98\RcdPrt.inf
if errorlevel 1 goto INFFAIL
echo DeviceDesc="RetroCD IOS Bridge %RCD_VERSION%">>%RCD_OUTPUT%\Win98\RcdPrt.inf
find "DeviceDesc=" <%RCD_OUTPUT%\Win98\RcdPrt.inf >nul
if errorlevel 1 goto INFFAIL
find /v "DeviceDesc=" <INF\RCDPRT95.INF >%RCD_OUTPUT%\Win95\RcdPrt.inf
if errorlevel 1 goto INFFAIL
echo DeviceDesc="RetroCD IOS Bridge %RCD_VERSION%">>%RCD_OUTPUT%\Win95\RcdPrt.inf
find "DeviceDesc=" <%RCD_OUTPUT%\Win95\RcdPrt.inf >nul
if errorlevel 1 goto INFFAIL
if not exist %RCD_OUTPUT%\Win98\RcdBus.inf goto INFFAIL
if not exist %RCD_OUTPUT%\Win95\RcdBus.inf goto INFFAIL
if not exist %RCD_OUTPUT%\Win98\RcdPrt.inf goto INFFAIL
if not exist %RCD_OUTPUT%\Win95\RcdPrt.inf goto INFFAIL

rem Remove obsolete private DLLs left in OUT by older builds.
if exist %RCD_OUTPUT%\Win95\SETUPAPI.DLL del %RCD_OUTPUT%\Win95\SETUPAPI.DLL
if exist %RCD_OUTPUT%\Win95\CFGMGR32.DLL del %RCD_OUTPUT%\Win95\CFGMGR32.DLL
if exist %RCD_OUTPUT%\Win95\SETUPAPI.DLL goto CLEANFAIL
if exist %RCD_OUTPUT%\Win95\CFGMGR32.DLL goto CLEANFAIL

for %%F in (RcdBus.sys RcdPrt.pdr RcdBus.inf RcdPrt.inf) do if not exist %RCD_OUTPUT%\Win95\%%F goto PACKAGEFAIL
for %%F in (RcdBus.sys RcdPrt.pdr RcdBus.inf RcdPrt.inf) do if not exist %RCD_OUTPUT%\Win98\%%F goto PACKAGEFAIL
echo Win9x drivers built.>BLD\WIN9X.OK
echo WIN9X DRIVER BUILD OK
goto END
:WRONGDIR
echo.
echo ERROR: RetroCD source tree not found in C:\RETROCD.
echo The archive must be unpacked directly into C:\RETROCD.
echo Required files: C:\RETROCD\BUILD.BAT and C:\RETROCD\AUDIO\CDDA_PLAYER.C.
echo Do not leave another nested RetroCD source folder inside C:\RETROCD.
goto END
:WRONGSRC
echo ERROR: C:\RETROCD does not contain the Win95 R0 streaming sources.
echo Copy/extract this archive over C:\RETROCD before running BUILD.BAT.
goto END
:NODDK
echo ERROR: C:\98DDK\BIN\SETENV.BAT not found.
goto END
:NOENV
echo ERROR: DDK environment did not initialize.
goto END
:B98FAILINBUS
cd ..
goto B98FAIL
:B95FAILINBUS
cd ..
goto B95FAIL
:CLEANFAIL
echo ERROR: Previous package binaries could not be removed.
goto END
:B98FAIL
echo ERROR: Win98\RcdBus.sys build failed.
goto END
:B95FAIL
echo ERROR: Win95\RcdBus.sys build failed.
goto END
:B95PATCHFAIL
echo ERROR: Win95\RcdBus.sys NTKERN import-hint patch failed.
goto END
:PFAIL
echo ERROR: RcdPrt.pdr build failed.
goto END
:INFFAIL
echo ERROR: INF copy failed.
goto END
:PACKAGEFAIL
echo ERROR: Required distribution output missing.
goto END
:END
