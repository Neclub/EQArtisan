@echo off
rem Builds EQ Artisan's Prize Tracker with MSVC, Ninja and vcpkg.
setlocal

if "%VCPKG_ROOT%"=="" set "VCPKG_ROOT=%USERPROFILE%\vcpkg"

set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    echo Could not find vcvars64.bat. Install Visual Studio 2022 with the C++ workload.
    exit /b 1
)
call "%VCVARS%" >nul

rem CMake and Ninja may have been installed with "py -3 -m pip install --user cmake ninja".
where cmake >nul 2>nul || set "PATH=%APPDATA%\Python\Python314\Scripts;%PATH%"
where cmake >nul 2>nul || (
    echo CMake not found. Run: py -3 -m pip install --user cmake ninja
    exit /b 1
)

cd /d "%~dp0"
cmake --preset release || exit /b 1
cmake --build --preset release || exit /b 1

echo.
echo Build finished: build\EQArtisansPrizeTracker.exe
endlocal
