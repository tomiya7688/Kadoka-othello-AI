@echo off
setlocal

set BUILD_DIR=build
set BUILD_TYPE=Release

where cmake >nul 2>nul
if errorlevel 1 (
    echo [ERROR] cmake was not found in PATH.
    exit /b 1
)

where python >nul 2>nul
if errorlevel 1 (
    echo [ERROR] python was not found in PATH. Required by Kadoka rule checker.
    exit /b 1
)

rem Pass CMAKE_BUILD_TYPE at configure time. Single-config generators (Ninja, NMake, MinGW Makefiles)
rem only take the build type from here, while multi-config generators (Visual Studio) ignore it.
rem For multi-config generators CMake prints an "unused variable" warning, which is expected.
cmake -S . -B %BUILD_DIR% -DCMAKE_BUILD_TYPE=%BUILD_TYPE%
if errorlevel 1 exit /b 1

rem Check the generator kind from the cache (CMAKE_CONFIGURATION_TYPES exists only for multi-config generators).
findstr /b /c:"CMAKE_CONFIGURATION_TYPES:" "%BUILD_DIR%\CMakeCache.txt" >nul 2>nul
if not errorlevel 1 (
    echo [INFO] Multi-config generator: building configuration %BUILD_TYPE%.
    goto build
)

rem Single-config generator: the cache must hold the requested build type, otherwise the build would not be Release.
findstr /b /c:"CMAKE_BUILD_TYPE:STRING=%BUILD_TYPE%" "%BUILD_DIR%\CMakeCache.txt" >nul 2>nul
if errorlevel 1 (
    echo [ERROR] Single-config build cache in %BUILD_DIR% is not %BUILD_TYPE%. Delete %BUILD_DIR% and run again.
    exit /b 1
)
echo [INFO] Single-config generator: CMAKE_BUILD_TYPE=%BUILD_TYPE%.

:build
cmake --build %BUILD_DIR% --config %BUILD_TYPE%
if errorlevel 1 exit /b 1

ctest --test-dir %BUILD_DIR% -C %BUILD_TYPE% --output-on-failure
if errorlevel 1 exit /b 1

echo.
echo Build and tests completed successfully.
echo Headless executable is under %BUILD_DIR%\Release or %BUILD_DIR% depending on generator.
endlocal
