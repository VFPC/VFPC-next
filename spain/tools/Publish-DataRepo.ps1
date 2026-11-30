#Requires -Version 5.1
<#
.SYNOPSIS
    Regenera los datos de vFPC ES y los publica en un repositorio de datos propio.

.DESCRIPTION
    Hace cuatro cosas, en este orden:

      1. bun spain/tools/csv-to-airports.mjs  (data/source -> data/airports)
      2. bun spain/tools/validate-data.mjs    (aborta si algun aerodromo no valida)
      3. Vuelca al repo de datos: version, airport/<ICAO>, .nojekyll y
         vfpc_config.json (la config que va junto al DLL). Los ficheros van SIN
         extension, porque el plugin concatena base_url + endpoint + ICAO.
      4. git add + commit + push en ESE repositorio (salvo -DryRun o -NoPush).

    El repo de datos se publica desde la raiz: Settings -> Pages ->
    Deploy from a branch -> rama principal, carpeta /(root).

.PARAMETER RepoDir
    Ruta local del repositorio de datos. Por defecto ..\vfpc-es-data, hermano de
    este repositorio. Si no existe se crea y se inicializa con git (rama main).

.PARAMETER BaseUrl
    URL publica con barra final. Si no se indica se deduce del nombre de la
    carpeta del repo de datos y del usuario del remoto origin de VFPC-next:
    https://USUARIO.github.io/<carpeta>/

.PARAMETER SkipGenerate
    No ejecuta los generadores: publica lo que ya hay en data/airports.
    Util si no tienes Bun y solo tocas los JSON a mano.

.PARAMETER NoPush
    Hace el commit pero no el push.

.PARAMETER DryRun
    Vuelca los ficheros al repo de datos y muestra la config, pero no toca git.

.PARAMETER Message
    Mensaje de commit. Por defecto: "Datos vFPC ES: N aerodromos (fecha)".

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\spain\tools\Publish-DataRepo.ps1

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\spain\tools\Publish-DataRepo.ps1 -DryRun -SkipGenerate

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\spain\tools\Publish-DataRepo.ps1 -RepoDir "C:\ruta\vfpc-es-data" -BaseUrl "https://usuario.github.io/vfpc-es-data/"
#>
[CmdletBinding()]
param(
    [string]$RepoDir,
    [string]$BaseUrl,
    [string]$DllBaseUrl,
    [switch]$SkipGenerate,
    [switch]$NoPush,
    [switch]$DryRun,
    [string]$Message
)

$ErrorActionPreference = 'Stop'

# El DLL 3.7.2.0 ignora airport_endpoint/version_endpoint y pide siempre
# {base_url}airport?icao=XXXX, que Pages no puede resolver: base_url del DLL
# apunta al worker adaptador (vfpc-cloud/) desplegado en Freebuff Sites.
$defaultDllBaseUrl = 'https://vfpc-es-data-g2tc57-preview.freebuff.site/'

$scriptDir     = if ($PSCommandPath) { Split-Path -Parent $PSCommandPath } else { (Get-Location).Path }
$spainDir      = Split-Path -Parent $scriptDir
$repoRoot      = Split-Path -Parent $spainDir
$dataDir       = Join-Path $spainDir 'data'
$airportDir    = Join-Path $dataDir 'airports'
$versionFile   = Join-Path $dataDir 'version.json'
$localConfig   = Join-Path $spainDir 'vfpc_config.json'

if ($RepoDir) {
    $dataRepo = [System.IO.Path]::GetFullPath($RepoDir)
}
else {
    $dataRepo = Join-Path (Split-Path -Parent $repoRoot) 'vfpc-es-data'
}

$outVersionFile = Join-Path $dataRepo 'version'
$outAirportDir  = Join-Path $dataRepo 'airport'
$outConfigFile  = Join-Path $dataRepo 'vfpc_config.json'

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

Write-Host "vFPC-ES: codigo en  $repoRoot"
Write-Host "vFPC-ES: datos en   $dataRepo"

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

# ------------------------------------------------------- 3. repo de datos
Write-Step "3/4 Volcando el repositorio de datos"

if (-not (Test-Path -LiteralPath $dataRepo)) {
    $null = New-Item -ItemType Directory -Path $dataRepo -Force
}

# carpeta airport/ limpia, para que no queden ICAO borrados de una publicacion anterior
if (Test-Path -LiteralPath $outAirportDir) {
    Remove-Item -LiteralPath $outAirportDir -Recurse -Force
}
$null = New-Item -ItemType Directory -Path $outAirportDir

