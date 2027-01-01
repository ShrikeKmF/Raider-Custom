<#
RTG renderer package 1: record frame times and CPU load while Arma runs.

Runs PresentMon (frame times) and typeperf (load per logical core and per Arma thread)
side by side, then removes this PC's name from the typeperf file.

  .\capture.ps1 -Label yaab_ovd3000_run1 -Seconds 90 -Delay 10

Start it, switch to Arma, start the benchmark. Recording begins after -Delay seconds.
Needs an administrator PowerShell (PresentMon reads Windows event tracing).
Download PresentMon from https://github.com/GameTechDev/PresentMon/releases and put the
console exe next to this script as PresentMon.exe, or pass -PresentMon with its path.
#>
param(
    [Parameter(Mandatory = $true)][string]$Label,
    [int]$Seconds = 60,
    [int]$Delay = 5,
    [string]$PresentMon = (Join-Path $PSScriptRoot 'PresentMon.exe'),
    [string]$OutDir = (Join-Path $PSScriptRoot '..\results\local')
)
$ErrorActionPreference = 'Stop'

if ($Label -notmatch '^[A-Za-z0-9_\-]+$') { throw 'Label: use letters, digits, - and _ only.' }
if (-not (Test-Path $PresentMon)) { throw "PresentMon not found at $PresentMon" }
if (-not (Get-Process arma3_x64 -ErrorAction SilentlyContinue)) { throw 'Arma 3 (arma3_x64) is not running.' }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

$frames = Join-Path $OutDir "$Label.frames.csv"
$cores = Join-Path $OutDir "$Label.cores.csv"

# PresentMon 2.x console options. If it rejects one, run PresentMon.exe --help and adjust.
$pmArgs = @('--process_name', 'arma3_x64.exe', '--output_file', "`"$frames`"",
            '--delay', $Delay, '--timed', $Seconds, '--terminate_after_timed', '--no_console_stats')
$pm = Start-Process -FilePath $PresentMon -ArgumentList $pmArgs -PassThru -WindowStyle Minimized

Start-Sleep -Seconds $Delay
$tpArgs = @('"\Processor(*)\% Processor Time"', '"\Thread(arma3_x64/*)\% Processor Time"',
            '-si', '1', '-sc', $Seconds, '-f', 'CSV', '-o', "`"$cores`"", '-y')
$tp = Start-Process -FilePath 'typeperf.exe' -ArgumentList $tpArgs -PassThru -WindowStyle Hidden

Write-Host "Recording $Seconds s after a $Delay s delay..."
$pm.WaitForExit()
$tp.WaitForExit()

if (Test-Path $cores) {
    $text = Get-Content -Raw $cores
    $text = $text -replace [regex]::Escape("\\$env:COMPUTERNAME\"), '\\PC\'
    Set-Content -Path $cores -Value $text -Encoding UTF8
}
Write-Host "Saved:`n  $frames`n  $cores"
