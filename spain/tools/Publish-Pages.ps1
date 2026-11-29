#Requires -Version 5.1
<#
.SYNOPSIS
    Regenera los datos de vFPC ES y publica la copia estatica para GitHub Pages.

.DESCRIPTION
    Hace cuatro cosas, en este orden:

      1. bun spain/tools/csv-to-airports.mjs  (data/source -> data/airports)
      2. bun spain/tools/validate-data.mjs    (aborta si algun aerodromo no valida)
      3. Reconstruye docs/ con los ficheros SIN extension, que es como los pide
         el plugin:  docs/version  y  docs/airport/<ICAO>
      4. git add + commit + push (salvo -DryRun o -NoPush)

    En GitHub Pages la carpeta publicada debe ser /docs de la rama actual.

.PARAMETER BaseUrl
    URL publica, con barra final. Si no se indica se deduce del remoto origin
    (https://USUARIO.github.io/REPO/). Se usa para escribir
    spain/vfpc_config.pages.json con la configuracion ya lista.

.PARAMETER SkipGenerate
    No ejecuta los generadores: publica lo que ya hay en data/airports.
    Util si no tienes Bun y solo tocas los JSON a mano.

.PARAMETER NoPush
    Hace el commit pero no el push.

.PARAMETER DryRun
    Regenera docs/ pero no toca git. Sirve para revisar el resultado.

.PARAMETER Message
    Mensaje de commit. Por defecto: "Datos vFPC ES: N aerodromos (fecha)".

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\spain\tools\Publish-Pages.ps1

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\spain\tools\Publish-Pages.ps1 -DryRun -SkipGenerate

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\spain\tools\Publish-Pages.ps1 -BaseUrl "https://usuario.github.io/VFPC-next/"
#>
[CmdletBinding()]
param(
    [string]$BaseUrl,
    [switch]$SkipGenerate,
    [switch]$NoPush,
    [switch]$DryRun,
    [string]$Message
)

$ErrorActionPreference = 'Stop'

$scriptDir         = if ($PSCommandPath) { Split-Path -Parent $PSCommandPath } else { (Get-Location).Path }
$spainDir          = Split-Path -Parent $scriptDir
$repoRoot          = Split-Path -Parent $spainDir
$dataDir           = Join-Path $spainDir 'data'
$airportDir        = Join-Path $dataDir 'airports'
$versionFile       = Join-Path $dataDir 'version.json'
$docsDir           = Join-Path $repoRoot 'docs'
$docsAirportDir    = Join-Path $docsDir 'airport'
$localConfig       = Join-Path $spainDir 'vfpc_config.json'
$pagesConfig       = Join-Path $spainDir 'vfpc_config.pages.json'

function Fail {
    param([string]$Text)
    Write-Host "ERROR: $Text" -ForegroundColor Red
    exit 1
}

function Write-Step {
    param([string]$Text)
    Write-Host ""
    Write-Host "== $Text" -ForegroundColor Cyan
}

Write-Host "vFPC-ES: repositorio $repoRoot"

# ---------------------------------------------------------------- 1. generar
if (-not $SkipGenerate) {
    Write-Step "1/4 Regenerando JSON desde data/source"

    $bun = $null
    $cmd = Get-Command bun -ErrorAction SilentlyContinue
    if ($cmd) { $bun = $cmd.Source }
    elseif ($env:FREEBUFF_BUN -and (Test-Path $env:FREEBUFF_BUN)) { $bun = $env:FREEBUFF_BUN }

    if (-not $bun) {
        Fail "No encuentro 'bun'. Instalalo (https://bun.sh) o usa -SkipGenerate para publicar los JSON actuales."
    }

    Push-Location $repoRoot
    try {
        & $bun (Join-Path 'spain\tools' 'csv-to-airports.mjs')
        if ($LASTEXITCODE -ne 0) { Fail "csv-to-airports.mjs fallo (codigo $LASTEXITCODE)" }

        & $bun (Join-Path 'spain\tools' 'validate-data.mjs')
        if ($LASTEXITCODE -ne 0) { Fail "validate-data.mjs fallo (codigo $LASTEXITCODE). No se publica nada." }
    }
    finally {
        Pop-Location
    }
}
else {
    Write-Step "1/4 Generacion omitida (-SkipGenerate)"
}

# ------------------------------------------------------------- 2. comprobar
Write-Step "2/4 Comprobando datos"

if (-not (Test-Path -LiteralPath $versionFile)) { Fail "No existe $versionFile" }
if (-not (Test-Path -LiteralPath $airportDir)) { Fail "No existe $airportDir" }

$airports = @(Get-ChildItem -LiteralPath $airportDir -Filter '*.json' | Sort-Object Name)
if ($airports.Count -eq 0) { Fail "No hay JSON en $airportDir" }

foreach ($file in $airports) {
    if ($file.BaseName -notmatch '^[A-Z]{4}$') {
        Fail "Nombre de aerodromo no valido: $($file.Name) (se espera ICAO de 4 letras en mayusculas)"
    }
    $null = Get-Content -LiteralPath $file.FullName -Raw | ConvertFrom-Json
}

# version.json repite la misma clave con dos capitalizaciones (VFPC_Version /
# vfpc_version) y ConvertFrom-Json falla por claves duplicadas: se comprueba a mano.
$versionRaw = Get-Content -LiteralPath $versionFile -Raw
if ($versionRaw -notmatch '"vfpc_version"\s*:\s*"') {
    Fail "version.json no anuncia vfpc_version: el plugin se desactivaria"
}
if ($versionRaw -notmatch '"min_version"\s*:\s*"') {
    Fail "version.json no anuncia min_version: el plugin se desactivaria"
}

Write-Host ("   {0} aerodromos y version.json correctos" -f $airports.Count)

# ---------------------------------------------------------------- 3. docs/
Write-Step "3/4 Construyendo docs/"

if (-not (Test-Path -LiteralPath $docsDir)) {
    $null = New-Item -ItemType Directory -Path $docsDir
}

# carpeta airport/ limpia, para que no queden ICAO borrados de una publicacion anterior
if (Test-Path -LiteralPath $docsAirportDir) {
    Remove-Item -LiteralPath $docsAirportDir -Recurse -Force
}
$null = New-Item -ItemType Directory -Path $docsAirportDir

# el plugin pide "<base_url>version" y "<base_url>airport/<ICAO>", sin extension
Copy-Item -LiteralPath $versionFile -Destination (Join-Path $docsDir 'version') -Force

foreach ($file in $airports) {
    Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $docsAirportDir $file.BaseName) -Force
}

