#Requires -Version 5.1
<#
.SYNOPSIS
  Build C++ release and package portable zip / Windows installer.

.PARAMETER SkipBuild
  Skip compile; use existing exe.

.PARAMETER Version
  Override version in pack\version.txt.
#>
[CmdletBinding()]
param(
  [switch]$SkipBuild,
  [string]$Version = ""
)

$ErrorActionPreference = "Stop"

$Root = Resolve-Path (Join-Path $PSScriptRoot "..")
$CppDir = Join-Path $Root "cpp"
$DistDir = Join-Path $Root "dist"
$StageDir = Join-Path $DistDir "stage"
$VersionFile = Join-Path $PSScriptRoot "version.txt"
$TemplateDir = Join-Path $PSScriptRoot "templates"

function Write-Step([string]$Message) {
  Write-Host ""
  Write-Host "==> $Message" -ForegroundColor Cyan
}

function Get-AppVersion {
  if ($Version) { return $Version.Trim() }
  if (Test-Path $VersionFile) {
    return (Get-Content -Path $VersionFile -Raw).Trim()
  }
  return "1.0.0"
}

function Find-BuiltExe {
  $candidates = @(
    (Join-Path $CppDir "build\disk_tidy_cpp.exe"),
    (Join-Path $CppDir "build\Release\disk_tidy_cpp.exe"),
    (Join-Path $CppDir "build\Debug\disk_tidy_cpp.exe")
  )
  foreach ($p in $candidates) {
    if (Test-Path $p) { return (Resolve-Path $p).Path }
  }
  return $null
}

