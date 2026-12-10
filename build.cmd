@echo off
rem Builds MKT PC with MSVC + Ninja.
rem   build.cmd            window build (RT64)        -> host\build-win\MKTrilogyPC.exe
rem   build.cmd headless   test build (no window)     -> host\build-headless\MKTrilogyPC.exe
rem RecompiledFuncs\ must exist (N64Recomp mkt.toml + RSPRecomp recompspMain.toml). Builds use half the CPU threads.
setlocal
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo Visual Studio with the C++ x64 tools was not found & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set /a JOBS=%NUMBER_OF_PROCESSORS%/2
if %JOBS% LSS 1 set JOBS=1
set "ROOT=%~dp0"
rem N64_TOOLS = the folder with the library checkouts (README, Build); build_local.cmd (not in git) may set it.
if exist "%ROOT%build_local.cmd" call "%ROOT%build_local.cmd"
if not defined N64_TOOLS set "N64_TOOLS=%ROOT%..\..\Tools\N64 tools"
if /i "%1"=="headless" (
  cmake -S "%ROOT%host" -B "%ROOT%host\build-headless" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMKT_RT64=OFF "-DN64_TOOLS=%N64_TOOLS%" || exit /b 1
  cmake --build "%ROOT%host\build-headless" -j %JOBS% || exit /b 1
) else (
  cmake -S "%ROOT%host" -B "%ROOT%host\build-win" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo "-DN64_TOOLS=%N64_TOOLS%" || exit /b 1
  cmake --build "%ROOT%host\build-win" -j %JOBS% || exit /b 1
)
