$ErrorActionPreference = 'Stop'
$root = if ($PSScriptRoot) { $PSScriptRoot } else { (Get-Location).Path }
Push-Location -LiteralPath $root
try {
    foreach ($file in @('dist/MakeMyEffect.exe','dist/MakeMyEffectCheck.exe','README.md','LICENSE','AUTHORS.txt')) {
        if (!(Test-Path -LiteralPath $file -PathType Leaf)) { throw "Required release file missing: $file" }
    }
    $temporary = New-Item -ItemType Directory -Force -Path ('build/package-' + [guid]::NewGuid().ToString('N'))
    $release = New-Item -ItemType Directory -Path (Join-Path $temporary.FullName 'MakeMyEffect')
    $source = New-Item -ItemType Directory -Path (Join-Path $release.FullName 'Source')
    $copies = @('dist/MakeMyEffect.exe','dist/MakeMyEffectCheck.exe','LICENSE','AUTHORS.txt')
    Copy-Item -LiteralPath $copies -Destination $release.FullName
    $instructions = Get-Content -Raw -Encoding UTF8 -LiteralPath 'README.md'
    [IO.File]::WriteAllText((Join-Path $release.FullName 'Start-here.ko.txt'),$instructions,[Text.UTF8Encoding]::new($true))
    Copy-Item -LiteralPath 'src','third_party' -Destination $source.FullName -Recurse
    Copy-Item -LiteralPath 'README.md','LICENSE','AUTHORS.txt','build.ps1','package.ps1' -Destination $source.FullName
    Compress-Archive -LiteralPath $release.FullName -DestinationPath 'dist/MakeMyEffect-win-x64.zip' -Force
    Get-Item -LiteralPath 'dist/MakeMyEffect-win-x64.zip' | Select-Object FullName,Length
} finally { Pop-Location }