function Invoke-CppBuild {
  Write-Step "Building C++ Release"
  $buildBat = Join-Path $CppDir "build.bat"
  if (-not (Test-Path $buildBat)) {
    throw "Missing cpp\build.bat"
  }
  $p = Start-Process -FilePath "cmd.exe" -ArgumentList @("/c", "`"$buildBat`"") `
    -WorkingDirectory $CppDir -Wait -PassThru -NoNewWindow
  if ($p.ExitCode -ne 0) {
    throw "Build failed, exit code $($p.ExitCode)"
  }
}

function New-EmptyDir([string]$Path) {
  if (Test-Path $Path) {
    Remove-Item -Path $Path -Recurse -Force
  }
  New-Item -ItemType Directory -Path $Path -Force | Out-Null
}

function New-ZipArchive([string]$SourceDir, [string]$ZipPath) {
  if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
  Add-Type -AssemblyName System.IO.Compression.FileSystem
  [System.IO.Compression.ZipFile]::CreateFromDirectory(
    $SourceDir,
    $ZipPath,
    [System.IO.Compression.CompressionLevel]::Optimal,
    $true
  )
}

function Find-InnoCompiler {
  $cmd = Get-Command "ISCC.exe" -ErrorAction SilentlyContinue
  if ($cmd) { return $cmd.Source }

  $paths = @(
    "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
    "${env:ProgramFiles}\Inno Setup 6\ISCC.exe",
    "${env:ProgramFiles(x86)}\Inno Setup 5\ISCC.exe",
    "${env:LocalAppData}\Programs\Inno Setup 6\ISCC.exe"
  )
  foreach ($p in $paths) {
    if (Test-Path $p) { return $p }
  }
  return $null
}

function Update-IssVersion([string]$IssPath, [string]$AppVersion, [string]$StageAbsolute) {
  $raw = Get-Content -Path $IssPath -Raw
  $stageForIss = ($StageAbsolute -replace '\\', '/')
  $raw = $raw -replace '#define MyAppVersion "[^"]*"', "#define MyAppVersion `"$AppVersion`""
  $raw = $raw -replace '#define StageDir "[^"]*"', "#define StageDir `"$stageForIss`""
  $outIss = Join-Path $DistDir "DiskTidy.generated.iss"
  $utf8NoBom = New-Object System.Text.UTF8Encoding $false
  [System.IO.File]::WriteAllText($outIss, $raw, $utf8NoBom)
  return $outIss
}

function Invoke-InnoBuild([string]$IssPath, [string]$AppVersion, [string]$StageAbsolute) {
  $iscc = Find-InnoCompiler
  if (-not $iscc) {
    Write-Host "Inno Setup not found — skipping Setup.exe" -ForegroundColor Yellow
    Write-Host "Install from https://jrsoftware.org/isdl.php then re-run pack.bat" -ForegroundColor DarkYellow
    return $null
  }

  Write-Step "Compiling Setup.exe with Inno Setup"
  $genIss = Update-IssVersion -IssPath $IssPath -AppVersion $AppVersion -StageAbsolute $StageAbsolute
  $p = Start-Process -FilePath $iscc -ArgumentList @("`"$genIss`"") -Wait -PassThru -NoNewWindow
  if ($p.ExitCode -ne 0) {
    throw "Inno Setup failed, exit code $($p.ExitCode)"
  }
  $setup = Join-Path $DistDir "DiskTidy-$AppVersion-Setup.exe"
  if (-not (Test-Path $setup)) {
    $found = Get-ChildItem -Path $DistDir -Filter "DiskTidy-*-Setup.exe" |
      Sort-Object LastWriteTime -Descending |
      Select-Object -First 1
    if ($found) { return $found.FullName }
    throw "Setup.exe not found after Inno build"
  }
  return $setup
}

function Copy-Templates([string]$Dest, [string]$AppVersion) {
  $readmeSrc = Join-Path $TemplateDir "README.txt"
  $readmeDst = Join-Path $Dest "README.txt"
  $text = [System.IO.File]::ReadAllText($readmeSrc).Replace("{{VERSION}}", $AppVersion)
  $utf8Bom = New-Object System.Text.UTF8Encoding $true
  [System.IO.File]::WriteAllText($readmeDst, $text, $utf8Bom)

  Copy-Item (Join-Path $TemplateDir "install.bat") (Join-Path $Dest "install.bat") -Force
  Copy-Item (Join-Path $TemplateDir "uninstall.bat") (Join-Path $Dest "uninstall.bat") -Force

  # Chinese-friendly aliases without putting non-ASCII literals in this script
  $cnInstall = -join ([char]0x5B89, [char]0x88C5, [char]0x5230, [char]0x672C, [char]0x673A) + ".bat"
  $cnUninstall = -join ([char]0x5378, [char]0x8F7D) + ".bat"
  $cnReadme = -join ([char]0x4F7F, [char]0x7528, [char]0x8BF4, [char]0x660E) + ".txt"
  Copy-Item (Join-Path $Dest "install.bat") (Join-Path $Dest $cnInstall) -Force
  Copy-Item (Join-Path $Dest "uninstall.bat") (Join-Path $Dest $cnUninstall) -Force
  Copy-Item (Join-Path $Dest "README.txt") (Join-Path $Dest $cnReadme) -Force
}

# ---- main ----
$AppVersion = Get-AppVersion
Write-Host "Disk Tidy packager v$AppVersion" -ForegroundColor Green

if (-not $SkipBuild) {
  Invoke-CppBuild
} else {
  Write-Step "Skip build (-SkipBuild)"
}

$exe = Find-BuiltExe
if (-not $exe) {
  throw "disk_tidy_cpp.exe not found. Run cpp\build.bat first."
}

Write-Step "Staging release files"
New-EmptyDir $DistDir
New-EmptyDir $StageDir

Copy-Item -Path $exe -Destination (Join-Path $StageDir "DiskTidy.exe") -Force

$webSrc = Join-Path $CppDir "web"
if (-not (Test-Path (Join-Path $webSrc "index.html"))) {
  $webSrc = Join-Path (Split-Path $exe -Parent) "web"
}
if (-not (Test-Path (Join-Path $webSrc "index.html"))) {
  throw "web assets not found"
}
Copy-Item -Path $webSrc -Destination (Join-Path $StageDir "web") -Recurse -Force

$rulesSrc = Join-Path $CppDir "rules"
if (-not (Test-Path (Join-Path $rulesSrc "ruleset-v1.json"))) {
  $rulesSrc = Join-Path (Split-Path $exe -Parent) "rules"
}
if (-not (Test-Path (Join-Path $rulesSrc "ruleset-v1.json"))) {
  throw "rules assets not found"
}
Copy-Item -Path $rulesSrc -Destination (Join-Path $StageDir "rules") -Recurse -Force

# Runtime dirs (created empty so portable layout is obvious)
New-Item -ItemType Directory -Path (Join-Path $StageDir "reports") -Force | Out-Null
New-Item -ItemType Directory -Path (Join-Path $StageDir "quarantine") -Force | Out-Null

Copy-Templates -Dest $StageDir -AppVersion $AppVersion

$portableName = "DiskTidy-$AppVersion-portable"
$portableDir = Join-Path $DistDir $portableName
New-EmptyDir $portableDir
Copy-Item -Path (Join-Path $StageDir "*") -Destination $portableDir -Recurse -Force

$zipPath = Join-Path $DistDir "$portableName.zip"
Write-Step "Creating portable zip"
New-ZipArchive -SourceDir $portableDir -ZipPath $zipPath

$issTemplate = Join-Path $PSScriptRoot "DiskTidy.iss"
$setupPath = $null
if (Test-Path $issTemplate) {
  $setupPath = Invoke-InnoBuild -IssPath $issTemplate -AppVersion $AppVersion -StageAbsolute $StageDir
}

Write-Host ""
Write-Host "======= DONE =======" -ForegroundColor Green
Write-Host "Version:  $AppVersion"
Write-Host "Folder:   $portableDir"
Write-Host "ZIP:      $zipPath"
if ($setupPath) {
  Write-Host "Setup:    $setupPath"
} else {
  Write-Host "Setup:    (not built — install Inno Setup 6 to get Setup.exe)"
}
Write-Host "Upload the ZIP or Setup.exe to Gumroad."
Write-Host ""
