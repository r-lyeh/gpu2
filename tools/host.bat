@rem tools\host.bat: the ticket channel's server (src/serve.c, docs/README.md). Leave it open in a terminal. Each round: make (not after a plain restart), run gpu2.exe --serve --headless (no window), wait a second, repeat.
@rem   - the `build` ticket command makes gpu2.exe exit with code 4: the next round rebuilds and starts it again (the build's result goes to out\build_status.txt for the ticket)
@rem   - `restart`, `model` and `heightmap` exit with code 3: the next round starts it again without a build (a ticket that needs new code says `build`)
@rem   - exit code 0 (the `quit` command) stops the loop; any other code besides 3 and 4 is a crash: the ticket that was running is renamed out\NAME.crashed and the next round goes on
@rem   - extra arguments go to gpu2.exe (host.bat --novsync, or --debug)
@echo off
cd /d "%~dp0.."
if not exist out mkdir out
set RC=
if exist out\build_status.txt del out\build_status.txt
:loop
if "%RC%"=="3" goto run
call Make.bat > out\build.log 2>&1 <nul
set BUILD=%ERRORLEVEL%
if "%RC%"=="4" >out\build_status.txt echo %BUILD%
if not "%BUILD%"=="0" type out\build.log
if not exist gpu2.exe (echo no gpu2.exe: fix the build, then run host.bat again & exit /b 1)
:run
gpu2.exe --serve --headless %*
set RC=%ERRORLEVEL%
if "%RC%"=="0" exit /b 0
if not "%RC%"=="3" if not "%RC%"=="4" (
  echo gpu2.exe exited with code %RC%
  if exist out\build_status.txt del out\build_status.txt
  for %%f in (out\*.run) do move /y "%%f" "out\%%~nf.crashed" >nul
)
timeout /t 1 /nobreak >nul
goto loop
