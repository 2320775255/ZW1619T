@echo off
rem ============================================================
rem  ZW1619T 一键打包脚本（Windows 免安装运行包）
rem
rem  用法：在已装 Qt6(MSVC) 和 Visual Studio 的本机双击运行本脚本。
rem  路径不符时，可在命令行先用环境变量覆盖：
rem      set QTDIR=D:\Qt\6.11.2\msvc2022_64
rem      set VSVCVARS=D:\VisualStudio2022\Community\VC\Auxiliary\Build\vcvars64.bat
rem
rem  产物：
rem      dist\                     可直接拷贝到别的电脑运行的目录
rem      ZW1619T_portable_x64.zip  便于分发的压缩包
rem ============================================================
setlocal EnableExtensions

set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"

if not defined QTDIR set "QTDIR=D:\Qt\6.11.2\msvc2022_64"
if not defined VSVCVARS set "VSVCVARS=D:\VisualStudio2022\Community\VC\Auxiliary\Build\vcvars64.bat"

set "BUILD=%ROOT%\build_release"
set "DIST=%ROOT%\dist"
set "ZIP=%ROOT%\ZW1619T_portable_x64.zip"

echo [1/5] 检查环境...
if not exist "%QTDIR%\bin\windeployqt.exe" (
    echo 错误：找不到 "%QTDIR%\bin\windeployqt.exe"
    echo       请用  set QTDIR=你的Qt目录  指定后再运行本脚本
    exit /b 1
)
if not exist "%QTDIR%\lib\cmake\Qt6SerialPort\Qt6SerialPortConfig.cmake" (
    echo 错误：%QTDIR% 中缺少 Qt Serial Port 模块
    echo       请先用 Maintenance Tool 安装 Qt Serial Port
    exit /b 1
)
if not exist "%VSVCVARS%" (
    echo 错误：找不到 VS 环境脚本 "%VSVCVARS%"
    echo       请用  set VSVCVARS=vcvars64.bat的完整路径  指定后再运行本脚本
    exit /b 1
)

rem 优先使用 Qt 安装目录自带的 CMake，找不到则用 PATH 中的 cmake
set "CMAKE_EXE="
for %%P in ("%QTDIR%\..\..\Tools\CMake_64\bin\cmake.exe" "%QTDIR%\..\..\Tools\CMake\bin\cmake.exe") do (
    if not defined CMAKE_EXE if exist "%%~P" set "CMAKE_EXE=%%~P"
)
if not defined CMAKE_EXE set "CMAKE_EXE=cmake"

echo [2/5] 初始化 MSVC 编译环境...
call "%VSVCVARS%" >nul
if errorlevel 1 (
    echo 错误：vcvars64.bat 执行失败
    exit /b 1
)

echo [3/5] 配置并构建 Release 版本...
if exist "%BUILD%" rmdir /s /q "%BUILD%"
"%CMAKE_EXE%" -S "%ROOT%" -B "%BUILD%" -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=%QTDIR%" || goto :fail
"%CMAKE_EXE%" --build "%BUILD%" || goto :fail

echo [4/5] 生成免安装运行目录 dist\ ...
if exist "%DIST%" rmdir /s /q "%DIST%"
mkdir "%DIST%"
copy /y "%BUILD%\ZW1619T.exe" "%DIST%\" >nul || goto :fail
copy /y "%ROOT%\README.md" "%DIST%\README.md" >nul
"%QTDIR%\bin\windeployqt.exe" --release --compiler-runtime --no-translations --no-system-d3d-compiler --no-opengl-sw "%DIST%\ZW1619T.exe" || goto :fail

echo [5/5] 压缩为 ZW1619T_portable_x64.zip ...
if exist "%ZIP%" del /q "%ZIP%"
powershell -NoProfile -ExecutionPolicy Bypass -Command "Compress-Archive -Path '%DIST%\*' -DestinationPath '%ZIP%' -Force" || goto :fail

echo.
echo 打包完成：
echo   运行目录: %DIST%
echo   压缩包:   %ZIP%
echo 把 dist 整个文件夹或 zip 拷到目标电脑即可运行（无需安装 Qt）。
exit /b 0

:fail
echo.
echo 打包失败，请查看上面的错误信息。
exit /b 1
