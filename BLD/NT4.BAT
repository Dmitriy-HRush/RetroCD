@echo off
rem Internal NT4 driver stage, launched in a separate NT cmd.exe.
if "%RCD_OUTPUT%"=="" goto wrong
if not exist C:\NT4DDK\BIN\SETENV.BAT goto envfail
call BLD\VCENV.BAT
if not "%RCD_VC_OK%"=="1" goto envfail
call C:\NT4DDK\BIN\SETENV.BAT C:\NT4DDK FREE
C:
cd \RETROCD
if not exist BUSNT\DRIVER\CONTROL_ABI.H goto wrong
if not exist BUSNT\DRIVER\FILEWORK\SOURCES goto wrong
if not exist BUSNT\DRIVER\CONTROL\SOURCES goto wrong
if not exist %RCD_OUTPUT%\WinNT\NUL md %RCD_OUTPUT%\WinNT
if not exist %RCD_OUTPUT%\WinNT\NUL goto fail
for %%F in (rcdfile.sys rcdnt.sys rcdntctl.sys) do if exist %RCD_OUTPUT%\WinNT\%%F del %RCD_OUTPUT%\WinNT\%%F
for %%F in (rcdfile.sys rcdnt.sys rcdntctl.sys) do if exist %RCD_OUTPUT%\WinNT\%%F goto fail
if "%NTMAKEENV%"=="" goto envfail
if not exist "%NTMAKEENV%\makefile.def" goto envfail
if not exist C:\NT4DDK\SRC\STORAGE\INC\SCSI.H goto envfail
cd BUSNT\DRIVER
if not exist obj\nul md obj
if not exist obj\i386\nul md obj\i386
if not exist obj\i386\free\nul md obj\i386\free
cd FILEWORK
if not exist obj\nul md obj
if not exist obj\i386\nul md obj\i386
if not exist obj\i386\free\nul md obj\i386\free
for %%F in (obj\i386\free\rcdfile.sys obj\i386\free\rcdfile.lib obj\i386\rcdfile.lib ..\obj\i386\free\rcdfile.lib) do if exist %%F del %%F
for %%F in (obj\i386\free\rcdfile.sys obj\i386\free\rcdfile.lib obj\i386\rcdfile.lib ..\obj\i386\free\rcdfile.lib) do if exist %%F goto subfail
echo Building rcdfile.sys...
build.exe -ceZ
if errorlevel 1 goto subfail
if not exist obj\i386\free\rcdfile.sys goto subfail
if exist obj\i386\free\rcdfile.lib goto freelib
if not exist obj\i386\rcdfile.lib goto subfail
copy /b obj\i386\rcdfile.lib ..\obj\i386\free\rcdfile.lib
if errorlevel 1 goto subfail
goto workerok
:freelib
copy /b obj\i386\free\rcdfile.lib ..\obj\i386\free\rcdfile.lib
if errorlevel 1 goto subfail
:workerok
cd ..
if not exist obj\i386\free\rcdfile.lib goto driverfail
if exist obj\i386\free\rcdnt.sys del obj\i386\free\rcdnt.sys
if exist obj\i386\free\rcdnt.sys goto driverfail
echo Building rcdnt.sys...
build.exe -ceZ
if errorlevel 1 goto driverfail
if not exist obj\i386\free\rcdnt.sys goto driverfail
cd CONTROL
if not exist obj\nul md obj
if not exist obj\i386\nul md obj\i386
if not exist obj\i386\free\nul md obj\i386\free
if exist obj\i386\free\rcdntctl.sys del obj\i386\free\rcdntctl.sys
if exist obj\i386\free\rcdntctl.sys goto subfail
echo Building rcdntctl.sys...
build.exe -ceZ
if errorlevel 1 goto subfail
if not exist obj\i386\free\rcdntctl.sys goto subfail
cd ..
rem Publish only after all three matched drivers were built.
copy /b FILEWORK\obj\i386\free\rcdfile.sys ..\..\%RCD_OUTPUT%\WinNT\rcdfile.sys
if errorlevel 1 goto driverfail
copy /b obj\i386\free\rcdnt.sys ..\..\%RCD_OUTPUT%\WinNT\rcdnt.sys
if errorlevel 1 goto driverfail
copy /b CONTROL\obj\i386\free\rcdntctl.sys ..\..\%RCD_OUTPUT%\WinNT\rcdntctl.sys
if errorlevel 1 goto driverfail
cd ..\..
for %%F in (rcdfile.sys rcdnt.sys rcdntctl.sys) do if not exist %RCD_OUTPUT%\WinNT\%%F goto fail
echo NT4 drivers built.>BLD\NT4.OK
if "%RCD_DIAG_BUILD%"=="1" echo DIAGNOSTIC DRIVERS - NOT RETAIL
echo NT DRIVER BUILD OK: %RCD_OUTPUT%\WinNT
goto end
:subfail
cd ..
:driverfail
cd ..\..
goto fail
:envfail
echo ERROR: Could not initialize NT4 DDK x86 Free at C:\NT4DDK.
:fail
for %%F in (rcdfile.sys rcdnt.sys rcdntctl.sys) do if exist %RCD_OUTPUT%\WinNT\%%F del %RCD_OUTPUT%\WinNT\%%F
echo NT DRIVER BUILD FAIL - DO NOT INSTALL.
goto end
:wrong
echo ERROR: Run BUILD.BAT NT from the RetroCD source directory.
:end
