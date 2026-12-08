@if not defined _echo echo off

rem Builds Kratos Release（并行：/MP 多进程编译，速度优先）。
rem 与「编译.bat」唯一差别：MultiProcessorCompilation=true（开启 cl 的 /MP）。
rem
rem 工具链 = Build Tools 2022：PlatformToolset=v143 + VCToolsVersion=14.42.34433（选型同「编译.bat」）。
rem
rem 并行前提（缺一不可，当前均已满足）：
rem   1. vcxproj AdditionalOptions 带 /FS——多 cl.exe 共享 vc143.pdb 时写同步，防 PDB 竞态；
rem   2. run_msbuild 传 -host_arch=x64——32 位 HostX86 cl 前端在超大翻译单元下随机 ICE
rem      （SDK 头 urlmon/winspool/commdlg 轮换报错，历史 C1004/C3688/D8040 现象根因），64 位宿主稳定。
rem 若并行下仍出现「SDK 头随机报错 / C1004 文件尾 / 模板错乱 / ICE」，即并行环境不稳，
rem 回退用「编译.bat」（串行，稳定但慢）。

rem Ensure we're in correct directory.
cd /D "%~dp0"

call run_msbuild /maxCpuCount /consoleloggerparameters:NoSummary /property:Configuration=Release /property:PlatformToolset=v143 /property:VCToolsVersion=14.42.34433 /property:MultiProcessorCompilation=true
