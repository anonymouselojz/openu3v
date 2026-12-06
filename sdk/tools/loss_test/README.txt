====================================================================
 U3V Multi-Camera Frame-Loss Test (Windows x64)
====================================================================

Source: sdk\tools\loss_bench.c   (built with -DU3V_BUILD_TOOLS=ON)
Sweep:  sdk\tools\loss_test\loss_sweep.ps1

Purpose
-------
Stream from several U3V cameras at the same time, at a resolution you
choose, free-running or under a synchronized external trigger, and
report the frame-loss rate for each camera and in total. Use it to
confirm whether a given "number of cameras x frame rate x ROI"
configuration runs without dropping frames on your host, and to find
the largest ROI that stays completely loss-free.

Frame loss is measured exactly from the image sequence number: any gap
in the sequence is a dropped frame, and any frame the camera reports as
incomplete is counted as not usable. No image is saved by default, so
disk speed does not affect the measurement.


Contents of a built bundle
--------------------------
  loss_bench.exe      Multi-camera loss benchmark
  u3v_cam.dll         U3V camera runtime, matching SDK version
  libusb-1.0.dll      USB backend
  loss_sweep.ps1      Sweep several ROIs, report which are loss-free
  README.txt          This file


Requirements
------------
  - Windows 10/11 x64
  - One or more U3V cameras on USB3 ports
  - Each camera's U3V interface bound to the WinUSB driver. If a camera
    is bound to a vendor U3V driver installed by other vision software,
    this tool cannot open it and reports
    "Failed to claim control interface: LIBUSB_ERROR_NOT_SUPPORTED".
    See Troubleshooting below.
  - For external-trigger tests: a trigger signal wired to the camera
    trigger line, common to all cameras for synchronized capture


Quick start
-----------
Open a terminal in this folder. The recommended entry point is the
sweep script, which handles camera settling and stop conditions for you
(see "Notes on running the executable directly" if you prefer the raw
command line).

  1) Free-run, all cameras found, 20 seconds per resolution:

       powershell -ExecutionPolicy Bypass -File loss_sweep.ps1 -Seconds 20

  2) Eight cameras, synchronized external trigger on Line1, 3600 frames
     per camera per resolution:

       powershell -ExecutionPolicy Bypass -File loss_sweep.ps1 ^
                  -Cameras 8 -Trigger -Source 1 -Falling -Frames 3600

The script prints one row per resolution and a summary:

       ROI          Cams Good MinFps LossPct  MBps Verdict
       1456 x 1088     8 ...     ...   0.000 ...   PASS
       ...
       Largest loss-free config: 1456 x 544  (381.0 MB/s aggregate)

  PASS      this configuration ran without a single lost frame
  LOSS      frames were lost; the loss rate is in LossPct
  NO-DATA   at least one camera returned no frames at all, so there was
            nothing to measure. This is NOT a pass - see Troubleshooting.

Edit the resolution list ($Rois) near the top of the script to test the
sizes you care about. Use at least 15 seconds (or 900 frames) per
setting; shorter runs are dominated by the start-up transient and are
not representative.


Trigger signal requirements
---------------------------
For a synchronized-trigger measurement to reflect the cameras rather
than the trigger source:

  - Distribute one common trigger to all cameras.

  - The trigger rate must not exceed the frame rate the camera is
    configured for. With 60 fps firmware, a trigger faster than 60 Hz
    causes the camera to skip pulses; the test correctly reports those
    as missing frames, but the cause is the trigger, not the camera.
    Use approximately 59.9 Hz (a 16.7 ms period) rather than exactly
    60 Hz.

  - Use a hardware-timed trigger source - hardware PWM, a timer
    peripheral, or an FPGA / PLC output - rather than a software GPIO
    toggle. This matters more as the ROI grows: at large ROI the sensor
    readout occupies nearly the whole frame period, leaving very little
    margin, so timing jitter in the trigger can make the camera skip
    pulses. At small ROI the margin is generous and jitter is absorbed.

  - Provide adequate drive for all trigger inputs - a buffer or a
    per-camera opto-isolator - and a common ground between the trigger
    source and the cameras. A single unbuffered 3.3 V GPIO driving eight
    trigger inputs produces degraded edges and intermittent missed
    triggers.

  - Either edge may be used. Select it with --falling / -Falling; if a
    run produces no frames, try the other edge and confirm the line
    number with --source / -Source.


Reading the report
------------------
The executable ends with one row per camera and a total line:

  Good     frames received complete
  Torn     frames received but incomplete (not usable)
  Gap      frames missing from the sequence (dropped)
  Proto    transport errors
  Loss%    (Torn + Gap) / expected, per camera
  fps      completed frames per second
  MB/s     data rate for that camera

Always check Good before reading the verdict. A camera that received no
trigger produces no frames, and therefore also no losses - which on its
own reads as 0.000%. The sweep script applies this check for you and
reports NO-DATA; if you run the executable directly, apply it yourself.

Also check fps. Under an external trigger, fps well below the trigger
rate means the camera is not converting every pulse into a frame, which
points at the trigger signal rather than at USB bandwidth.


Notes on running the executable directly
----------------------------------------
The sweep script exists because three details of the raw command line
are easy to get wrong:

  1. --frames and --seconds are independent stop conditions, and the
     run ends at whichever is reached first. --seconds does not raise
     the default 3600-frame target. For a fixed-duration test, pass a
     large --frames as well:

       loss_bench.exe --width 1456 --height 200 --seconds 30 ^
                      --frames 100000000

     Otherwise, if the cameras run at different rates, the fast ones
     reach the frame target and exit while the slow ones keep
     streaming, and the aggregate MB/s understates the true
     simultaneous load.

  2. Cameras need one acquisition cycle to settle after a
     reconfiguration - a change of ROI, or a switch between trigger
     mode and free-run. Discard the first run after any such change,
     or repeat a run that reports no frames.

  3. A run in which no frames arrived is reported as
     "Verdict: PASS (0 frames lost)", because no frames also means no
     losses. Treat Good = 0 as no data, not as a pass.