# sin Jekyll, para que sirva los ficheros sin extension tal cual
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText((Join-Path $docsDir '.nojekyll'), '', $utf8NoBom)

Write-Host ("   docs/version + docs/airport/ ({0} ficheros) + .nojekyll" -f $airports.Count)

# ------------------------------------------------------- config para Pages
if (-not $BaseUrl) {
    $origin = $null
    try { $origin = (& git -C $repoRoot remote get-url origin) 2>$null } catch { $origin = $null }
    if ($origin -and ($origin -match 'github\.com[:/]+([^/]+)/([^/]+?)(?:\.git)?$')) {
        $ghUser = $Matches[1]
        $ghRepo = $Matches[2].ToLowerInvariant()
        $BaseUrl = "https://$ghUser.github.io/$ghRepo/"
    }
}

if ($BaseUrl) {
    if (-not $BaseUrl.EndsWith('/')) { $BaseUrl = $BaseUrl + '/' }

    if (Test-Path -LiteralPath $localConfig) {
        $cfg = Get-Content -LiteralPath $localConfig -Raw | ConvertFrom-Json
        $cfg.curl.base_url         = $BaseUrl
        $cfg.curl.airport_endpoint = 'airport/'
        $cfg.curl.version_endpoint = 'version'
        $json = $cfg | ConvertTo-Json -Depth 10
        [System.IO.File]::WriteAllText($pagesConfig, $json, $utf8NoBom)
        Write-Host "   config lista: spain/vfpc_config.pages.json ($BaseUrl)"
    }
    else {
        Write-Host "   aviso: no encuentro spain/vfpc_config.json; no genero la config" -ForegroundColor Yellow
    }

    Write-Host ""
    Write-Host "   Comprueba en el navegador:" -ForegroundColor DarkGray
    Write-Host "     ${BaseUrl}version"
    Write-Host "     ${BaseUrl}airport/LEMD"
}

# ------------------------------------------------------------------ 4. git
Write-Step "4/4 Git"

if ($DryRun) {
    Write-Host "   -DryRun: no se hace commit ni push." -ForegroundColor Yellow
    Write-Host "   Se publicaria: spain/data (si esta versionado), docs/ y spain/vfpc_config.pages.json"
    exit 0
}

Push-Location $repoRoot
try {
    & git add -- docs spain/vfpc_config.pages.json
    if ($LASTEXITCODE -ne 0) { Fail "git add fallo" }

    # spain/data/ esta en .gitignore (**/data/). Solo se versiona si quitas esa regla.
    & git check-ignore -q -- spain/data
    if ($LASTEXITCODE -ne 0) {
        & git add -- spain/data
        if ($LASTEXITCODE -ne 0) { Fail "git add de spain/data fallo" }
    }

    $staged = @(& git diff --cached --name-only)
    if ($staged.Count -eq 0) {
        Write-Host "   Sin cambios que publicar." -ForegroundColor Yellow
        exit 0
    }

    if (-not $Message) {
        $Message = "Datos vFPC ES: {0} aerodromos ({1})" -f $airports.Count, (Get-Date -Format 'yyyy-MM-dd')
    }

    & git commit -m $Message
    if ($LASTEXITCODE -ne 0) { Fail "git commit fallo" }

    if ($NoPush) {
        Write-Host "   Commit hecho. -NoPush: no se envia." -ForegroundColor Yellow
        exit 0
    }

    # 'origin HEAD' empuja a la rama del mismo nombre sin depender del upstream
    & git push origin HEAD
    if ($LASTEXITCODE -ne 0) { Fail "git push fallo (revisa remoto/credenciales)" }

    Write-Host ""
    Write-Host "Publicado. GitHub Pages tarda un par de minutos en refrescar." -ForegroundColor Green
}
finally {
    Pop-Location
}
