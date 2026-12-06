<#
  probe.ps1 - U3V transmission test.

  Runs loss_bench in the streaming modes you pick (free-run / software-trigger /
  hardware-trigger) and reports per-camera and total frame loss + throughput.
  PASS only if every requested mode is 0-loss.

  Run it from the folder that holds loss_bench.exe. Examples:
    # free-run + software-trigger (no external trigger rig), 1456x200, 20 s each
    powershell -ExecutionPolicy Bypass -File probe.ps1

    # add the external hardware-trigger path on Line1
    powershell -ExecutionPolicy Bypass -File probe.ps1 -Modes free,software,hardware -Source 1

    # full resolution, longer run, software trigger paced to ~60 Hz
    powershell -ExecutionPolicy Bypass -File probe.ps1 -Height 1088 -Seconds 30 -SwRate 60

  Exit code: 0 if every requested mode is PASS, 1 otherwise.
#>
param(
  [string]   $Exe      = '',                           # loss_bench.exe path (default: next to this script)
  [string[]] $Modes    = @('free','software'),         # any of: free, software, hardware
  [int]      $Cameras  = 0,                            # 0 = all discovered
  [int]      $Width    = 1456,
  [int]      $Height   = 200,
  [string]   $Format   = 'bayerrg8',
  [int]      $Seconds  = 20,                           # per-mode run length
  [int]      $Exposure = 5000,
  [int]      $Gain     = 0,                             # analog gain (raw units; 0 = min)
  [int]      $SwRate   = 0,                            # software-trigger Hz (0 = as fast as possible)
  [int]      $Source   = 0,                            # hardware trigger line 0..3
  [switch]   $Falling,                                 # hardware trigger falling edge
  [int]      $Timeout  = 2000
)
$ErrorActionPreference = 'Stop'

# `-Modes free,software` arrives as one "free,software" string via -File; split it.
$Modes = @($Modes | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim() } | Where-Object { $_ })

if ($Exe) { $exe = (Resolve-Path $Exe).Path } else { $exe = Join-Path $PSScriptRoot 'loss_bench.exe' }
if (-not (Test-Path $exe)) { Write-Error "loss_bench.exe not found next to probe.ps1 (or pass -Exe <path>)."; exit 1 }
$outDir = Split-Path $exe

$stamp = (Get-Date).ToString('yyyyMMdd-HHmmss')
$log   = Join-Path $outDir "probe-$stamp.txt"
"U3V transmission probe  $stamp"                                                                     | Out-File $log
"config: ${Width}x${Height} $Format  exposure=$Exposure  gain=$Gain  seconds=$Seconds  cameras=$Cameras  modes=$($Modes -join ',')" | Out-File $log -Append

$results = @()
foreach ($m in $Modes) {
    if ($m -notin @('free','software','hardware')) { Write-Warning "unknown mode '$m' - skipped"; continue }
    $a = @('--width',$Width,'--height',$Height,'--format',$Format,
           '--exposure',$Exposure,'--gain',$Gain,'--seconds',$Seconds,'--timeout',$Timeout)
    if ($Cameras -gt 0) { $a += @('--cameras',$Cameras) }
    switch ($m) {
        'free'     { }
        'software' { $a += '--software'; if ($SwRate -gt 0) { $a += @('--sw-rate',$SwRate) } }
        'hardware' { $a += @('--trigger','--source',$Source); if ($Falling) { $a += '--falling' } }
    }

    Write-Host ("`n===== mode: {0} =====" -f $m) -ForegroundColor Cyan
    $out = & $exe @a
    $out | Write-Host
    "`n===== mode: $m =====" | Out-File $log -Append
    $out | Out-File $log -Append

    $tot     = ($out | Select-String -Pattern 'TOTAL\s+good=(\d+).*loss=([\d.]+)%.*aggregate=([\d.]+) MB/s')
    $vMatch  = ($out | Select-String -Pattern '^Verdict:\s*(\S+)')
    $verdict = 'NO-DATA'
    if ($vMatch) { $verdict = $vMatch.Matches[0].Groups[1].Value }
    if ($tot) {
        $g = $tot.Matches[0]
        $results += [pscustomobject]@{
            Mode = $m; Good = [int]$g.Groups[1].Value
            LossPct = [double]$g.Groups[2].Value; MBps = [double]$g.Groups[3].Value; Verdict = $verdict
        }
    } else {
        $results += [pscustomobject]@{ Mode=$m; Good=$null; LossPct=$null; MBps=$null; Verdict=$verdict }
    }
}

Write-Host "`n================ PROBE SUMMARY ================" -ForegroundColor Yellow
$results | Format-Table -AutoSize
$results | Format-Table -AutoSize | Out-String | Out-File $log -Append

$fail = @($results | Where-Object { $_.Verdict -ne 'PASS' })
if ($fail.Count -gt 0) {
    Write-Host "PROBE: FAIL - transmission regression or no data (see above)." -ForegroundColor Red
    "RESULT: FAIL" | Out-File $log -Append
    Write-Host ("log: {0}" -f $log) -ForegroundColor DarkGray
    exit 1
} else {
    Write-Host "PROBE: PASS - every requested mode reported 0 frame loss." -ForegroundColor Green
    "RESULT: PASS" | Out-File $log -Append
    Write-Host ("log: {0}" -f $log) -ForegroundColor DarkGray
    exit 0
}
