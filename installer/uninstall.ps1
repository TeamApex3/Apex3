# Apex3 kaldirma betigi (PowerShell 5.1 uyumlu).
# install.ps1 ile kurulan dizinde calisir; -Quiet parametresi sessiz moddur.
param(
    [switch]$Quiet,
    [switch]$Phase2,
    [string]$Phase2Dir = ""
)

if ($Phase2) {
    $ErrorActionPreference = "SilentlyContinue"
    Start-Sleep -Milliseconds 800
    if ($Phase2Dir -and (Test-Path $Phase2Dir)) {
        Remove-Item -Recurse -Force -Path $Phase2Dir
    }
    $selfScript = $MyInvocation.MyCommand.Path
    if ($selfScript) {
        Remove-Item -Force -Path $selfScript -ErrorAction SilentlyContinue
    }
    exit 0
}

$ErrorActionPreference = "Continue"
$Self = $MyInvocation.MyCommand.Path
$InstallDir = Split-Path -Parent $Self
$Scope = "User"
$BinDir = (Join-Path $InstallDir "bin").TrimEnd('\')

$MetaPath = Join-Path $InstallDir "install-meta.json"
if (Test-Path $MetaPath) {
    try {
        $Meta = Get-Content $MetaPath -Raw | ConvertFrom-Json
        if ($Meta.Scope) { $Scope = $Meta.Scope }
        if ($Meta.BinDir) { $BinDir = $Meta.BinDir }
    } catch { }
}

if (-not $Quiet) { Write-Host "Apex3 kaldiriliyor ($InstallDir)..." }

$OldPath = [Environment]::GetEnvironmentVariable("Path", $Scope)
if ($OldPath) {
    $Kept = @()
    foreach ($part in ($OldPath -split ';')) {
        if ($part.TrimEnd('\') -ne $BinDir) {
            $Kept += $part
        }
    }
    [Environment]::SetEnvironmentVariable("Path", ($Kept -join ';'), $Scope)
}

$StartMenuRoot = if ($Scope -eq "Machine") {
    Join-Path $env:ProgramData "Microsoft\Windows\Start Menu\Programs"
} else {
    Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs"
}
$ShortcutDir = Join-Path $StartMenuRoot "Apex3"
if (Test-Path $ShortcutDir) {
    Remove-Item -Recurse -Force -Path $ShortcutDir
}

$UninstallKey = if ($Scope -eq "Machine") {
    "HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Apex3"
} else {
    "HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\Apex3"
}
if (Test-Path $UninstallKey) {
    Remove-Item -Recurse -Force -Path $UninstallKey
}

$TempSelf = Join-Path $env:TEMP ("apex3-uninstall-" + [guid]::NewGuid().ToString("N") + ".ps1")
Copy-Item -Force -Path $Self -Destination $TempSelf
Start-Process -FilePath "powershell.exe" -ArgumentList @(
    "-NoProfile",
    "-ExecutionPolicy", "Bypass",
    "-File", "`"$TempSelf`"",
    "-Phase2",
    "-Phase2Dir", "`"$InstallDir`""
) -WindowStyle Hidden

if (-not $Quiet) {
    Write-Host "Kaldirma tamamlandi. PATH degisikliginin gecerli olmasi icin terminali yeniden acin."
}
exit 0
