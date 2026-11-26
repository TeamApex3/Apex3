# Apex3 uninstall script (PowerShell 5.1 compatible).
# Runs from the directory installed by install.ps1; -Quiet enables silent mode.
param(
    [switch]$Quiet,
    [switch]$Phase2,
    [string]$Phase2Dir = ""
)

if ($Phase2) {
    $ErrorActionPreference = "SilentlyContinue"
    # Windows refuses deletion: a directory that is any process's working
    # directory cannot be deleted. First move our own CWD out.
    Set-Location -LiteralPath $env:TEMP
    Start-Sleep -Milliseconds 800
    if ($Phase2Dir -and (Test-Path $Phase2Dir)) {
        for ($i = 0; $i -lt 10; $i++) {
            Remove-Item -Recurse -Force -Path $Phase2Dir -ErrorAction SilentlyContinue
            if (-not (Test-Path $Phase2Dir)) { break }
            Start-Sleep -Milliseconds 500
        }
    }
    $selfScript = $MyInvocation.MyCommand.Path
    if ($selfScript -and (Test-Path $selfScript)) {
        for ($i = 0; $i -lt 5; $i++) {
            Remove-Item -Force -Path $selfScript -ErrorAction SilentlyContinue
            if (-not (Test-Path $selfScript)) { break }
            Start-Sleep -Milliseconds 300
        }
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

if (-not $Quiet) { Write-Host "Uninstalling Apex3 ($InstallDir)..." }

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

# If the working directory is inside the folder being deleted, move out:
# otherwise this process's (and possibly an open terminal's) CWD would block
# Phase2 from deleting the directory. The directory is going away anyway, so
# we don't return to the old location.
try {
    $Here = (Get-Location).ProviderPath
    $Root = $InstallDir.TrimEnd('\')
    if ($Here -and (($Here.TrimEnd('\') -ieq $Root) -or ($Here.TrimEnd('\') + '\').StartsWith($Root + '\', [StringComparison]::OrdinalIgnoreCase))) {
        Set-Location -LiteralPath $env:TEMP
        if (-not $Quiet) { Write-Host "Working directory $Here moved out (so the directory can be deleted)." }
    }
} catch { }

$TempSelf = Join-Path $env:TEMP ("apex3-uninstall-" + [guid]::NewGuid().ToString("N") + ".ps1")
Copy-Item -Force -Path $Self -Destination $TempSelf
Start-Process -FilePath "powershell.exe" -ArgumentList @(
    "-NoProfile",
    "-ExecutionPolicy", "Bypass",
    "-File", "`"$TempSelf`"",
    "-Phase2",
    "-Phase2Dir", "`"$InstallDir`""
) -WorkingDirectory $env:TEMP -WindowStyle Hidden

if (-not $Quiet) {
    Write-Host "Uninstall complete. Reopen the terminal for PATH changes to take effect."
}
exit 0
