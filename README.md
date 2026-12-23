# DSEE HX 离线升频

<img src="assets/dsee-hx-icon.png" alt="DSEE HX 离线升频图标" width="72">

Windows 离线音频升频工具。通过 Sony Music Center 的 DSEE HX 滤镜处理音频，输出
FLAC、WAV 或 ALAC。双击即可使用。

## 安装与运行

在 Windows 11 x64 上解压整个 ZIP 到可写目录。安装 **32 位 Sony Music Center for PC**
（已测 2.7.3 和 2.7.4），并安装
[Microsoft Visual C++ v14 Redistributable（x86）](https://aka.ms/vc14/vc_redist.x86.exe) 后，
双击 `dsee_offline_gui.exe`。离线转换使用本机的 Sony DSEE HX 组件，无需启动 Music Center 播放。

程序会检查默认位置和 Windows 中登记的安装位置。若需指定其他目录，在「文件 → Music Center 安装目录」选择包含 `Sony.Earth` 的目录。路径会为当前 Windows 用户保存，可通过「文件 → 自动查找 Music Center」恢复自动查找。

Sony 的 [Music Center 下载页](https://www.sony.com/electronics/support/articles/MC4PC020001)
也会提供较新版本，请留意安装包版本。此发行包随附 FFmpeg、FFprobe 和 MinGW-w64
winpthreads。相应的许可证、FFmpeg 源码和编译脚本位于 ZIP 内，版本信息见 `THIRD-PARTY.txt`。

## 离线 DSEE HX 转换

运行 `dsee_offline_gui.exe`，选择或拖入音频，确认输出位置后点“开始转换”。也可以
一次拖入多个支持的音频文件，或拖入一个文件夹；程序会按顺序批量处理该文件夹
（仅扫描文件夹的第一层，不递归子文件夹）中的音频文件。支持 MP3/AAC/M4A/ALAC/FLAC，
以及包含 Opus 音频的 OPUS/OGG/OGA/WebM 文件。WebM 只取第一个音频流。
当前支持的编码为 MP3、Opus、AAC-LC、ALAC 和 FLAC。成品为双声道无损音频，默认采样率是
输入准备采样率的 2 倍，例如 48 kHz 输入默认输出 96 kHz。可用目标受输入采样率家族
和滤镜支持限制，最大为 4 倍。DSEE 成品不再重采样或抖动。FLAC 和 ALAC（`.m4a`）
为 24 bit 整数，WAV 为 32 bit 浮点。最终封装会尽量从源文件保留通用音频元数据，
例如标题、艺术家、专辑、年份和曲目号；FLAC/ALAC 会尝试复制源文件中的封面图，
WAV 不保存封面图。

MP3 默认使用标签 2 和 24 bit 准备 PCM。根据音频帧的大小判断是否开启 VBR，VBR 文件使用音频包估算平均码率。

Opus 默认按 PCM 标签（16）提交，使用 24 bit 准备 PCM、0 kbps 并关闭 VBR。
手动选择 101 时也使用 0 kbps 并关闭 VBR。手动选择 AAC-LC、MP3 或 WMA 标签时
开启 VBR，使用音频包大小和时长估算码率，排除视频数据。估算不可用时回退到流码率
元数据。可在日志中核对源码率、码率来源和提交参数。自动化可使用现有命令行入口，例如
`.\dsee_offline_gui.exe "输入.webm" "输出.wav" --format-tag 3 --seconds 30`
选择 AAC-LC 标签并处理前 30 秒。标签可选 `auto`、`2`、`3`、`4`、`16`、
`101`，省略时按源文件自动选择。

转换前会测量 prepared PCM 的 sample peak 与 true peak。只有需要防止过载时才
施加固定负增益，目标为不高于 -0.1 dBTP；DSEE 输出仍超限时，会从源文件重新
准备输入并重跑，最多六次。程序写出 `.dsee.json` 以及各阶段 peak
测量日志。增益和 true peak 测量阶段使用 32-bit float；仅在送入 DSEE 前转换为其所需的
整数输入，DSEE 输出也直接保持所选整数位深。窗口转换期间保持响应，并在完成后提供“打开输出位置”。
“输出处理日志”默认关闭；关闭时诊断文件暂存于系统 `%TEMP%\DSEE-Capture` 并在处理后清理。勾选后会保留 `.dsee.json`、peak 和编码日志。DirectShow graph 的诊断记录包含在 `.dsee.json` 中。

批处理运行时可点击“终止批处理”。程序会终止当前外部处理进程，删除当前未完成的
音频成品和对应文档，并停止后续任务；已完成及已跳过的文件保留。

单文件留空输出路径时，音频会写在程序目录下的 `DSEE` 文件夹，文件名为
`原文件名-dsee.flac`（格式选择为 WAV/ALAC 时扩展名相应改变）。随附的 `.dsee.json`、
peak 文本和编码日志会写入平行的 `DSEE-logs` 文件夹。批处理默认写入同一个 `DSEE`
文件夹；如果拖入一个文件夹，则音频写入 `DSEE\拖入的文件夹名`，文档写入
`DSEE-logs\拖入的文件夹名`。如果目标已存在，
批处理遇到已有的目标文件时会直接跳过，不会重复生成副本。源文件达到
176.4 kHz、192 kHz 或更高采样率时也会跳过 DSEE；88.2/96 kHz 仍会正常处理并
按所选目标升频，352.8/384 kHz 目标仅适用于底层 DSEE 接受的 88.2/96 kHz 输入组合。
单文件模式仍可通过指定输出路径重新处理。

离线工具需要以下文件放在同一目录：

- `dsee_offline_gui.exe`
- `dsee_offline_graph.exe`
- 本项目脚本自编译的 `ffmpeg.exe`、`ffprobe.exe` 和 `libwinpthread-1.dll`
- 已正常安装的 32 位 Sony Music Center 及其 `OmgDseeHxFilter.ax`

程序不会修改或替换 Sony 安装目录里的任何文件。命令行兼容入口仍保留：

```powershell
.\dsee_offline_gui.exe input.m4a output.wav --seconds 15
```

命令行根据输出扩展名选择格式。`.flac` 输出 FLAC，`.m4a` 输出 ALAC，`.wav` 输出浮点 WAV。

## 构建与打包

DSEE DirectShow 组件是 32 位，因此 GUI 和图工具使用 Win32 构建。FFmpeg 是
独立进程。升级旧构建时需要用 `scripts/build-ffmpeg-dsee.ps1` 和 MSYS2 MinGW64
重新生成运行文件，以启用 Opus 解码及 Ogg、WebM 输入。

在 Visual Studio 2022 Developer PowerShell 中运行：

```powershell
cmake -S . -B build-x86 -G "Visual Studio 17 2022" -A Win32
cmake --build build-x86 --config RelWithDebInfo --target dsee_offline_gui dsee_offline_graph
powershell -ExecutionPolicy Bypass -File scripts/build-ffmpeg-dsee.ps1
powershell -ExecutionPolicy Bypass -File scripts/package-release.ps1
```

最后一条命令把可运行文件复制到忽略提交的 `build-x86/package-offline` 目录，原有
`dist` 下的音频和日志可以留在原处。仓库及打包结果不包含
Sony 二进制、音乐、抓包、转换成品、日志或本机配置。

## 证据边界

离线 graph 成功、生成 WAV 或协商出 176.4/192 kHz 32-bit PCM，只能证明相应
执行和格式层成立。它们不能单独证明 DSEE 的听感改善、32 位有效信息量，也不能
代替 USB 端点或模拟输出证据。
