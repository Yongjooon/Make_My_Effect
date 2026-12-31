param(
    [string]$CompilerBin = '',
    [switch]$ObjectsOnly
)
$ErrorActionPreference = 'Stop'
$projectRoot = if ($PSScriptRoot) { $PSScriptRoot } else { (Get-Location).Path }
if ($CompilerBin) {
    $compilerPath = (Resolve-Path -LiteralPath $CompilerBin).Path
    $cc = Join-Path $compilerPath 'gcc.exe'
    $cxx = Join-Path $compilerPath 'g++.exe'
} else {
    $cc = (Get-Command gcc.exe -ErrorAction Stop).Source
    $cxx = (Get-Command g++.exe -ErrorAction Stop).Source
}
function Invoke-Compiler([string]$Path, [string[]]$CompilerArguments) {
    & $Path @CompilerArguments
    if ($LASTEXITCODE -ne 0) { throw "Compiler failed with exit code $LASTEXITCODE" }
}
Push-Location -LiteralPath $projectRoot
try {
    New-Item -ItemType Directory -Force -Path 'build','dist' | Out-Null
    $buildScript = Get-Item -LiteralPath 'build.ps1'
    $flags = @('-std=c++20','-DNDEBUG','-DUNICODE','-D_UNICODE','-DWINVER=0x0A00',
               '-D_WIN32_WINNT=0x0A00','-DNOMINMAX','-ffunction-sections','-fdata-sections',
               '-Wall','-Wextra','-Ithird_party/asio','-Ithird_party/json',
               '-Ithird_party/nam/simd/a2lite','-Ithird_party/nam/simd/a2full')
    $engineSources = @('third_party/nam/simd/a2lite/nam_a2lite.c','third_party/nam/simd/a2full/nam_a2full.c')
    $engineObjects = @('build/nam_a2lite.o','build/nam_a2full.o')
    for ($i = 0; $i -lt $engineSources.Count; $i++) {
        $dependencies = @($buildScript, (Get-Item -LiteralPath $engineSources[$i]), (Get-ChildItem -LiteralPath 'third_party/nam/simd' -File -Recurse -Filter '*.h'))
        if (!(Test-Path -LiteralPath $engineObjects[$i]) -or
            ($dependencies | Where-Object { $_.LastWriteTimeUtc -gt (Get-Item -LiteralPath $engineObjects[$i]).LastWriteTimeUtc })) {
            Invoke-Compiler $cc @('-std=c99','-O3','-DNDEBUG','-ffunction-sections','-fdata-sections',
                                  '-c',$engineSources[$i],'-o',$engineObjects[$i])
        }
    }
    $components = if ($ObjectsOnly) {@('capture','rig','asio_host')} else {@('capture','rig','asio_host','preset','ui','ui_draw','ui_actions','diagnostics')}
    $headers = @($buildScript) + @(Get-ChildItem -LiteralPath 'src' -Filter '*.h')
    $sizeOptimized = @('preset','ui','ui_draw','ui_actions')
    foreach ($component in $components) {
        $src = "src/$component.cpp"
        $out = "build/$component.o"
        if (!(Test-Path -LiteralPath $out) -or
            ((Get-Item -LiteralPath $src).LastWriteTimeUtc -gt (Get-Item -LiteralPath $out).LastWriteTimeUtc) -or
            ($headers | Where-Object { $_.LastWriteTimeUtc -gt (Get-Item -LiteralPath $out).LastWriteTimeUtc })) {
            $optimization = if ($component -in $sizeOptimized) {'-Os'} else {'-O3'}
            Invoke-Compiler $cxx ($flags + @($optimization,'-c',$src,'-o',$out))
        }
    }
    if (!$ObjectsOnly) {
        $link = @('-municode','-static','-s','-Wl,--gc-sections')
        Invoke-Compiler $cxx ($link + @('-mwindows','build/ui.o','build/ui_draw.o','build/ui_actions.o','build/preset.o','build/asio_host.o',
            'build/capture.o','build/rig.o') + $engineObjects +
            @('-lcomdlg32','-lole32','-ladvapi32','-lwinmm','-lgdi32','-luser32','-lshell32','-ldwmapi','-o','dist/MakeMyEffect.exe'))
        Invoke-Compiler $cxx ($link + @('build/diagnostics.o','build/preset.o','build/capture.o','build/rig.o') +
            $engineObjects + @('-o','dist/MakeMyEffectCheck.exe'))
        Get-ChildItem -LiteralPath dist -Filter '*.exe' | Select-Object Name,Length
    }
} finally { Pop-Location }