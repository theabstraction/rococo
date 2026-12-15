@echo off
rem Runs the GR command-line test and captures its output to gen\logs\gr.<config>.log
rem Usage: run-gr-cmd-line.bat [Debug|Release]   (default Debug)
setlocal
set CONFIG=%~1
if "%CONFIG%"=="" set CONFIG=Debug

set ROOT=%~dp0..\..\
set EXE=%ROOT%gen\bin\win64\%CONFIG%\rococo.gr.cmd-line.test.exe
set LOGDIR=%ROOT%gen\logs
set LOG=%LOGDIR%\gr.%CONFIG%.log

if not exist "%EXE%" (
	echo Cannot find %EXE%. Build rococo.gr.cmd-line.test in %CONFIG% first.
	exit /b 1
)

if not exist "%LOGDIR%" mkdir "%LOGDIR%"

pushd "%ROOT%gen\bin\win64\%CONFIG%"
"%EXE%" > "%LOG%" 2>&1
set RESULT=%ERRORLEVEL%
popd

echo Exit code %RESULT%. Log written to %LOG%
exit /b %RESULT%
