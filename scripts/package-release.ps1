param(
    [string]$BuildDir = "$PSScriptRoot\..\build-x86\RelWithDebInfo",
    [string]$OutDir = "$PSScriptRoot\..\build-x86\package-offline",
    [string]$FfmpegSourceDir = "$PSScriptRoot\..\build-ffmpeg\ffmpeg-9.0.1"
)

$ErrorActionPreference = 'Stop'
$BuildDir = [IO.Path]::GetFullPath($BuildDir)
$OutDir = [IO.Path]::GetFullPath($OutDir)
$FfmpegSourceDir = [IO.Path]::GetFullPath($FfmpegSourceDir)
$ffmpegCommit = 'bf1b838f2ab88b4f8fd83443325c782ea0e0f7fa'
$msysRoot = 'C:\msys64'
$required = @(
    'dsee_offline_gui.exe',
    'dsee_offline_graph.exe',
    'ffmpeg.exe',
    'ffprobe.exe',
    'libwinpthread-1.dll'
)
$expected = @($required) + @(
    'README.md',
    'THIRD-PARTY.txt',
    'FFmpeg-COPYING.LGPLv2.1',
    'FFmpeg-COPYING.LGPLv3',
    'FFmpeg-LICENSE.md',
    'ffmpeg-9.0.1-source.tar.gz',
    'build-ffmpeg-dsee.ps1',
    'winpthreads-COPYING.txt'
)

foreach ($name in $required) {
    $source = Join-Path $BuildDir $name
    if (!(Test-Path -LiteralPath $source -PathType Leaf)) {
        throw "Missing required runtime file: $source"
    }
}

$ffmpeg = Join-Path $BuildDir 'ffmpeg.exe'
$versionInfo = @(& $ffmpeg -version 2>&1)
if ($LASTEXITCODE -ne 0 -or $versionInfo[0] -notmatch '^ffmpeg version n?9\.0\.1(?:\s|$)' -or
        ($versionInfo -join ' ') -match '--enable-(?:gpl|nonfree)\b') {
    throw 'Expected the project-built LGPL FFmpeg 9.0.1 runtime. Rebuild it with scripts/build-ffmpeg-dsee.ps1.'
}
$muxers = (& $ffmpeg -hide_banner -muxers 2>&1 | Out-String)
$muxerExitCode = $LASTEXITCODE
if ($muxerExitCode -ne 0 -or $muxers -notmatch '(?m)^\s*E\s+flac\s') {
    throw "Bundled FFmpeg must support FLAC output (muxer); rebuild it with scripts/build-ffmpeg-dsee.ps1."
}

$decoders = (& $ffmpeg -hide_banner -decoders 2>&1 | Out-String)
if ($LASTEXITCODE -ne 0 -or $decoders -notmatch '(?m)^\s*A\S*\s+opus\s' -or $decoders -notmatch '(?m)^\s*A\S*\s+mp3(?:float)?\s') {
    throw "Bundled FFmpeg must support Opus and MP3 decoding; rebuild it with scripts/build-ffmpeg-dsee.ps1."
}
$demuxers = (& $ffmpeg -hide_banner -demuxers 2>&1 | Out-String)
if ($LASTEXITCODE -ne 0 -or $demuxers -notmatch '(?m)^\s*D\s+ogg\s' -or $demuxers -notmatch '(?m)^\s*D\s+matroska,webm\s' -or $demuxers -notmatch '(?m)^\s*D\s+mp3\s') {
    throw "Bundled FFmpeg must support Ogg, WebM and MP3 input; rebuild it with scripts/build-ffmpeg-dsee.ps1."
}

$sourceCommit = & git -C $FfmpegSourceDir rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $sourceCommit -ne $ffmpegCommit) {
    throw "FFmpeg source must be the official n9.0.1 commit in $FfmpegSourceDir."
}
& git -C $FfmpegSourceDir diff --quiet HEAD --
if ($LASTEXITCODE -ne 0) { throw 'The FFmpeg source checkout must have no tracked modifications.' }

$pthread = Join-Path $BuildDir 'libwinpthread-1.dll'
$msysPthread = Join-Path $msysRoot 'mingw64\bin\libwinpthread-1.dll'
$pthreadLicense = Join-Path $msysRoot 'mingw64\share\licenses\libwinpthread\COPYING'
if (!(Test-Path -LiteralPath $pthreadLicense -PathType Leaf) -or
        !(Test-Path -LiteralPath $msysPthread -PathType Leaf) -or
        (Get-FileHash -LiteralPath $pthread).Hash -ne (Get-FileHash -LiteralPath $msysPthread).Hash) {
    throw 'The packaged libwinpthread DLL and license must come from the same MSYS2 installation.'
}
$pthreadPackage = & (Join-Path $msysRoot 'usr\bin\pacman.exe') -Q mingw-w64-x86_64-libwinpthread
if ($LASTEXITCODE -ne 0) { throw 'Cannot identify the MSYS2 libwinpthread package.' }

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$extras = Get-ChildItem -LiteralPath $OutDir -Force | Where-Object { $_.PSIsContainer -or $_.Name -notin $expected }
if ($extras) {
    $names = ($extras.Name | Sort-Object) -join ', '
    throw "Output directory contains unexpected files. Move them first: $names"
}

foreach ($name in $required) {
    Copy-Item -LiteralPath (Join-Path $BuildDir $name) -Destination $OutDir -Force
}
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\README.md') -Destination $OutDir -Force
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'build-ffmpeg-dsee.ps1') -Destination $OutDir -Force
foreach ($name in 'COPYING.LGPLv2.1','COPYING.LGPLv3','LICENSE.md') {
    Copy-Item -LiteralPath (Join-Path $FfmpegSourceDir $name) -Destination (Join-Path $OutDir "FFmpeg-$name") -Force
}
Copy-Item -LiteralPath $pthreadLicense -Destination (Join-Path $OutDir 'winpthreads-COPYING.txt') -Force
$sourceArchive = Join-Path $OutDir 'ffmpeg-9.0.1-source.tar.gz'
& git -C $FfmpegSourceDir archive --format=tar.gz --prefix=ffmpeg-9.0.1/ "--output=$sourceArchive" $ffmpegCommit
if ($LASTEXITCODE -ne 0) { throw 'Could not archive the corresponding FFmpeg source.' }

@"
FFmpeg 9.0.1
The bundled FFmpeg and FFprobe are separate executables built from FFmpeg.
They are distributed under LGPL version 2.1 or later. See the FFmpeg license files.
Project website: https://ffmpeg.org/
Upstream Git: https://git.ffmpeg.org/ffmpeg.git
Source commit: $ffmpegCommit (n9.0.1)
The corresponding source is in ffmpeg-9.0.1-source.tar.gz.
The configure options and build commands are in build-ffmpeg-dsee.ps1.
$($versionInfo[1])

MinGW-w64 winpthreads
MSYS2 package: $pthreadPackage
See winpthreads-COPYING.txt for the license and copyright notices.
Project website: https://www.mingw-w64.org/
Package source: https://packages.msys2.org/base/mingw-w64-winpthreads
"@ | Set-Content -LiteralPath (Join-Path $OutDir 'THIRD-PARTY.txt') -Encoding utf8

$actual = @(Get-ChildItem -LiteralPath $OutDir -File | Select-Object -ExpandProperty Name | Sort-Object)
$wanted = @($expected | Sort-Object)
if (Compare-Object $wanted $actual) {
    throw 'Package verification failed: output file list differs from the expected runtime set.'
}

Write-Output "Packaged runtime: $OutDir"
$actual
