@cd /d "%~dp0"
@if     "%1"=="tidy"    del /Q *.exe *.obj *.pdb *.ilk *.dll *.lib *.exp test_scal.tmp >nul 2>nul & rd /q /s .build >nul 2>nul & exit /b
@if     "%1"=="release" %0 /Ox /Oy /MT /DNDEBUG /GL /GF
@if     "%1"=="shaders" python tools\shaders.py & exit /b
@if     "%1"=="shots"   "%~f0" --shots
@if     "%1"=="--shots" call "%~f0" && gpu2.exe --shots & exit /b
@if     "%1"=="run"     copy /y gpu2.exe gpu3.exe >nul 2>nul & gpu3 %2 %3 %4 %5 %6 %7 %8 %9 & del gpu3.exe & exit /b

@rem Detect platform target (x86, x64 or arm64). We'll use the Developer Prompt's if we're in one, else this machine's
@set ARCH=%VSCMD_ARG_TGT_ARCH%
@if "%ARCH%"=="" set ARCH=%PROCESSOR_ARCHITECTURE%
@if defined PROCESSOR_ARCHITEW6432 if "%VSCMD_ARG_TGT_ARCH%"=="" set ARCH=%PROCESSOR_ARCHITEW6432%
@if /i "%ARCH%"=="AMD64" set ARCH=x64
@if /i "%ARCH%"=="ARM64" set ARCH=arm64

@rem Find Visual Studio (via vswhere, which is shipped with it) and set it up for that target
@where cl >nul 2>nul || (
  for /f "usebackq delims=" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -prerelease -property installationPath`) do @call "%%v\VC\Auxiliary\Build\vcvarsall.bat" %ARCH% >nul
  @where cl >nul 2>nul || (echo no Visual Studio C++ tools found & pause & exit /b 1)
)

@if /i "%ARCH%"=="x64" set FLAGS=/arch:AVX
@set WARN=/W3 /wd4244 /wd4267 /wd4305 /wd4996 /D_CRT_SECURE_NO_WARNINGS
@set OPTSIZE=/Gy /Gw /Ob1 && set OPTLINK=/OPT:REF /OPT:ICF
@if not exist .build mkdir .build

@rem the tests: no window, no GPU, no SDL
@if "%1"=="test" (
  cl tests\test.c /std:c11 /utf-8 %WARN% /Fe:test_gpu2.exe /Fo.build\ /nologo || exit /b 1
  test_gpu2.exe
  exit /b
)

@rem SDL3: 3rd\SDL3\%ARCH%\SDL3.dll, linked through its SDL3.lib and copied beside gpu2.exe
@set SDL=3rd\SDL3\%ARCH%\SDL3.lib
@xcopy /d /y /q 3rd\SDL3\%ARCH%\*.dll . >nul

@rem Three translation units: src\planner.c, src\geom.c, src\lights.c - unity builds that include the other files under src\
cl %OPTSIZE% %* src\planner.c src\geom.c src\lights.c /DGPU2_DEMO %FLAGS% /std:c11 /utf-8 %WARN% -I3rd %SDL% /Fe:gpu2.exe /Fo.build\ /nologo /MP /link /SUBSYSTEM:CONSOLE %OPTLINK%
