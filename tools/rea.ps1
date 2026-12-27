#Requires -Version 5.1
<#
.SYNOPSIS
    Exécute REA 7.2.0 avec la toolchain locale du projet.
.DESCRIPTION
    Les arguments des fichiers analysés doivent être des chemins absolus.
    Aucun enregistrement MCP global n'est modifié.
#>
[CmdletBinding()]
param([Parameter(ValueFromRemainingArguments=$true)][string[]]$Arguments)

$ErrorActionPreference = 'Stop'
$projectRoot = [System.IO.Path]::GetFullPath((Join-Path $PSCommandPath '..\..'))
$toolsRoot = Join-Path $projectRoot '.tools'
$nodeDirectory = Join-Path $toolsRoot 'node-24.22.1\node-v24.22.1-win-x64'
$node = Join-Path $nodeDirectory 'node.exe'
if (-not (Test-Path $node)) {
    throw "Node.js local absent. Exécutez tools\setup_rea_node.ps1."
}

$ghidra = Get-ChildItem -Path (Join-Path $toolsRoot 'ghidra-12.2') -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path (Join-Path $_.FullName 'Ghidra\application.properties') } |
    Select-Object -First 1
$jdk = Get-ChildItem -Path (Join-Path $toolsRoot 'jdk-25') -Directory -ErrorAction SilentlyContinue |
    Where-Object { Test-Path (Join-Path $_.FullName 'bin\javac.exe') } |
    Select-Object -First 1
if ($null -eq $ghidra -or $null -eq $jdk) {
    throw "Ghidra/JDK local absent. Exécutez tools\setup_analysis_tools.ps1."
}

$env:PATH = "$nodeDirectory;$env:PATH"
$env:GHIDRA_INSTALL_DIR = $ghidra.FullName
$env:JAVA_HOME = $jdk.FullName
$work = Join-Path $toolsRoot 'rea-work'
New-Item -ItemType Directory -Force -Path $work | Out-Null
Push-Location $work
try {
    & npx.cmd --yes rea-agents@7.2.0 @Arguments
    $exitCode = $LASTEXITCODE
}
finally {
    Pop-Location
}
exit $exitCode
