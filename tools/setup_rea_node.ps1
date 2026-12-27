#Requires -Version 5.1
[CmdletBinding()]
param([string]$Root = '')

$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrWhiteSpace($Root)) {
    $scriptDirectory = Split-Path -Parent $PSCommandPath
    if ([string]::IsNullOrWhiteSpace($scriptDirectory)) {
        throw 'Passez -Root explicitement.'
    }
    $Root = Join-Path $scriptDirectory '..\.tools'
}
$Root = [System.IO.Path]::GetFullPath($Root)
$version = 'v24.22.1'
$name = "node-$version-win-x64.zip"
$downloads = Join-Path $Root 'downloads'
$destination = Join-Path $Root 'node-24.22.1'
New-Item -ItemType Directory -Force -Path $downloads | Out-Null
$archive = Join-Path $downloads $name

if (-not (Test-Path $archive)) {
    Invoke-WebRequest -Uri "https://nodejs.org/dist/$version/$name" -OutFile $archive
}
$expected = 'd2046d28c2c3dcd211ac5145c0bf30e2047ef9dfb306693c8c6e2eccd8b95fa5'
$actual = (Get-FileHash $archive -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actual -ne $expected) {
    throw "SHA-256 Node.js invalide: $actual"
}
if (-not (Test-Path $destination)) {
    Expand-Archive -Path $archive -DestinationPath $destination
}
$node = Join-Path $destination "node-$version-win-x64\node.exe"
if (-not (Test-Path $node)) {
    throw "node.exe introuvable: $node"
}
& $node --version
Write-Host "NODE_HOME=$(Split-Path -Parent $node)"
