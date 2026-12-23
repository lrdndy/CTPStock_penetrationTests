@echo off
setlocal
cd /d "%~dp0"

if not exist sdk\win64\soptthosttraderapi_se.dll (
  echo ERROR: Missing sdk\win64\soptthosttraderapi_se.dll
  echo Copy the Windows x64 v3.7.5_CP_20251125 DLL from the vendor SDK package into sdk\win64.
  exit /b 1
)
if not exist sdk\win64\soptthostmduserapi_se.dll (
  echo ERROR: Missing sdk\win64\soptthostmduserapi_se.dll
  echo Copy the Windows x64 v3.7.5_CP_20251125 DLL from the vendor SDK package into sdk\win64.
  exit /b 1
)

rem Locate CMake: prefer PATH, else Visual Studio's bundled CMake via vswhere.
set "CTP_CMAKE=cmake"
where cmake >nul 2>nul
if not errorlevel 1 goto cmake_found
set "CTP_VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "CTP_VS_ROOT="
if exist "%CTP_VSWHERE%" for /f "usebackq tokens=*" %%i in (`"%CTP_VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "CTP_VS_ROOT=%%i"
if defined CTP_VS_ROOT set "CTP_CMAKE=%CTP_VS_ROOT%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
if not exist "%CTP_CMAKE%" (
  echo ERROR: CMake not found. Install Visual Studio Desktop development with C++ and CMake tools.
  exit /b 1
)
:cmake_found

"%CTP_CMAKE%" -S . -B build -A x64
if errorlevel 1 exit /b 1
"%CTP_CMAKE%" --build build --config Release --parallel 2
if errorlevel 1 exit /b 1

echo.
echo BUILD OK: build\bin\ctp_stock_connect.exe  +  build\bin\ctp_long_vol.exe
echo Next: build\bin\ctp_stock_connect.exe --test connect --secrets config\client_xxx.local.ini
exit /b 0
