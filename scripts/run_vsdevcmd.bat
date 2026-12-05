@if not defined _echo echo off

rem Finds and starts Visual Studio Developer Command Prompt using VS Locator.
rem https://github.com/microsoft/vswhere/wiki/Start-Developer-Command-Prompt

rem Ensure we're in correct directory.
chcp 65001
cd /D "%~dp0"

rem 限定 17 系（VS2022 / Build Tools 2022）：本机 VS18 自带 MSVC 14.44 残缺（缺 x86 桌面库），
rem 完整工具链在 Build Tools 2022 下。-latest 会按版本号选中 18，故用 -version 窗锁 17 系。
for /f "usebackq delims=" %%i in (`vswhere.exe -products * -version "[17.0,18.0)" -latest -property installationPath`) do (
  if exist "%%i\Common7\Tools\vsdevcmd.bat" (
    call "%%i\Common7\Tools\vsdevcmd.bat" %*
    exit /b
  )
)

echo VS Locator is unable to locate Visual Studio Developer Command Prompt. Ensure you have VS or VS Build Tools installed.
exit /b 2
