@echo off
setlocal

echo ========================================================
echo   Packaging UEViewer Blender Extension into ZIP
echo ========================================================

cd /d "%~dp0"
set ZIP_NAME=ueviewer_blender_plugin.zip
set BLENDER_EXE=C:\Software\blender-4.2.23-windows-x64\blender.exe

if exist "%BLENDER_EXE%" (
    "%BLENDER_EXE%" --command extension build --source-dir "io_import_scene_ueviewer" --output-dir "."
    if exist "io_import_scene_ueviewer-1.4.0.zip" (
        copy /y "io_import_scene_ueviewer-1.4.0.zip" "%ZIP_NAME%" >nul
    ) else if exist "io_import_scene_ueviewer-1.3.0.zip" (
        copy /y "io_import_scene_ueviewer-1.3.0.zip" "%ZIP_NAME%" >nul
    ) else if exist "io_import_scene_ueviewer-1.2.0.zip" (
        copy /y "io_import_scene_ueviewer-1.2.0.zip" "%ZIP_NAME%" >nul
    ) else if exist "io_import_scene_ueviewer-1.1.0.zip" (
        copy /y "io_import_scene_ueviewer-1.1.0.zip" "%ZIP_NAME%" >nul
    )
) else (
    if exist "%ZIP_NAME%" del "%ZIP_NAME%"
    powershell -Command "Compress-Archive -Path 'io_import_scene_ueviewer\*' -DestinationPath '%ZIP_NAME%'"
)

if exist "%ZIP_NAME%" (
    echo.
    echo [SUCCESS] Package created: %ZIP_NAME%
    echo You can install it in Blender 4.2+ via:
    echo   Edit ^> Preferences ^> Get Extensions ^> Dropdown Menu [top-right] ^> Install from Disk...
) else (
    echo [ERROR] Failed to create package.
)
