@echo off
rem Optional Win9x/NT4 GUI build. Run from the RetroCD source directory.
if "%RCD_OUTPUT%"=="" goto WRONGDIR
if "%OS%"=="Windows_NT" call BLD\VCENV.BAT
if "%OS%"=="Windows_NT" if not "%RCD_VC_OK%"=="1" goto NOVC5
rem Win9x: use short explicit tool paths, without calling VCVARS32 or SETENV.
if "%OS%"=="Windows_NT" goto GUIPATH
set PATH=C:\PROGRA~1\DEVSTU~1\VC\BIN;C:\PROGRA~1\DEVSTU~1\SHAREDIDE\BIN;%windir%\SYSTEM;%windir%
:GUIPATH
if not exist GUI\TRAY_APP.C goto WRONGDIR
if not exist GUI\TRAY_COMMANDS.H goto WRONGDIR
if not exist GUI\COMMAND_RESULT.H goto WRONGDIR
if not exist GUI\CLI_PROCESS.H goto WRONGDIR
if not exist GENERAL\GUI_COMMAND_LINE.H goto WRONGDIR
if not exist GENERAL\TRAY_STARTUP.H goto WRONGDIR
if not exist GUI\NT_UNIT_TABLE.H goto WRONGDIR
if not exist GUI\TRAY_ICON.H goto WRONGDIR
if not exist GUI\TRAY_MENU_PIXELS.H goto WRONGDIR
if not exist GUI\TRAY_MENU_RENDER.H goto WRONGDIR
if not exist GUI\TRAY.LNK goto WRONGDIR
if not exist GUI\TRAYRES.OBJ goto WRONGDIR

rem Do not depend on CL.EXE or LINK.EXE being present in PATH.
rem This is the same VC5 installation directory already used below for headers/libs.
if not exist C:\PROGRA~1\DEVSTU~1\VC\BIN\CL.EXE goto NOVC5
if not exist C:\PROGRA~1\DEVSTU~1\VC\BIN\LINK.EXE goto NOVC5

rem Win9x may leave ERRORLEVEL unchanged when a tool is missing.
rem The OBJ and EXE must be produced by this run.
if exist RCDGUI.OBJ del RCDGUI.OBJ
if exist RCDGUI.EXE del RCDGUI.EXE
if exist RCDGUI.OBJ goto CLFAIL
if exist RCDGUI.EXE goto LINKFAIL
if exist %RCD_OUTPUT%\RetroCDGui.exe del %RCD_OUTPUT%\RetroCDGui.exe
if exist %RCD_OUTPUT%\RetroCDGui.exe goto COPYFAIL

echo Compiling TRAY_APP.C with CL.EXE...
C:\PROGRA~1\DEVSTU~1\VC\BIN\CL.EXE /nologo /O1 /Gy /G4 /W3 /TC /IC:\PROGRA~1\DEVSTU~1\VC\INCLUDE /c GUI\TRAY_APP.C /FoRCDGUI.OBJ
if not exist RCDGUI.OBJ goto CLFAIL
if errorlevel 1 goto CLFAIL

echo Linking RCDGUI.EXE with LINK.EXE...
C:\PROGRA~1\DEVSTU~1\VC\BIN\LINK.EXE @GUI\TRAY.LNK
if not exist RCDGUI.EXE goto LINKFAIL
if errorlevel 1 goto LINKFAIL
rem COMMAND.COM must use %RCD_OUTPUT%\NUL to test a directory on Win9x.
if not exist %RCD_OUTPUT%\NUL goto OUTFAIL
copy /y RCDGUI.EXE %RCD_OUTPUT%\RetroCDGui.exe >nul
if errorlevel 1 goto COPYFAIL
if not exist %RCD_OUTPUT%\RetroCDGui.exe goto COPYFAIL
echo GUI built.>BLD\GUI.OK
echo GUI BUILD OK. %RCD_OUTPUT%\RetroCDGui.exe
goto END

:NOVC5
echo ERROR: Visual C++ 5 CL.EXE or LINK.EXE not found.
echo Expected C:\PROGRA~1\DEVSTU~1\VC\BIN
echo Check the VC5 installation path before building the GUI.
goto END

:WRONGDIR
echo ERROR: Run BUILD.BAT GUI from the RetroCD source directory.
goto DONE
:CLFAIL
echo ERROR: CL.EXE did not compile TRAY_APP.C. Check the VC5 environment.
goto END
:LINKFAIL
echo ERROR: LINK.EXE did not produce RCDGUI.EXE. Check the VC5 libraries.
goto END
:OUTFAIL
echo ERROR: Could not create OUT directory.
goto END
:COPYFAIL
echo ERROR: Could not copy the GUI to %RCD_OUTPUT%\RetroCDGui.exe.
:END
if exist RCDGUI.OBJ del RCDGUI.OBJ
if exist RCDGUI.EXE del RCDGUI.EXE
:DONE
