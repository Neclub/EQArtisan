@echo off
rem Builds the app and packages it as dist\EQArtisansPrizeTracker-<version>.msi.
rem The version comes from the project() line in CMakeLists.txt.
setlocal

set "WIX_VERSION=7.0.1"
cd /d "%~dp0"

call build.bat || exit /b 1

where wix >nul 2>nul || set "PATH=%USERPROFILE%\.dotnet\tools;%PATH%"
where wix >nul 2>nul || (
    echo WiX not found. Run: dotnet tool install --global wix --version %WIX_VERSION%
    exit /b 1
)
wix eula accept wix7 >nul || exit /b 1
wix extension add -g WixToolset.UI.wixext/%WIX_VERSION% >nul || exit /b 1

set "VERSION="
for /f "tokens=3" %%v in ('findstr /r /c:"^project(.* VERSION " CMakeLists.txt') do set "VERSION=%%v"
if "%VERSION%"=="" (
    echo Could not read the version from CMakeLists.txt.
    exit /b 1
)

if not exist dist mkdir dist
set "MSI=dist\EQArtisansPrizeTracker-%VERSION%.msi"

wix build installer\Package.wxs ^
    -ext WixToolset.UI.wixext/%WIX_VERSION% ^
    -arch x64 ^
    -pdbtype none ^
    -d ProductVersion=%VERSION% ^
    -d BuildDir="%CD%\build" ^
    -d SourceDir="%CD%" ^
    -o "%MSI%" || exit /b 1

echo.
echo Installer finished: %MSI%
endlocal
