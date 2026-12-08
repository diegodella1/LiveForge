param([string] $PortableFixture, [string] $MediaTools, [switch] $CheckEncoder)

$ErrorActionPreference = 'Stop'

function Wait-ForProcess($Process, [string] $Description, [int] $Timeout) {
    if (!$Process.WaitForExit($Timeout * 1000)) {
        $Process.Kill($true)
        throw "$Description did not finish within $Timeout seconds."
    }
    if ($Process.ExitCode -ne 0) {
        throw "$Description failed with exit code $($Process.ExitCode)."
    }
}

$installer = Get-ChildItem 'dist/*-setup.exe' | Select-Object -First 1
if (!$installer) {
    throw 'Windows setup executable is missing.'
}
$sbom = Get-Content 'dist/windows-x64.spdx.json' -Raw | ConvertFrom-Json
$installerEntry = $sbom.packages | Where-Object { $_.SPDXID -eq 'SPDXRef-Installer' }
$installerHash = (Get-FileHash $installer.FullName -Algorithm SHA256).Hash
$sbomHash = ($installerEntry.checksums | Where-Object { $_.algorithm -eq 'SHA256' }).checksumValue
if ($installerEntry.packageFileName -ne $installer.Name -or $sbomHash -ne $installerHash) {
    throw 'The SPDX inventory does not describe this setup executable.'
}

Write-Host 'Installing LiveForge'
$install = Start-Process $installer.FullName -ArgumentList '/S' -PassThru
Wait-ForProcess $install 'Windows setup' 120

$installRoot = Join-Path $env:LOCALAPPDATA 'Programs/LiveForge'
$binary = Join-Path $installRoot 'app/liveforge.exe'
$controls = Join-Path $installRoot 'app/qml/QtQuick/Controls/qtquickcontrols2plugin.dll'
if (!(Test-Path $controls)) {
    throw 'The Qt Quick Controls plugin is missing from the installed application.'
}
$installedPackages = @(Get-Content (Join-Path $installRoot 'app/third-party/MSYS2-packages.txt'))
$inventoryPackages = @($sbom.packages | Where-Object { $_.SPDXID -like 'SPDXRef-Component-*' } |
    ForEach-Object { "$($_.name) $($_.versionInfo)" })
if (!$installedPackages.Count -or !$inventoryPackages.Count -or
        (Compare-Object $installedPackages $inventoryPackages -CaseSensitive)) {
    throw 'The installed runtime package list differs from the SPDX inventory.'
}
$menu = [Environment]::GetFolderPath('Programs')
if (!(Test-Path (Join-Path $menu 'LiveForge.lnk'))) {
    throw 'The LiveForge Start menu shortcut was not installed.'
}

$work = New-Item -ItemType Directory -Path (Join-Path $env:RUNNER_TEMP 'liveforge-installed')
$testPath = $env:Path
if ($MediaTools) {
    $testPython = (Get-Command python.exe -CommandType Application | Select-Object -First 1).Source
}
$env:Path = "$env:SystemRoot\System32;$env:SystemRoot"
$env:QT_QPA_PLATFORM = 'windows'
$env:QT_QUICK_BACKEND = 'software'
$env:QT_FORCE_STDERR_LOGGING = '1'
$env:QT_DEBUG_PLUGINS = '1'
$env:QML_IMPORT_TRACE = '1'
$env:GST_DEBUG = 'GST_REGISTRY:4,GST_PLUGIN_LOADING:4'
$env:GST_REGISTRY = Join-Path $work.FullName 'gstreamer-registry.bin'
Remove-Item Env:QT_PLUGIN_PATH, Env:QML_IMPORT_PATH, Env:QML2_IMPORT_PATH, Env:GST_PLUGIN_PATH, Env:GST_PLUGIN_PATH_1_0, `
    Env:GST_PLUGIN_SYSTEM_PATH, Env:GST_PLUGIN_SYSTEM_PATH_1_0 -ErrorAction SilentlyContinue

function Invoke-LiveForge([string] $Arguments, [string] $LogName = 'liveforge', [int] $Timeout = 45) {
    Write-Host "Running LiveForge $Arguments"
    $process = Start-Process $binary -ArgumentList $Arguments -WorkingDirectory $work.FullName `
        -RedirectStandardOutput "$work/$LogName-out.log" -RedirectStandardError "$work/$LogName.log" -PassThru
    try {
        Wait-ForProcess $process "LiveForge $Arguments" $Timeout
    } catch {
        Get-Content "$work/$LogName-out.log" -Tail 50
        Get-Content "$work/$LogName.log" -Tail 120
        throw
    }
}