Reference measurements
----------------------
Two U3V1456-60GM (IMX296) cameras with 60 fps firmware, on a host with
two independent USB3 controllers, Bayer 8-bit.

Free-run, both cameras streaming simultaneously, 15 s per setting:

    ROI            per camera   aggregate   frame loss
    1456 x 1088     94.9 MB/s   189.8 MB/s     0.000 %
    1456 x  544     47.6 MB/s    95.1 MB/s     0.000 %
    1456 x  400     34.9 MB/s    69.6 MB/s     0.000 %
    1456 x  300     26.2 MB/s    52.3 MB/s     0.000 %
    1456 x  200     17.5 MB/s    34.9 MB/s     0.000 %

Synchronized external trigger at 59.9 Hz, 1456 x 200, 3600 frames:

    Good 3600   Torn 0   Gap 0   Proto 0   loss 0.000 %   59.4 fps

Scaling the per-camera rates to eight cameras at 60 fps gives the
bandwidth to budget for:

    1456 x  200     approx. 140 MB/s
    1456 x  300     approx. 210 MB/s
    1456 x  400     approx. 279 MB/s
    1456 x  544     approx. 381 MB/s
    1456 x 1088     approx. 760 MB/s

A single USB3 Gen1 controller sustains roughly 350-400 MB/s in
practice, so ROIs up to about 1456 x 400 leave comfortable margin on one
controller. Spreading the cameras across two or more independent USB3
controllers roughly doubles the available headroom. These figures are a
starting point for planning; the measurement on your own host is the
one that counts.


All options
-----------
  --cameras N        number of cameras to use (default: all found)
  --width W          ROI width  (default 1456)
  --height H         ROI height (default 200)
  --offset-x X       ROI x offset (default 0)
  --offset-y Y       ROI y offset (default 0)
  --format F         mono8 | mono10 | mono12 |
                     bayerrg8/gr8/gb8/bg8 | ...10 | ...12 (default bayerrg8)
                     NOTE: current firmware delivers 8-bit only (Mono8 and
                     8-bit Bayer). The tool will accept a 10/12-bit name and
                     write it, but the format is not verified by read-back,
                     so a run that appears to succeed may still be 8-bit.
                     Use mono8 or a bayer**8 format for real measurements.
  --trigger          external hardware trigger (else free-run)
  --source N         trigger line 0..3 (default 0)
  --falling          trigger on falling edge (default rising)
  --software         software trigger issued by the tool (no wiring needed;
                     round-trip limited, so not a frame-rate measurement)
  --sw-rate HZ       software trigger rate
  --exposure US      exposure microseconds (default 5000)
  --gain G           analog gain (default 0)
  --frames N         per-camera frame target (default 3600)
  --seconds S        wall-clock cap in seconds (default 0 = off)
  --timeout MS       per-frame grab timeout (default 2000)
  --save             save 1 frame in 30 per camera
  --save-dir DIR     output directory for --save (default capture)
  --help

loss_sweep.ps1 takes -Cameras, -Format, -Frames, -Seconds, -Exposure,
-Gain, -Timeout, -Trigger, -Source, -Falling and -NoWarmup, and passes
them through. Point it at a differently named executable with -Exe.

Always pass an exposure time and a non-zero gain (for example
-Exposure 10000 -Gain 16). With zero gain or too little exposure the
camera may return no usable frames, especially under trigger, and the
run then reports NO-DATA rather than a bandwidth result.

  - The test drives the cameras that are physically connected. To
    measure eight cameras at once, connect eight cameras.
  - --cameras N selects the first N cameras in enumeration order; there
    is no way to choose specific cameras. Do not run two instances at
    once to split the cameras between them - both would claim the same
    indices and the second would fail to open.


Troubleshooting
---------------
  "Found 0 U3V camera(s)"
      Check the USB3 connection, and that no other application
      currently has the camera open.

  "Failed to claim control interface: LIBUSB_ERROR_NOT_SUPPORTED"
      That camera's U3V interface is not bound to WinUSB - typically
      because another vendor's vision software installed its own U3V
      driver. In Device Manager, find the camera's "USB3 Vision Device"
      interface and bind it to WinUSB, then replug the camera. Note
      that this makes the camera unavailable to software that requires
      the other driver.

  NO-DATA, or a run with Good = 0
      Under external trigger: confirm the signal is present, that it
      reaches the line selected with --source, and try the other edge
      (--falling). Confirm the trigger rate does not exceed the
      camera's configured frame rate.
      In free-run: repeat the run once - the cameras may still have
      been settling after a reconfiguration.

  Loss appears only under trigger, not in free-run at the same or a
  higher data rate
      This points at the trigger signal, not at USB bandwidth. See
      "Trigger signal requirements" above - in particular, use a
      hardware-timed source and keep the trigger rate below the
      camera's configured frame rate.

  Loss grows as more cameras are added
      Total USB throughput depends on the host USB controller and hub
      layout. Spread the cameras across more than one USB3 controller,
      or reduce the ROI height. To check the topology in Device
      Manager, choose View -> Devices by connection and see whether all
      cameras hang off the same xHCI controller.
