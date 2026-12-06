# Subadder 构建脚本（自动探测 CMake / JUCE / 构建目录）
# 用法：powershell -ExecutionPolicy Bypass -File .\build.ps1 [-Target SubadderUIPreview] [-Build <目录>] [-Juce D:\JUCE] [-Configuration Release]

param(
    [string]$Target = 'SubadderUIPreview',
    [string]$Build = (Join-Path $PSScriptRoot '.build\subadder'),
    [string]$Juce = '',
    [string]$Configuration = 'Release'
)

$ErrorActionPreference = 'Stop'

function Find-CMake
{
    $candidates = @(
        'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files\Microsoft Visual Studio\18\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files\Microsoft Visual Studio\17\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe',
        'C:\Program Files\CMake\bin\cmake.exe'
    )

    foreach ($c in $candidates)
    {
        if (Test-Path -LiteralPath $c) { return $c }
    }

    $cmd = Get-Command cmake.exe -ErrorAction SilentlyContinue
    if ($null -ne $cmd) { return $cmd.Source }

    return $null
}

function Find-Juce
{
    if ($Juce -ne '' -and (Test-Path -LiteralPath (Join-Path $Juce 'CMakeLists.txt'))) { return $Juce }

    if ($env:SUBBADER_JUCE_DIR -and (Test-Path -LiteralPath (Join-Path $env:SUBBADER_JUCE_DIR 'CMakeLists.txt')))
    {
        return $env:SUBBADER_JUCE_DIR
    }

    foreach ($c in @('D:\_Vst_Self_Discover\JUCE', 'C:\SDKs\JUCE', 'C:\JUCE'))
    {
        if (Test-Path -LiteralPath (Join-Path $c 'CMakeLists.txt')) { return $c }
    }

    return $null
}

$cmake = Find-CMake
if ($null -eq $cmake)
{
    Write-Error 'cmake.exe 没找到：装 VS 的 CMake 组件，或把 cmake 放进 PATH'
    exit 1
}

$juceDir = Find-Juce
if ($null -eq $juceDir)
{
    Write-Error 'JUCE 没找到：用 -Juce <路径> 或环境变量 SUBBADER_JUCE_DIR 指定（目录里要有 CMakeLists.txt）'
    exit 1
}

$src = $PSScriptRoot
$buildPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Build)
$cmakeBuild = $buildPath
$mappedDrive = $null

try
{
    # JUCE 8.0.12's Windows resource generator needs an ASCII output path.
    if ($buildPath -match '[^\x00-\x7F]')
    {
        if (Get-PSDrive -Name S -ErrorAction SilentlyContinue)
        {
            throw 'JUCE 构建需要临时使用 S:，请释放该盘符，或用 -Build 指定纯英文构建路径。'
        }

        New-Item -ItemType Directory -Path $buildPath -Force | Out-Null
        & subst.exe S: $buildPath
        if ($LASTEXITCODE -ne 0)
        {
            throw "无法将构建目录临时映射到 S:（$buildPath）。请检查权限，或用 -Build 指定纯英文构建路径。"
        }
        $mappedDrive = 'S:'
        $cmakeBuild = 'S:/'
    }

    if (-not (Test-Path -LiteralPath (Join-Path $cmakeBuild 'CMakeCache.txt')))
    {
        Write-Host "[configure] $src -> $buildPath  (JUCE: $juceDir)"
        & $cmake -S $src -B $cmakeBuild -G 'Visual Studio 18 2026' -A x64 "-DSUBBADER_JUCE_DIR=$juceDir"
        if ($LASTEXITCODE -ne 0)
        {
            throw "configure 失败（退出码 $LASTEXITCODE）"
        }
    }

    Write-Host "[build] $Configuration / $Target ($buildPath)"
    & $cmake --build $cmakeBuild --config $Configuration --target $Target
    if ($LASTEXITCODE -ne 0)
    {
        throw "编译失败（退出码 $LASTEXITCODE）"
    }

    Write-Host "[ok] $Target ($Configuration)"
}
finally
{
    if ($mappedDrive)
    {
        & subst.exe $mappedDrive /D
        if ($LASTEXITCODE -ne 0) { Write-Warning "无法解除临时映射 $mappedDrive" }
    }
}