Invoke-LiveForge '--version'
Invoke-LiveForge '--system-check'
$systemCheck = Get-Content "$work/liveforge-out.log" -Raw | ConvertFrom-Json
if (!$systemCheck.gstreamer -or !$systemCheck.checks) {
    throw 'The installed app did not report its media components.'
}
foreach ($inputId in @('http', 'hls', 'rtmp-input')) {
    $networkInput = $systemCheck.checks | Where-Object { $_.id -eq $inputId }
    if (!$networkInput.available) { throw "The installer is missing $inputId input components." }
}
$legacyInput = $systemCheck.checks | Where-Object { $_.id -eq 'mpeg-program-stream' }
if (!$legacyInput.available) {
    throw 'The installed MPEG Program Stream playback components are unavailable.'
}
$deinterlacer = $systemCheck.checks | Where-Object { $_.id -eq 'deinterlace' }
if (!$deinterlacer.available) {
    throw 'The installed interlaced video input component is unavailable.'
}
$writeCheck = New-Item -ItemType Directory -Path (Join-Path $work.FullName 'write-check')
Invoke-LiveForge '--check-recording-write write-check'
if (Get-ChildItem $writeCheck.FullName -Force) {
    throw 'The recording write check left a temporary file behind.'
}
if ($CheckEncoder) {
    Invoke-LiveForge '--check-encoder 1 --encoder-count 2' 'installed-encoder'
    $encoderCheck = Get-Content "$work/installed-encoder-out.log" -Raw | ConvertFrom-Json
    if (!$encoderCheck.finished -or @($encoderCheck.frames).Count -ne 2 -or
            $encoderCheck.frames[0] -ne 60 -or $encoderCheck.frames[1] -ne 60 -or $encoderCheck.slowestFps -le 0) {
        throw 'The installed app did not measure both independent H.264 encoders.'
    }
}
foreach ($graphic in @('lower-third', 'ticker', 'clock', 'scoreboard')) {
    $source = Join-Path $PSScriptRoot "../../assets/$graphic.html"
    $installed = Join-Path (Split-Path -Parent $binary) "graphics/$graphic.html"
    if (!(Test-Path $installed) -or (Get-FileHash $installed).Hash -ne (Get-FileHash $source).Hash) {
        throw "The installed $graphic template differs from the source template."
    }
}
Copy-Item (Join-Path $PSScriptRoot '../../examples/first-show') -Destination $work.FullName -Recurse
Invoke-LiveForge '--project first-show/First-show.lfproject --ui-snapshot workspace.png'
if ((Get-Item "$work/workspace.png").Length -lt 1024) {
    throw 'The installed app did not render the workspace.'
}
Invoke-LiveForge '--project-history history.liveforge'
Invoke-LiveForge '--project-portability-test'
Invoke-LiveForge '--pdf-input-test installed-pdf'
Invoke-LiveForge '--input-canvas-test installed-canvas'
Invoke-LiveForge '--remote-control-test' 'installed-m5-remote-ptz'
Invoke-LiveForge '--title-data-feed-test' 'installed-m5-title-feeds'
# The HTML data probe can spend up to 112 seconds waiting for renders across its stages.
Invoke-LiveForge '--web-graphics-data-test' 'installed-m5-html-data' -Timeout 135
if ($MediaTools) {
    $appPath = $env:Path
    $debug = $env:GST_DEBUG
    try {
        $env:Path = "$MediaTools;$testPath"
        $env:GST_DEBUG = '2'
        $script = Join-Path $PSScriptRoot '../../tools/verify_rundown.py'
        & $testPython -u $script $binary "$work/installed-rundown" --runtime-path $appPath --qt-platform windows *> "$work/installed-m5-rundown.log"
        if ($LASTEXITCODE -ne 0) {
            Get-Content "$work/installed-m5-rundown.log" -Tail 120
            throw 'Installed rundown scheduling and recovery verification failed.'
        }
        Write-Host 'Verified installed rundown scheduling, fallback and restart.'
        $script = Join-Path $PSScriptRoot '../../tools/verify_legacy_input.py'
        & $testPython -u $script $binary "$work/installed-legacy" --runtime-path $appPath --qt-platform windows
        if ($LASTEXITCODE -ne 0) { throw 'Installed MPEG-2 and AC-3 playback verification failed.' }
        $script = Join-Path $PSScriptRoot '../../tools/verify_installed_graphics.py'
        $graphics = Join-Path (Split-Path -Parent $binary) 'graphics'
        & $testPython -u $script $binary $graphics "$work/installed-graphics" --runtime-path $appPath --qt-platform windows
        if ($LASTEXITCODE -ne 0) { throw 'Installed HTML graphics verification failed.' }
        & (Join-Path $MediaTools 'ffmpeg.exe') -v error -f lavfi -i 'color=red:s=640x360:r=30' `
            -t 90 -threads 2 -c:v libx264 -preset ultrafast "$work/opaque-canvas-base.mp4"
        if ($LASTEXITCODE -ne 0) { throw 'Could not create the opaque canvas test video.' }
    } finally {
        $env:Path = $appPath
        $env:GST_DEBUG = $debug
    }
    Invoke-LiveForge '--input-canvas-test installed-opaque-canvas --clip opaque-canvas-base.mp4'
}
Invoke-LiveForge '--input-camera-test installed-camera'
if ($PortableFixture) {
    Invoke-LiveForge "--read-portable-fixture `"$PortableFixture`""
    Write-Host 'Opened the Ubuntu portable project fixture in the Windows installation.'
}
$project = Join-Path $work.FullName 'history.liveforge'
$projectHash = (Get-FileHash $project -Algorithm SHA256).Hash
Invoke-LiveForge '--smoke 6 --record program.mkv'
if ((Get-Item "$work/program-00000.mkv").Length -lt 10000) {
    throw 'The installed app did not produce a Program recording.'
}
$timeline = Get-Content "$work/program.timeline.json" -Raw | ConvertFrom-Json
if ($timeline.version -ne 1 -or $timeline.state -ne 'closed' -or !$timeline.clock_id -or
        $timeline.segments.Count -ne 1 -or $timeline.segments[0].file -ne 'program-00000.mkv') {
    throw 'The installed app did not finalize the Program timeline.'
}

function Uninstall-LiveForge {
    Write-Host 'Uninstalling LiveForge'
    $uninstall = Start-Process (Join-Path $installRoot 'Uninstall.exe') -ArgumentList '/S' -PassThru
    Wait-ForProcess $uninstall 'Windows uninstall' 45
    $until = (Get-Date).AddSeconds(20)
    $shortcut = Join-Path $menu 'LiveForge.lnk'
    while (((Test-Path $binary) -or (Test-Path $shortcut)) -and (Get-Date) -lt $until) {
        Start-Sleep -Milliseconds 200
    }
    if ((Test-Path $binary) -or (Test-Path $shortcut)) {
        throw 'LiveForge or its Start menu shortcut survived uninstall.'
    }
}

$binaryHash = (Get-FileHash $binary -Algorithm SHA256).Hash
Uninstall-LiveForge
if (!(Test-Path $project) -or (Get-FileHash $project -Algorithm SHA256).Hash -ne $projectHash) {
    throw 'The saved project changed during uninstall.'
}

$previous = Join-Path $work.FullName 'LiveForge-0.34.0-windows-x64-setup.exe'
Invoke-WebRequest -Uri 'https://github.com/diegodella1/LiveForge/releases/download/v0.34.0/LiveForge-0.34.0-windows-x64-setup.exe' `
    -OutFile $previous -TimeoutSec 120
if ((Get-FileHash $previous -Algorithm SHA256).Hash -ne '0d5b4e7947041a9c77cb22f24c303ab46beece3e43dbd56ed595505a5036842a') {
    throw 'The previous LiveForge installer checksum is incorrect.'
}
Wait-ForProcess (Start-Process $previous -ArgumentList '/S' -PassThru) 'Previous Windows setup' 120
Invoke-LiveForge '--project-history previous.lfproject'
$previousProject = Join-Path $work.FullName 'previous.lfproject'
$previousProjectHash = (Get-FileHash $previousProject -Algorithm SHA256).Hash
Wait-ForProcess (Start-Process $installer.FullName -ArgumentList '/S' -PassThru) 'Windows upgrade' 120
if ((Get-FileHash $binary -Algorithm SHA256).Hash -ne $binaryHash) {
    throw 'The upgrade did not install the same LiveForge executable as the clean setup.'
}
Invoke-LiveForge '--project previous.lfproject --ui-snapshot migrated.png'
if ((Get-Item "$work/migrated.png").Length -lt 1024) {
    throw 'The upgraded app did not render the workspace with the previous project.'
}
Uninstall-LiveForge
if (!(Test-Path $previousProject) -or (Get-FileHash $previousProject -Algorithm SHA256).Hash -ne $previousProjectHash) {
    throw 'The previous project changed during upgrade or uninstall.'
}
