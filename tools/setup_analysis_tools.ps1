#Requires -Version 5.1
<#
.SYNOPSIS
    Installe les outils natifs requis par REA dans .tools, sans installation globale.
.DESCRIPTION
    Télécharge les archives officielles, vérifie leur SHA-256, puis les décompresse.
    N'exécute jamais le jeu analysé.
#>
[CmdletBinding()]
param(
    [string]$Root = ''
)

$ErrorActionPreference = 'Stop'
# La barre de progression de PowerShell 5.1 ralentit fortement Invoke-WebRequest.
$ProgressPreference = 'SilentlyContinue'
if ([string]::IsNullOrWhiteSpace($Root)) {
    $scriptDirectory = Split-Path -Parent $PSCommandPath
    if ([string]::IsNullOrWhiteSpace($scriptDirectory)) {
        throw 'Impossible de déterminer le dossier du script; passez -Root explicitement.'
    }
    $Root = Join-Path $scriptDirectory '..\.tools'
}
$Root = [System.IO.Path]::GetFullPath($Root)
$downloads = Join-Path $Root 'downloads'
New-Item -ItemType Directory -Force -Path $downloads | Out-Null

function Install-VerifiedArchive {
    param(
        [Parameter(Mandatory)][string]$Url,
        [Parameter(Mandatory)][string]$Sha256,
        [Parameter(Mandatory)][string]$ArchiveName,
        [Parameter(Mandatory)][string]$Destination
    )

    $archive = Join-Path $downloads $ArchiveName
    $partial = "$archive.part"
    if (-not (Test-Path $archive)) {
        Write-Host "Téléchargement de $ArchiveName..."
        if (Test-Path $partial) {
            Remove-Item -Path $partial -Force
        }
        Invoke-WebRequest -Uri $Url -OutFile $partial
        Move-Item -Path $partial -Destination $archive
    }

    $actual = (Get-FileHash -Path $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actual -ne $Sha256.ToLowerInvariant()) {
        throw "SHA-256 invalide pour ${ArchiveName}: $actual (attendu: $Sha256)"
    }

    if (-not (Test-Path $Destination)) {
        Write-Host "Extraction dans $Destination..."
        # Extraction à côté puis renommage : une extraction interrompue ne doit pas
        # passer pour une installation complète.
        $staging = "$Destination.partial"
        if (Test-Path $staging) {
            Remove-Item -Path $staging -Recurse -Force
        }
        New-Item -ItemType Directory -Path $staging | Out-Null
        # tar.exe (Windows 10+) est bien plus rapide qu'Expand-Archive.
        $tar = Join-Path $env:SystemRoot 'System32\tar.exe'
        if (Test-Path $tar) {
            & $tar -xf $archive -C $staging
            if ($LASTEXITCODE -ne 0) {
                throw "Extraction de $ArchiveName en échec (code $LASTEXITCODE)."
            }
        }
        else {
            Expand-Archive -Path $archive -DestinationPath $staging
        }
        Move-Item -Path $staging -Destination $Destination
    }
}

Install-VerifiedArchive `
    -Url 'https://github.com/NationalSecurityAgency/ghidra/releases/download/Ghidra_12.2_build/ghidra_12.2_PUBLIC_20261016.zip' `
    -Sha256 '2c2cd776db3c1f6a097ba418922378ac3649cadd5e844a6f5f088ae628a7be67' `
    -ArchiveName 'ghidra_12.2_PUBLIC_20261016.zip' `
    -Destination (Join-Path $Root 'ghidra-12.2')

Install-VerifiedArchive `
    -Url 'https://github.com/adoptium/temurin25-binaries/releases/download/jdk-25.0.5.1%2B2/OpenJDK25U-jdk_x64_windows_hotspot_25.0.5.1_2.zip' `
    -Sha256 '849d380ab0a64d9098e7d3a2de28beb73841c3b255c8284f019ccd8748c5eb5b' `
    -ArchiveName 'OpenJDK25U-jdk_x64_windows_hotspot_25.0.5.1_2.zip' `
    -Destination (Join-Path $Root 'jdk-25')

$ghidra = Get-ChildItem -Path (Join-Path $Root 'ghidra-12.2') -Directory |
    Where-Object { Test-Path (Join-Path $_.FullName 'Ghidra\application.properties') } |
    Select-Object -First 1
$jdk = Get-ChildItem -Path (Join-Path $Root 'jdk-25') -Directory |
    Where-Object { Test-Path (Join-Path $_.FullName 'bin\javac.exe') } |
    Select-Object -First 1

if ($null -eq $ghidra -or $null -eq $jdk) {
    throw 'Installation incomplète: dossier Ghidra ou JDK introuvable.'
}

Write-Host "GHIDRA_INSTALL_DIR=$($ghidra.FullName)"
Write-Host "JAVA_HOME=$($jdk.FullName)"