# el plugin pide "<base_url>version" y "<base_url>airport/<ICAO>", sin extension
Copy-Item -LiteralPath $versionFile -Destination $outVersionFile -Force

foreach ($file in $airports) {
    Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $outAirportDir $file.BaseName) -Force
}

# sin Jekyll, para que sirva los ficheros sin extension tal cual
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText((Join-Path $dataRepo '.nojekyll'), '', $utf8NoBom)

Write-Host ("   version + airport/ ({0} ficheros) + .nojekyll" -f $airports.Count)

# ------------------------------------------------------- config del plugin
if (-not $BaseUrl) {
    $ghUser = $null
    try {
        $origin = (& git -C $repoRoot remote get-url origin) 2>$null
        if ($origin -and ($origin -match 'github\.com[:/]+([^/]+)/')) { $ghUser = $Matches[1] }
    }
    catch { $ghUser = $null }

    if ($ghUser) {
        # Pages distingue mayusculas: la ruta es el nombre exacto del repo de datos.
        # Conviene que el repo se llame todo en minusculas para no depender de eso.
        $dataRepoName = Split-Path -Leaf $dataRepo
        $BaseUrl = "https://$ghUser.github.io/$dataRepoName/"
    }
}

if (-not $DllBaseUrl) { $DllBaseUrl = $defaultDllBaseUrl }
if (-not $DllBaseUrl.EndsWith('/')) { $DllBaseUrl = $DllBaseUrl + '/' }
if ($BaseUrl -and -not $BaseUrl.EndsWith('/')) { $BaseUrl = $BaseUrl + '/' }

if (Test-Path -LiteralPath $localConfig) {
    $cfg = Get-Content -LiteralPath $localConfig -Raw | ConvertFrom-Json
    $cfg.curl.base_url         = $DllBaseUrl
    $cfg.curl.airport_endpoint = 'airport/'
    $cfg.curl.version_endpoint = 'version'
    $json = $cfg | ConvertTo-Json -Depth 10
    [System.IO.File]::WriteAllText($outConfigFile, $json, $utf8NoBom)
    Write-Host "   config junto al DLL: $outConfigFile ($DllBaseUrl)"
}
else {
    Write-Host "   aviso: no encuentro spain/vfpc_config.json; no genero la config" -ForegroundColor Yellow
}

if ($BaseUrl) {
    Write-Host ""
    Write-Host "   Comprueba en el navegador (datos en Pages):" -ForegroundColor DarkGray
    Write-Host "     ${BaseUrl}version"
    Write-Host "     ${BaseUrl}airport/LEMD"
}

Write-Host ""
Write-Host "   Lo que pide el DLL (worker):" -ForegroundColor DarkGray
Write-Host "     ${DllBaseUrl}version"
Write-Host "     ${DllBaseUrl}airport?icao=LEMD"

# ------------------------------------------------------------------ 4. git
Write-Step "4/4 Git del repositorio de datos"

if ($DryRun) {
    Write-Host "   -DryRun: no se inicializa git, ni commit, ni push." -ForegroundColor Yellow
    exit 0
}

Push-Location $dataRepo
try {
    if (-not (Test-Path -LiteralPath (Join-Path $dataRepo '.git'))) {
        & git init | Out-Null
        if ($LASTEXITCODE -ne 0) { Fail "git init fallo en $dataRepo" }
        & git symbolic-ref HEAD refs/heads/main
        if ($LASTEXITCODE -ne 0) { Fail "no pude fijar la rama main" }
        Write-Host "   git init: repositorio nuevo en rama main"
    }

    & git add -A
    if ($LASTEXITCODE -ne 0) { Fail "git add fallo" }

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

    $remote = $null
    try { $remote = (& git remote get-url origin) 2>$null } catch { $remote = $null }

    if (-not $remote) {
        Write-Host ""
        Write-Host "   Commit hecho, pero el repo de datos no tiene remoto 'origin'." -ForegroundColor Yellow
        Write-Host "   Creo el repositorio en GitHub y luego:" -ForegroundColor Yellow
        Write-Host "     cd `"$dataRepo`""
        Write-Host "     git remote add origin https://github.com/USUARIO/vfpc-es-data.git"
        Write-Host "     git push -u origin main"
        exit 0
    }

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
