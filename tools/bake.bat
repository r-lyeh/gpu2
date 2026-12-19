@rem tools\bake.bat: builds .build\bake.exe (tools\bake.c), which makes the files in assets\ anew from the recipes in library\. `gpu2.exe --bake` calls it when it is needed.
@echo off
cd /d "%~dp0.."
if not exist .build mkdir .build
where cl >nul 2>nul || (
  for /f "usebackq delims=" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -prerelease -property installationPath`) do @call "%%v\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul
  where cl >nul 2>nul || (echo no Visual Studio C++ tools found & exit /b 1)
)
cl /O2 /DNDEBUG /MT /nologo /W0 /utf-8 /D_CRT_SECURE_NO_WARNINGS tools\bake.c 3rd\c2\3rd\mir.c 3rd\c2\3rd\mir-gen.c /Fe:.build\bake.exe /Fo.build\ /link /STACK:16777216
