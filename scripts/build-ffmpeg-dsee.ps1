param(
    [string]$SourceDir = "$PSScriptRoot\..\build-ffmpeg\ffmpeg-9.0.1",
    [string]$PrefixDir = "$PSScriptRoot\..\build-ffmpeg\runtime-with-ffprobe-mingw64",
    [string]$DeployDir = "$PSScriptRoot\..\build-x86\RelWithDebInfo",
    [int]$Jobs = 4,
    [switch]$ForceRebuild
)

$ErrorActionPreference = 'Stop'
$version = '9.0.1'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$SourceDir = [IO.Path]::GetFullPath($SourceDir)
$PrefixDir = [IO.Path]::GetFullPath($PrefixDir)
$DeployDir = [IO.Path]::GetFullPath($DeployDir)
$msys = 'C:\msys64\msys2_shell.cmd'
if (!(Test-Path $msys)) { throw "MSYS2 shell not found: $msys" }

if (!(Test-Path (Join-Path $SourceDir 'configure'))) {
    New-Item -ItemType Directory -Force -Path (Split-Path $SourceDir) | Out-Null
    & git clone --branch "n$version" --depth 1 https://git.ffmpeg.org/ffmpeg.git $SourceDir
    if ($LASTEXITCODE) { throw "FFmpeg clone failed" }
}
$release = (Get-Content (Join-Path $SourceDir 'RELEASE') -Raw).Trim()
if ($release -ne $version) { throw "Expected FFmpeg $version, found $release" }

$bash = @'
set -euo pipefail
src="$SOURCE_DIR"
prefix="$PREFIX_DIR"
mkdir -p "$prefix"
cd "$src"
if [[ "${FORCE_REBUILD:-0}" == 1 ]]; then make distclean >/dev/null 2>&1 || true; fi
./configure \
  --prefix="$prefix" \
  --target-os=mingw32 --arch=x86_64 --cc=x86_64-w64-mingw32-gcc \
  --disable-autodetect --disable-avdevice --disable-debug --disable-doc \
  --disable-everything --disable-network --disable-shared --disable-stripping \
  --enable-static --enable-avcodec --enable-avfilter --enable-avformat \
  --enable-ffmpeg --enable-ffprobe --enable-swresample \
  --enable-protocol=file,pipe \
  --enable-demuxer=aac,flac,matroska,mov,mp3,ogg,wav \
  --enable-demuxer=image2 \
  --enable-muxer=null --enable-muxer=pcm_f32le --enable-muxer=pcm_s16le \
  --enable-muxer=pcm_s24le --enable-muxer=pcm_s32le --enable-muxer=wav \
  --enable-muxer=flac,mov,ipod \
  --enable-muxer=image2 \
  --enable-decoder=aac,alac,flac,mjpeg,mp3,mp3float,opus,pcm_f32le,pcm_s16le,pcm_s24le,pcm_s32le \
  --enable-encoder=alac,flac,pcm_f32le,pcm_s16le,pcm_s24le,pcm_s32le \
  --enable-filter=aformat,aresample,channelmap,pan,ebur128,volume \
  --enable-parser=aac,flac,mpegaudio,opus
make -j"${JOBS:-4}"
make install
'@

function BashPath([string]$p) {
    $full = [IO.Path]::GetFullPath($p)
    '/' + $full.Substring(0,1).ToLowerInvariant() + ($full.Substring(2) -replace '\\','/')
}
[Environment]::SetEnvironmentVariable('SOURCE_DIR', (BashPath $SourceDir), 'Process')
[Environment]::SetEnvironmentVariable('PREFIX_DIR', (BashPath $PrefixDir), 'Process')
[Environment]::SetEnvironmentVariable('JOBS', $Jobs.ToString(), 'Process')
[Environment]::SetEnvironmentVariable('FORCE_REBUILD', $(if($ForceRebuild){'1'}else{'0'}), 'Process')
$encoded = [Convert]::ToBase64String([Text.Encoding]::UTF8.GetBytes($bash))
$cmd = "echo $encoded | base64 -d | bash"
& $msys -mingw64 -defterm -no-start -use-full-path -here -shell bash -lc $cmd
if ($LASTEXITCODE) { throw "FFmpeg build failed with exit code $LASTEXITCODE" }

$bin = Join-Path $PrefixDir 'bin'
foreach ($name in 'ffmpeg.exe','ffprobe.exe') { if (!(Test-Path (Join-Path $bin $name))) { throw "Missing installed tool: $name" } }
# The static build still needs MinGW's pthread shim for FFmpeg's w32threads.
$pthread = 'C:\msys64\mingw64\bin\libwinpthread-1.dll'
if (!(Test-Path $pthread)) { throw "Missing MinGW runtime dependency: $pthread" }
Copy-Item $pthread (Join-Path $bin 'libwinpthread-1.dll') -Force
$null = New-Item -ItemType Directory -Force -Path $DeployDir
Copy-Item (Join-Path $bin 'ffmpeg.exe'), (Join-Path $bin 'ffprobe.exe'), (Join-Path $bin 'libwinpthread-1.dll') $DeployDir -Force
Write-Output "version:$version"
Write-Output "source:$SourceDir"
Write-Output "prefix:$PrefixDir"
Write-Output "deploy:$DeployDir"
Write-Output (& (Join-Path $bin 'ffmpeg.exe') -version | Select-Object -First 1)
