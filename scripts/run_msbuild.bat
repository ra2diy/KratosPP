@if not defined _echo echo off

rem Executes MSBuild found using VS Locator and VS Dev. Cmd. Prompt.

rem Ensure we're in correct directory.
chcp 65001
cd /D "%~dp0"

rem 宿主切 64 位（-host_arch=x64）：32 位 HostX86 cl 前端在 Kratos 超大翻译单元下
rem 随机 ICE（urlmon/winspool/commdlg 等 SDK 头轮换崩，2026-09-09 实测），64 位宿主稳定。
run_vsdevcmd.bat -host_arch=x64 -arch=x86 & cd .. & msbuild %*