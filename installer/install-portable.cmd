@echo off
rem ===========================================================================
rem  ScreenTime portable installer
rem
rem  Use this when ScreenTimeSetup-*.exe fails with
rem  "setup cannot create the folder ... error 5: access denied"
rem  (that error comes from the installer's own bootstrap unpacking into
rem   %TEMP%; this script needs no temp folder at all).
rem
rem  Usage: unzip the portable zip somewhere, then double-click this file.
rem         It copies gl\ soft\ and the launchers to %LOCALAPPDATA%\ScreenTime,
rem         registers autostart and starts the app.
rem ===========================================================================
setlocal
set "SRC=%~dp0"
set "DST=%LOCALAPPDATA%\ScreenTime"

echo.
echo   Source : %SRC%
echo   Target : %DST%
echo.

if not exist "%DST%" mkdir "%DST%" || goto :fail

if exist "%SRC%gl"   xcopy /E /I /Y "%SRC%gl"   "%DST%\gl\"   >nul || goto :fail
if exist "%SRC%soft" xcopy /E /I /Y "%SRC%soft" "%DST%\soft\" >nul || goto :fail
copy /Y "%SRC%ScreenTime.exe" "%DST%\" >nul || goto :fail
if exist "%SRC%mediaprobe.exe" copy /Y "%SRC%mediaprobe.exe" "%DST%\" >nul
if exist "%SRC%httpget.exe"    copy /Y "%SRC%httpget.exe"    "%DST%\" >nul

reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Run" /v ScreenTime ^
        /t REG_SZ /d "\"%DST%\ScreenTime.exe\" --config \"%DST%\config.dat\"" /f >nul

echo   Installed. Starting ScreenTime...
start "" "%DST%\ScreenTime.exe"
echo   Done. (autostart registered; delete the Run key to remove it)
echo.
pause
exit /b 0

:fail
echo.
echo   FAILED. Nothing was started. Check the path above and try running
echo   this file as your normal user (double-click, no "run as admin").
echo.
pause
exit /b 1
