@echo off
rem Shared VC5 applications, independent of the kernel DDK build environment.
rem Run from the repository root; the Win98 DDK Win32 headers are required.
if "%RCD_OUTPUT%"=="" goto WRONGDIR
if "%OS%"=="Windows_NT" call BLD\VCENV.BAT
if "%OS%"=="Windows_NT" if not "%RCD_VC_OK%"=="1" goto FAIL
set RCD_USER_DEFINES=/DRCD_RELEASE_BUILD=1
if "%RCD_DIAG_BUILD%"=="1" set RCD_USER_DEFINES=/DRCD_RELEASE_BUILD=0
if not exist RETROCD.C goto WRONGDIR
if not exist SETUP\INSTALL.C goto WRONGDIR
if not exist SETUP\UNINSTALL.C goto WRONGDIR
if not exist %RCD_OUTPUT%\NUL goto FAIL
for %%F in (RetroCD.exe RetroCD_diag.exe Install.exe Uninstall.exe) do if exist %RCD_OUTPUT%\%%F del %RCD_OUTPUT%\%%F
for %%F in (RetroCD.exe RetroCD_diag.exe Install.exe Uninstall.exe) do if exist %RCD_OUTPUT%\%%F goto FAIL
if not exist C:\98DDK\INC\WIN98\NUL goto NOHEADERS
rem ------------------------------------------------------------
rem Shared user-mode tools; the diagnostic switch affects CLI and player.
rem ------------------------------------------------------------
echo.
echo Building RetroCD.exe...
if exist %RCD_OUTPUT%\RetroCD.exe del %RCD_OUTPUT%\RetroCD.exe
if exist RETROCD.OBJ del RETROCD.OBJ
if exist RETROCD.OBJ goto UFAIL
if exist RCDPLAYER.OBJ del RCDPLAYER.OBJ
if exist RCDPLAYER.OBJ goto UFAIL
cl /nologo /O1 /Gy /W3 /ML %RCD_USER_DEFINES% /IC:\98DDK\INC\WIN98 /IC:\PROGRA~1\DEVSTU~1\VC\INCLUDE /c RETROCD.C /FoRETROCD.OBJ
if errorlevel 1 goto UFAIL
if not exist RETROCD.OBJ goto UFAIL
cl /nologo /O1 /Gy /W3 /ML %RCD_USER_DEFINES% /IC:\98DDK\INC\WIN98 /IC:\PROGRA~1\DEVSTU~1\VC\INCLUDE /c AUDIO\CDDA_PLAYER.C /FoRCDPLAYER.OBJ
if errorlevel 1 goto UFAIL
if not exist RCDPLAYER.OBJ goto UFAIL
cl RETROCD.OBJ RCDPLAYER.OBJ advapi32.lib user32.lib /Fe%RCD_OUTPUT%\RetroCD.exe /link /OPT:REF /LIBPATH:C:\PROGRA~1\DEVSTU~1\VC\LIB
if errorlevel 1 goto UFAIL
if not exist %RCD_OUTPUT%\RetroCD.exe goto UFAIL
del RETROCD.OBJ >nul
if exist RCDPLAYER.OBJ del RCDPLAYER.OBJ >nul

echo.
echo Building Install.exe...
if exist %RCD_OUTPUT%\Install.exe del %RCD_OUTPUT%\Install.exe
if exist INSTALL.OBJ del INSTALL.OBJ
if exist INSTALL.OBJ goto IFAIL
cl /nologo /O1 /Gy /W3 /ML /IC:\98DDK\INC\WIN98 /IC:\PROGRA~1\DEVSTU~1\VC\INCLUDE /c SETUP\INSTALL.C /FoINSTALL.OBJ
if errorlevel 1 goto IFAIL
if not exist INSTALL.OBJ goto IFAIL
cl /nologo INSTALL.OBJ advapi32.lib user32.lib /Fe%RCD_OUTPUT%\Install.exe /link /OPT:REF /LIBPATH:C:\PROGRA~1\DEVSTU~1\VC\LIB
if errorlevel 1 goto IFAIL
if not exist %RCD_OUTPUT%\Install.exe goto IFAIL
del INSTALL.OBJ >nul

