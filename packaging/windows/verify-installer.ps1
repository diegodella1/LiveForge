$ErrorActionPreference = 'Stop'

$installer = Get-ChildItem 'dist/*-setup.exe' | Select-Object -First 1
if (!$installer) {
    throw 'Windows setup executable is missing.'
}
$install = Start-Process $installer.FullName -ArgumentList '/S' -Wait -PassThru
if ($install.ExitCode -ne 0) {
    throw "Windows setup failed with exit code $($install.ExitCode)."
}

$installRoot = Join-Path $env:LOCALAPPDATA 'Programs/LiveForge'
$binary = Join-Path $installRoot 'app/liveforge.exe'
$menu = [Environment]::GetFolderPath('Programs')
if (!(Test-Path (Join-Path $menu 'LiveForge.lnk'))) {
    throw 'The LiveForge Start menu shortcut was not installed.'
}

$work = New-Item -ItemType Directory -Path (Join-Path $env:RUNNER_TEMP 'liveforge-installed')
$env:Path = "$env:SystemRoot\System32;$env:SystemRoot"
$env:QT_QPA_PLATFORM = 'offscreen'
$env:QT_QUICK_BACKEND = 'software'
Remove-Item Env:QT_PLUGIN_PATH, Env:QML_IMPORT_PATH, Env:QML2_IMPORT_PATH, Env:GST_PLUGIN_PATH, Env:GST_PLUGIN_PATH_1_0 -ErrorAction SilentlyContinue

function Invoke-LiveForge([string] $Arguments) {
    $process = Start-Process $binary -ArgumentList $Arguments -WorkingDirectory $work.FullName `
        -RedirectStandardError "$work/liveforge.log" -Wait -PassThru
    if ($process.ExitCode -ne 0) {
        Get-Content "$work/liveforge.log"
        throw "LiveForge exited with code $($process.ExitCode)."
    }
}

Invoke-LiveForge '--ui-snapshot workspace.png'
if ((Get-Item "$work/workspace.png").Length -lt 1024) {
    throw 'The installed app did not render the workspace.'
}
Invoke-LiveForge '--smoke 6 --record program.mkv'
if ((Get-Item "$work/program-00000.mkv").Length -lt 10000) {
    throw 'The installed app did not produce a Program recording.'
}

$uninstall = Start-Process (Join-Path $installRoot 'Uninstall.exe') -ArgumentList '/S' -Wait -PassThru
if ($uninstall.ExitCode -ne 0 -or (Test-Path $binary)) {
    throw 'Windows uninstall failed.'
}
