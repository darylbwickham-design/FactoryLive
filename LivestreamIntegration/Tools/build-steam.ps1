param(
    [Parameter(Mandatory)][string] $Project,
    [Parameter(Mandatory)][string] $Engine,
    [Parameter(Mandatory)][string] $BuildDirectory,
    [Parameter(Mandatory)][string] $SlateLibraries
)
$ErrorActionPreference = 'Stop'
$source = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$projectPath = (Resolve-Path -LiteralPath $Project).Path
$sdkMods = (Resolve-Path -LiteralPath (Join-Path (Split-Path $projectPath) 'Mods')).Path
$target = Join-Path $sdkMods 'LivestreamIntegration'
$legacy = Join-Path $sdkMods 'FactoryLive'
$work = [IO.Path]::GetFullPath($BuildDirectory)
$candidate = Join-Path $work 'candidate'
$backup = Join-Path $work 'original-sdk-plugin'
$builder = (Resolve-Path -LiteralPath (Join-Path $Engine 'Engine/Build/BatchFiles/Build.bat')).Path
if ((Test-Path -LiteralPath $work) -or (Test-Path -LiteralPath $target)) {
    throw 'Use a new build directory and a starter project without an existing Mods/LivestreamIntegration.'
}
if (Test-Path -LiteralPath $legacy) {
    if (((Get-Item -LiteralPath $legacy).Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        (Resolve-Path -LiteralPath $legacy).Path -ne $legacy) { throw 'Unexpected SDK plugin location.' }
}
New-Item -ItemType Directory -Path $candidate | Out-Null
foreach ($entry in 'Source', 'Config', 'LivestreamIntegration.uplugin') {
    Copy-Item -LiteralPath (Join-Path $source $entry) -Destination $candidate -Recurse
}
$rules = Join-Path $candidate 'Source/FactoryLive/FactoryLive.Build.cs'
$imports = foreach ($name in 'Slate', 'SlateCore') {
    $lib = (Resolve-Path -LiteralPath (Join-Path $SlateLibraries "$name.lib")).Path
    '        PublicAdditionalLibraries.Add(@"' + $lib + '");'
}
(Get-Content -Raw -LiteralPath $rules).Replace('        PCHUsage', ($imports -join "`r`n") + "`r`n        PCHUsage") |
    Set-Content -LiteralPath $rules -Encoding utf8NoBOM
$oldModulePath = $env:PSModulePath
if (Test-Path -LiteralPath $legacy) { Move-Item -LiteralPath $legacy -Destination $backup }
try {
    Move-Item -LiteralPath $candidate -Destination $target
    # The starter project's stock Wwise pre-build step invokes Windows PowerShell.
    $env:PSModulePath = (Join-Path $env:SystemRoot 'System32/WindowsPowerShell/v1.0/Modules') + ';' + $oldModulePath
    & $builder FactoryGameSteam Win64 Shipping "-Project=$projectPath" -EnablePlugins=LivestreamIntegration -Module=FactoryLive -NoHotReload -NoUBTMakefiles -DisableAdaptiveUnity -NoUBA -MaxParallelActions=2 "-Log=$work/UnrealBuildTool.log"
    if ($LASTEXITCODE -ne 0) { throw "UnrealBuildTool exited with code $LASTEXITCODE" }
    $dll = Join-Path $target 'Binaries/Win64/FactoryGameSteam-FactoryLive-Win64-Shipping.dll'
    Copy-Item -LiteralPath $dll -Destination $work
} finally {
    $env:PSModulePath = $oldModulePath
    if (Test-Path -LiteralPath $target) { Move-Item -LiteralPath $target -Destination $candidate }
    if (Test-Path -LiteralPath $backup) { Move-Item -LiteralPath $backup -Destination $legacy }
}
