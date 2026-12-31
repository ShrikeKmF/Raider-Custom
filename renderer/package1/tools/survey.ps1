<#
RTG renderer package 1: member PC survey.

Collects hardware and Arma settings that matter for the renderer tests and writes
rtg-survey.json to your Desktop. It reads only; it changes nothing.
Left out on purpose: PC name, Windows user name, Arma profile name, serial numbers.
Read the file before you send it.

  powershell -ExecutionPolicy Bypass -File .\survey.ps1
#>
$ErrorActionPreference = 'SilentlyContinue'

$cpu = Get-CimInstance Win32_Processor | Select-Object -First 1
$os = Get-CimInstance Win32_OperatingSystem
$mem = @(Get-CimInstance Win32_PhysicalMemory)

# Video memory: the WMI value stops at 4 GB, so read the driver's registry entry instead.
$gpus = @()
Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}' |
    Where-Object { $_.PSChildName -match '^\d{4}$' } | ForEach-Object {
        $p = Get-ItemProperty $_.PSPath
        if ($p.DriverDesc) {
            $gpus += [ordered]@{
                name = $p.DriverDesc
                driver = $p.DriverVersion
                vram_gb = if ($p.'HardwareInformation.qwMemorySize') { [math]::Round($p.'HardwareInformation.qwMemorySize' / 1GB, 1) } else { $null }
            }
        }
    }

$displays = @(Get-CimInstance Win32_VideoController | Where-Object { $_.CurrentHorizontalResolution } | ForEach-Object {
    [ordered]@{ width = $_.CurrentHorizontalResolution; height = $_.CurrentVerticalResolution; refresh_hz = $_.CurrentRefreshRate }
})

# Arma install: version and the kind of drive it sits on.
$arma = [ordered]@{}
$main = (Get-ItemProperty 'HKLM:\SOFTWARE\WOW6432Node\bohemia interactive\arma 3').main
if ($main -and (Test-Path (Join-Path $main 'arma3_x64.exe'))) {
    $arma.version = (Get-Item (Join-Path $main 'arma3_x64.exe')).VersionInfo.FileVersion
    $letter = $main.Substring(0, 1)
    $disk = Get-Partition -DriveLetter $letter | Get-Disk
    $pd = Get-PhysicalDisk | Where-Object { $_.DeviceId -eq "$($disk.Number)" }
    $arma.drive = [ordered]@{ media = "$($pd.MediaType)"; bus = "$($pd.BusType)" }
} else {
    $arma.version = 'not found: please type it in from the Arma launcher'
}

# Video settings that change results, from the Arma profile and Arma3.cfg. Names only, no values that identify you.
$docs = [Environment]::GetFolderPath('MyDocuments')
$keys = 'viewDistance|preferredObjectViewDistance|shadowZDistance|terrainGrid|sceneComplexity|preferredFPS|Resolution_W|Resolution_H|refresh|GPU_MaxFramesAhead|GPU_DetectedFramesAhead|vsync|fsaa|ppAA|ppSSAO|ppCaustics|ppBloom|ppDOF|ppRadialBlur|ppSharpen|textureQuality|objectsQuality|shadowQuality|HDRPrecision|particlesQuality|cloudsQuality|pipQuality|dynamicLightsQuality|terrainQuality'
$found = [ordered]@{}
$files = @(Get-ChildItem (Join-Path $docs 'Arma 3') -Filter '*.Arma3Profile' -File) +
         @(Get-ChildItem (Join-Path $docs 'Arma 3 - Other Profiles') -Recurse -Filter '*.Arma3Profile' -File) +
         @(Get-ChildItem (Join-Path $docs 'Arma 3') -Filter 'Arma3.cfg' -File)
foreach ($f in $files) {
    foreach ($line in Get-Content $f.FullName) {
        if ($line -match "^\s*($keys)\s*=\s*([^;]+);") { $found[$matches[1]] = $matches[2].Trim() }
    }
}
$arma.settings = $found

$power = (powercfg /getactivescheme) -replace '^.*\((.*)\).*$', '$1'
$hags = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers').HwSchMode

$out = [ordered]@{
    survey_version = 1
    taken = (Get-Date).ToString('yyyy-MM-dd')
    cpu = [ordered]@{ name = $cpu.Name.Trim(); cores = $cpu.NumberOfCores; threads = $cpu.NumberOfLogicalProcessors; max_mhz = $cpu.MaxClockSpeed }
    ram = [ordered]@{ total_gb = [math]::Round(($mem | Measure-Object Capacity -Sum).Sum / 1GB); sticks = $mem.Count; mhz = ($mem | Select-Object -First 1).ConfiguredClockSpeed }
    gpus = $gpus
    displays = $displays
    windows = [ordered]@{ caption = $os.Caption; build = $os.BuildNumber; power_plan = $power; gpu_scheduling = if ($hags -eq 2) { 'on' } elseif ($hags -eq 1) { 'off' } else { 'unknown' } }
    arma = $arma
}

$path = Join-Path ([Environment]::GetFolderPath('Desktop')) 'rtg-survey.json'
$out | ConvertTo-Json -Depth 6 | Set-Content -Path $path -Encoding UTF8
Write-Host "Saved $path. Open it, check it, then send it with your answers to the questions in SURVEY.md."