echo.
echo Building Uninstall.exe...
if exist %RCD_OUTPUT%\Uninstall.exe del %RCD_OUTPUT%\Uninstall.exe
if exist UNINSTALL.OBJ del UNINSTALL.OBJ
if exist UNINSTALL.OBJ goto XFAIL
cl /nologo /O1 /Gy /W3 /ML /IC:\98DDK\INC\WIN98 /IC:\PROGRA~1\DEVSTU~1\VC\INCLUDE /c SETUP\UNINSTALL.C /FoUNINSTALL.OBJ
if errorlevel 1 goto XFAIL
if not exist UNINSTALL.OBJ goto XFAIL
cl /nologo UNINSTALL.OBJ advapi32.lib user32.lib /Fe%RCD_OUTPUT%\Uninstall.exe /link /OPT:REF /LIBPATH:C:\PROGRA~1\DEVSTU~1\VC\LIB
if errorlevel 1 goto XFAIL
if not exist %RCD_OUTPUT%\Uninstall.exe goto XFAIL
del UNINSTALL.OBJ >nul

echo.
if exist %RCD_OUTPUT%\Readme.txt del %RCD_OUTPUT%\Readme.txt
if exist %RCD_OUTPUT%\Readme_en.txt del %RCD_OUTPUT%\Readme_en.txt
if exist %RCD_OUTPUT%\Readme_ru.txt del %RCD_OUTPUT%\Readme_ru.txt
if exist %RCD_OUTPUT%\LICENSE del %RCD_OUTPUT%\LICENSE
if exist %RCD_OUTPUT%\THIRD_PARTY_NOTICES.md del %RCD_OUTPUT%\THIRD_PARTY_NOTICES.md
for %%F in (Readme.txt Readme_en.txt Readme_ru.txt LICENSE THIRD_PARTY_NOTICES.md) do if exist %RCD_OUTPUT%\%%F goto READMEFAIL
copy Readme_en.txt %RCD_OUTPUT%\Readme_en.txt >nul
if errorlevel 1 goto READMEFAIL
copy Readme_ru.txt %RCD_OUTPUT%\Readme_ru.txt >nul
if errorlevel 1 goto READMEFAIL
copy LICENSE %RCD_OUTPUT%\LICENSE >nul
if errorlevel 1 goto READMEFAIL
copy THIRD_PARTY_NOTICES.md %RCD_OUTPUT%\THIRD_PARTY_NOTICES.md >nul
if errorlevel 1 goto READMEFAIL
if not exist %RCD_OUTPUT%\Readme_en.txt goto READMEFAIL
if not exist %RCD_OUTPUT%\Readme_ru.txt goto READMEFAIL
if not exist %RCD_OUTPUT%\LICENSE goto READMEFAIL
if not exist %RCD_OUTPUT%\THIRD_PARTY_NOTICES.md goto READMEFAIL

rem Install.exe expects the standard RetroCD.exe name. Preserve the
rem familiar diagnostic CLI name as an alias, without another compile.
if not "%RCD_DIAG_BUILD%"=="1" goto APPPASS
copy /b %RCD_OUTPUT%\RetroCD.exe %RCD_OUTPUT%\RetroCD_diag.exe >nul
if errorlevel 1 goto UFAIL
if not exist %RCD_OUTPUT%\RetroCD_diag.exe goto UFAIL
:APPPASS
echo Applications built.>BLD\APPS.OK
echo APPLICATION BUILD OK
goto END
:UFAIL
echo ERROR: RetroCD.exe build failed.
goto FAIL
:IFAIL
echo ERROR: Install.exe build failed.
goto FAIL
:XFAIL
echo ERROR: Uninstall.exe build failed.
goto FAIL
:READMEFAIL
echo ERROR: Could not copy readmes or license/third-party notices.
goto FAIL
:NOHEADERS
echo ERROR: C:\98DDK\INC\WIN98 headers not found.
goto FAIL
:WRONGDIR
echo ERROR: Run BUILD.BAT from the RetroCD source directory.
goto DONE
:FAIL
for %%F in (RetroCD.exe RetroCD_diag.exe Install.exe Uninstall.exe) do if exist %RCD_OUTPUT%\%%F del %RCD_OUTPUT%\%%F
echo APPLICATION BUILD FAIL - DO NOT INSTALL.
:END
for %%F in (RETROCD.OBJ RCDPLAYER.OBJ INSTALL.OBJ UNINSTALL.OBJ) do if exist %%F del %%F
:DONE
set RCD_USER_DEFINES=
