# Apex3 install script (PowerShell 5.1 compatible).
# Usage:  powershell -ExecutionPolicy Bypass -File install.ps1
#         [-InstallDir path] [-Scope User|Machine] [-NoPath] [-Quiet]
param(
    [string]$InstallDir = "",
    [ValidateSet("User", "Machine")]
    [string]$Scope = "User",
    [switch]$NoPath,
    [switch]$Quiet
)

$ErrorActionPreference = "Stop"

function Write-Info([string]$Message) {
    if (-not $Quiet) { Write-Host $Message }
}

$SourceRoot = Split-Path -Parent $MyInvocation.MyCommand.Path

if ($Scope -eq "Machine") {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
        Write-Host "apex3-setup: Machine scope requires administrator rights; run PowerShell as administrator or use -Scope User." -ForegroundColor Red
        exit 1
    }
}

if (-not $InstallDir) {
    if ($Scope -eq "Machine") {
        $InstallDir = Join-Path $env:ProgramFiles "Apex3"
    } else {
        $InstallDir = Join-Path $env:LOCALAPPDATA "Programs\Apex3"
    }
}

$Version = "0.1.0"
$VersionFile = Join-Path $SourceRoot "VERSION"
if (Test-Path $VersionFile) {
    $Version = (Get-Content $VersionFile -Raw).Trim()
}

