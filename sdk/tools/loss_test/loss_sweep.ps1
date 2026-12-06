<#
  loss_sweep.ps1 - Sweep several ROI sizes and report which ones are loss-free.

  Runs u3v_loss_test.exe once per resolution in $Rois, parses the result, and
  prints a PASS / LOSS / NO-DATA table so you can pick the largest ROI that
  stays at 0.000%.

  Usage (from the folder that holds the executable):

    # free-run, all cameras found, 20 s per resolution
    powershell -ExecutionPolicy Bypass -File loss_sweep.ps1 -Seconds 20

    # eight cameras, synchronized external trigger on Line1, 3600 frames each
    powershell -ExecutionPolicy Bypass -File loss_sweep.ps1 `
        -Cameras 8 -Trigger -Source 1 -Falling -Frames 3600

  Edit $Rois below to the sizes you want to characterize.

  Runs the loss_bench.exe next to this script (or pass -Exe to point elsewhere).

  This script deliberately does three things beyond the bare executable. Since
  the executable was fixed at source (three-state verdict incl. NO-DATA, and
  --seconds overriding the default frame target), items 1-2 are now belt-and-
  suspenders, but are kept so the script behaves correctly against an older exe:

    1. It always passes BOTH --frames and --seconds, so a time-boxed run never
       stops early at the default 3600-frame target, and a frame-target run has
       a wall-clock safety cap if the trigger signal never arrives.

    2. It treats a run in which any camera returned zero frames as NO-DATA, not
       as a pass. A camera that never received a trigger reports no frames and
       therefore also no losses, which on its own would read as 0.000% loss.

    3. It discards a warm-up run, and retries once if a camera reports zero
       frames. Cameras need one acquisition cycle to settle after switching
       between trigger mode and free-run, so the first run after a mode change
       is not trustworthy.
#>
param(
  [int]    $Cameras  = 0,          # 0 = all cameras found
  [string] $Format   = "bayerrg8",
  [int]    $Frames   = 3600,       # per-camera frame target
  [int]    $Seconds  = 0,          # >0 = time-boxed run instead of a frame target
  [int]    $Exposure = 5000,
  [int]    $Gain     = 0,             # analog gain (raw units; IMX296 range 0-480)
  [int]    $Timeout  = 2000,
  [switch] $Trigger,
  [int]    $Source   = 0,
  [switch] $Falling,
  [switch] $NoWarmup,              # skip the discarded warm-up run
  [string] $Exe      = ".\loss_bench.exe"
)

if (-not (Test-Path $Exe)) { Write-Error "Not found: $Exe"; exit 1 }

# A frame target large enough that a time-boxed run never reaches it.
$FRAMES_UNLIMITED = 100000000

# Wall-clock safety cap for frame-target runs, so a missing trigger signal
# cannot leave the test spinning on timeouts forever. Assumes at least 5 fps.
$safetySeconds = [Math]::Max(60, [int]($Frames / 5))

# ROIs to test, largest first. Add/remove rows freely (width,height).
$Rois = @(
  @(1456,1088),
  @(1456, 720),
  @(1456, 544),
  @(1456, 400),
  @(1456, 300),
  @(1456, 200),
  @(1280, 720),
  @(1024, 200),
  @( 640, 200)
)

function Build-Args([int]$w, [int]$h) {
  $a = @("--width",$w,"--height",$h,"--format",$Format,
         "--exposure",$Exposure,"--gain",$Gain,"--timeout",$Timeout)
  if ($Cameras -gt 0) { $a += @("--cameras",$Cameras) }
  if ($Seconds -gt 0) {
    $a += @("--seconds",$Seconds,"--frames",$FRAMES_UNLIMITED)
  } else {
    $a += @("--frames",$Frames,"--seconds",$safetySeconds)
  }
  if ($Trigger) { $a += @("--trigger","--source",$Source) }
  if ($Falling) { $a += "--falling" }
  return $a
}

function Invoke-Run([int]$w, [int]$h, [switch]$Quiet) {
  $out = & $Exe @(Build-Args $w $h)
  if (-not $Quiet) { $out | Write-Host }

  # Per-camera rows: index model/sn good torn gap proto loss% fps mb/s
  $cams = @()
  foreach ($line in $out) {
    $m = [regex]::Match($line,
      '^\s*(\d+)\s+(\S+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+([\d.]+)%\s+([\d.]+)\s+([\d.]+)\s*$')
    if ($m.Success) {
      $cams += [pscustomobject]@{
        Index = [int]$m.Groups[1].Value
        Id    = $m.Groups[2].Value
        Good  = [int]$m.Groups[3].Value
        Torn  = [int]$m.Groups[4].Value
        Gap   = [int]$m.Groups[5].Value
        Proto = [int]$m.Groups[6].Value
        Loss  = [double]$m.Groups[7].Value
        Fps   = [double]$m.Groups[8].Value
        MBps  = [double]$m.Groups[9].Value
      }
    }
  }

  $tot = ($out | Select-String -Pattern 'TOTAL\s+good=(\d+).*loss=([\d.]+)%.*aggregate=([\d.]+) MB/s')
  if ($tot) {
    $g = $tot.Matches[0]
    return [pscustomobject]@{
      Cams      = $cams
      TotalGood = [int]$g.Groups[1].Value
      LossPct   = [double]$g.Groups[2].Value
      MBps      = [double]$g.Groups[3].Value
      Parsed    = $true
    }
  }
  return [pscustomobject]@{ Cams=$cams; TotalGood=0; LossPct=$null; MBps=$null; Parsed=$false }
}

# ---------------------------------------------------------------- warm-up ---
if (-not $NoWarmup) {
  $w0 = $Rois[0][0]; $h0 = $Rois[0][1]
  Write-Host "=== warm-up (discarded) ===" -ForegroundColor DarkGray
  Write-Host "Cameras need one acquisition cycle to settle after a mode change." -ForegroundColor DarkGray
  $null = Invoke-Run $w0 $h0 -Quiet
}

# ------------------------------------------------------------------ sweep ---
$results = @()
foreach ($roi in $Rois) {
  $w = $roi[0]; $h = $roi[1]

  Write-Host ("`n=== {0}x{1} ({2}) ===" -f $w,$h,$Format) -ForegroundColor Cyan
  $r = Invoke-Run $w $h

  # A camera that produced no frames reports no losses either - retry once in
  # case the camera was still settling, then record it as NO-DATA.
  $dead = @($r.Cams | Where-Object { $_.Good -eq 0 })
  if ($r.Parsed -and $dead.Count -gt 0) {
    Write-Host ("  {0} camera(s) returned no frames - retrying once" -f $dead.Count) -ForegroundColor Yellow
    $r = Invoke-Run $w $h
    $dead = @($r.Cams | Where-Object { $_.Good -eq 0 })
  }

  if (-not $r.Parsed) {
    $verdict = "NO-DATA"; $note = "no summary line"
  } elseif ($r.Cams.Count -eq 0 -or $r.TotalGood -eq 0) {
    $verdict = "NO-DATA"; $note = "no frames received"
  } elseif ($dead.Count -gt 0) {
    $verdict = "NO-DATA"; $note = ("cam {0} received no frames" -f (($dead | ForEach-Object { $_.Index }) -join ','))
  } elseif ($r.LossPct -eq 0) {
    $verdict = "PASS"; $note = ""
  } else {
    $verdict = "LOSS"; $note = ""
  }

  if ($verdict -eq "NO-DATA") {
    Write-Host ("  NO-DATA: {0}" -f $note) -ForegroundColor Red
    if ($Trigger) {
      Write-Host "  Under external trigger, check the trigger line (--source), the edge (--falling)," -ForegroundColor Red
      Write-Host "  and that the signal reaches every camera." -ForegroundColor Red
    }
  }

  $results += [pscustomobject]@{
    ROI     = "$w x $h"
    Format  = $Format
    Cams    = if ($r.Cams.Count -gt 0) { $r.Cams.Count } else { $null }
    Good    = if ($r.Parsed) { $r.TotalGood } else { $null }
    MinFps  = if ($r.Cams.Count -gt 0) { ($r.Cams | Measure-Object Fps -Minimum).Minimum } else { $null }
    LossPct = if ($r.Parsed) { $r.LossPct } else { $null }
    MBps    = if ($r.Parsed) { $r.MBps } else { $null }
    Verdict = $verdict
    Note    = $note
  }
}

Write-Host "`n================ SWEEP SUMMARY ================" -ForegroundColor Yellow
$results | Format-Table ROI,Format,Cams,Good,MinFps,LossPct,MBps,Verdict,Note -AutoSize

$best = $results | Where-Object { $_.Verdict -eq "PASS" } |
        Sort-Object MBps -Descending | Select-Object -First 1
if ($best) {
  Write-Host ("Largest loss-free config: {0}  ({1:N1} MB/s aggregate)" -f $best.ROI, $best.MBps) -ForegroundColor Green
} else {
  Write-Host "No loss-free config in the swept list." -ForegroundColor Red
  Write-Host "Reduce the ROI, or spread the cameras across more than one USB3 controller." -ForegroundColor Red
}

if ($results | Where-Object { $_.Verdict -eq "NO-DATA" }) {
  Write-Host "`nNote: NO-DATA rows are not passes. They mean at least one camera" -ForegroundColor Yellow
  Write-Host "returned no frames at all, so there was nothing to measure." -ForegroundColor Yellow
}
