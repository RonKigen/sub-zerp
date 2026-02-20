@echo off
echo Building Sub Zero Native Engine...

REM Set build directory
set BUILD_DIR=native\build

REM Create build directory
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

cd "%BUILD_DIR%"

REM Configure CMake for Windows
cmake .. -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release

REM Build the project
cmake --build . --config Release

REM Copy the DLL to the appropriate location
if exist "Release\subtitle_engine.dll" (
    echo Copying native library...
    if not exist "..\..\windows\runner" mkdir "..\..\windows\runner"
    copy "Release\subtitle_engine.dll" "..\..\windows\runner\"
    echo Native engine built successfully!
) else (
    echo Build failed! subtitle_engine.dll not found.
    exit /b 1
)

cd ..\..

echo Build completed!