foreach ($required in @("bin\apex3.exe", "bin\apackage.exe", "uninstall.ps1")) {
    if (-not (Test-Path (Join-Path $SourceRoot $required))) {
        Write-Host "apex3-setup: missing file '$required'; archive appears corrupted." -ForegroundColor Red
        if ($required -eq "bin\apex3.exe" -or $required -eq "bin\apackage.exe") {
            $sibling = Get-ChildItem -Path (Split-Path -Parent $SourceRoot) `
                -Filter "Apex3-Setup-*.exe" -File -ErrorAction SilentlyContinue
            if ($sibling) {
                Write-Host "apex3-setup: run '$($sibling[0].Name)'; it self-installs." -ForegroundColor Yellow
            } else {
                Write-Host "apex3-setup: run Apex3-Setup-*.exe or use the ZIP package." -ForegroundColor Yellow
            }
        }
        exit 1
    }
}
# The binaries must run straight out of the package. This catches a truncated
# archive and a missing MinGW runtime DLL in one shot (with APEX3_STATIC_EXE=ON
# the exe is self-contained and no runtime DLLs ship at all).
$ProbeOk = $false
try {
    $Probe = (& (Join-Path $SourceRoot "bin\apex3.exe") version | Out-String)
    $ProbeOk = ($LASTEXITCODE -eq 0 -and $Probe -match "Apex3")
} catch {
    $ProbeOk = $false
}
if (-not $ProbeOk) {
    Write-Host "apex3-setup: 'bin\apex3.exe version' failed; archive appears corrupted." -ForegroundColor Red
    exit 1
}
try {
    $Probe = (& (Join-Path $SourceRoot "bin\apackage.exe") 2>&1 | Out-String)
    $ProbeOk = -not [string]::IsNullOrWhiteSpace($Probe)
} catch {
    $ProbeOk = $false
}
if (-not $ProbeOk) {
    Write-Host "apex3-setup: 'bin\apackage.exe' produced no output; archive appears corrupted." -ForegroundColor Red
    exit 1
}

Write-Info "Installing Apex3 $Version"
Write-Info "  Target : $InstallDir"
Write-Info "  Scope  : $Scope"

New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null

foreach ($item in @("bin", "include", "docs", "examples")) {
    $src = Join-Path $SourceRoot $item
    if (Test-Path $src) {
        Copy-Item -Recurse -Force -Path $src -Destination $InstallDir
    }
}
$readme = Join-Path $SourceRoot "README.md"
if (Test-Path $readme) {
    Copy-Item -Force -Path $readme -Destination $InstallDir
}
$icon = Join-Path $SourceRoot "Apex3_logo.ico"
if (Test-Path $icon) {
    # Shortcut icon; part of the package.
    Copy-Item -Force -Path $icon -Destination $InstallDir
}
Copy-Item -Force -Path (Join-Path $SourceRoot "uninstall.ps1") -Destination $InstallDir
foreach ($wrapper in @("Install.cmd", "Uninstall.cmd")) {
    $wrapperSrc = Join-Path $SourceRoot $wrapper
    if (Test-Path $wrapperSrc) {
        Copy-Item -Force -Path $wrapperSrc -Destination $InstallDir
    }
}
Set-Content -Path (Join-Path $InstallDir "VERSION") -Value $Version -Encoding ASCII

$BinDir = (Join-Path $InstallDir "bin").TrimEnd('\')

$OldPath = [Environment]::GetEnvironmentVariable("Path", $Scope)
$NeedsPath = $true
if ($OldPath) {
    foreach ($part in ($OldPath -split ';')) {
        if ($part.TrimEnd('\') -eq $BinDir) {
            $NeedsPath = $false
            break
        }
    }
}
if ($NeedsPath -and -not $NoPath) {
    if ($OldPath) {
        $NewPath = $OldPath.TrimEnd(';') + ";" + $BinDir
    } else {
        $NewPath = $BinDir
    }
    [Environment]::SetEnvironmentVariable("Path", $NewPath, $Scope)
    Write-Info "  PATH : $BinDir added ($Scope)"
}

$StartMenuRoot = if ($Scope -eq "Machine") {
    Join-Path $env:ProgramData "Microsoft\Windows\Start Menu\Programs"
} else {
    Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs"
}
$ShortcutDir = Join-Path $StartMenuRoot "Apex3"
New-Item -ItemType Directory -Force -Path $ShortcutDir | Out-Null

$shell = New-Object -ComObject WScript.Shell
$AppIcon = Join-Path $InstallDir "Apex3_logo.ico"

# Command-line shortcut. `cmd /k` keeps the window open: a console app
# double-clicked would close the window on exit, but the shortcut's window
# stays open so the user can read the embedded docs list. Icon is explicitly
# set so folder and shortcut icons match the logo.
$binExe = Join-Path $BinDir "apex3.exe"
$consoleShortcut = $shell.CreateShortcut((Join-Path $ShortcutDir "Apex3.lnk"))
$consoleShortcut.TargetPath = $env:ComSpec
$consoleShortcut.Arguments = "/k ""$binExe help"""
$consoleShortcut.WorkingDirectory = $BinDir
if (Test-Path $AppIcon) { $consoleShortcut.IconLocation = $AppIcon }
$consoleShortcut.Save()

# apackage command-line shortcut
$pkgExe = Join-Path $BinDir "apackage.exe"
$pkgShortcut = $shell.CreateShortcut((Join-Path $ShortcutDir "apackage.lnk"))
$pkgShortcut.TargetPath = $env:ComSpec
$pkgShortcut.Arguments = "/k ""$pkgExe --help"""
$pkgShortcut.WorkingDirectory = $BinDir
if (Test-Path $AppIcon) { $pkgShortcut.IconLocation = $AppIcon }
$pkgShortcut.Save()

$docsShortcut = $shell.CreateShortcut((Join-Path $ShortcutDir "Apex3 Docs.lnk"))
$docsShortcut.TargetPath = Join-Path $InstallDir "docs"
if (Test-Path $AppIcon) { $docsShortcut.IconLocation = $AppIcon }
$docsShortcut.Save()
$uninstallShortcut = $shell.CreateShortcut((Join-Path $ShortcutDir "Uninstall Apex3.lnk"))
$uninstallShortcut.TargetPath = "powershell.exe"
$uninstallShortcut.Arguments = "-NoProfile -ExecutionPolicy Bypass -File ""$(Join-Path $InstallDir 'uninstall.ps1')"""
if (Test-Path $AppIcon) { $uninstallShortcut.IconLocation = $AppIcon }
$uninstallShortcut.Save()

$UninstallKey = if ($Scope -eq "Machine") {
    "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Apex3"
} else {
    "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Apex3"
}
New-Item -Path $UninstallKey -Force | Out-Null
$SizeKB = [int]((Get-ChildItem $InstallDir -Recurse -File | Measure-Object Length -Sum).Sum / 1KB)
Set-ItemProperty -Path $UninstallKey -Name "DisplayName" -Value "Apex3 $Version"
Set-ItemProperty -Path $UninstallKey -Name "DisplayVersion" -Value $Version
Set-ItemProperty -Path $UninstallKey -Name "Publisher" -Value "Apex3 Project"
Set-ItemProperty -Path $UninstallKey -Name "InstallLocation" -Value $InstallDir
Set-ItemProperty -Path $UninstallKey -Name "UninstallString" -Value "powershell.exe -NoProfile -ExecutionPolicy Bypass -File ""$(Join-Path $InstallDir 'uninstall.ps1')"""
Set-ItemProperty -Path $UninstallKey -Name "EstimatedSize" -Value $SizeKB -Type DWord
Set-ItemProperty -Path $UninstallKey -Name "NoModify" -Value 1 -Type DWord
Set-ItemProperty -Path $UninstallKey -Name "NoRepair" -Value 1 -Type DWord

$Meta = @{
    InstallDir = $InstallDir
    Scope      = $Scope
    Version    = $Version
    BinDir     = $BinDir
}
$Meta | ConvertTo-Json | Set-Content -Path (Join-Path $InstallDir "install-meta.json") -Encoding UTF8

Write-Info ""
Write-Info "Installation complete."
Write-Info "In a new terminal:  apex3 version   apackage --help"
Write-Info "In this window:     `$env:Path += ';$BinDir'"
exit 0
