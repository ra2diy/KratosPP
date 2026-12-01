@if not defined _echo echo off

rem Builds Kratos Release.

rem Ensure we're in correct directory.
cd /D "%~dp0"

rem 工具链 = Build Tools 2022：PlatformToolset=v143 + VCToolsVersion=14.42.34433。
rem 选型（2026-09-09 实测定案）：
rem   - v145/14.51（cl 19.51）：对 YRpp Memory.h 的 DLLCreateArray 参数包模板有解析回归（C3520 必现）→ 排除
rem   - 14.44.35207（cl 19.44）：x86 前端多处 ICE（urlmon/xcharconv/intrin/winspool 轮着崩，
rem     msc1.cpp 1589 行）→ 排除
rem   - 14.42.34433（cl 19.42）：无 openmp 时实测全链路通过 → 本机使用
rem 禁 /openmp：14.42 下 /openmp x86 前端 ICE（Common.cpp 必现）；工程无人用 omp，故关闭。
rem MultiProcessorCompilation=false + /FS（vcxproj）：禁单进程 /MP，且多 cl.exe 共享 vc143.pdb 时写同步。
call run_msbuild /maxCpuCount /consoleloggerparameters:NoSummary /property:Configuration=Release /property:PlatformToolset=v143 /property:VCToolsVersion=14.42.34433 /property:MultiProcessorCompilation=false

