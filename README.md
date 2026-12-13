# Novatek NT36523E Controller Driver for Windows

The `muyu` branch adapts the driver for the Xiaomi Pad 7 Pro NT36532 over SPI.
The ACPI device ID is `ACPI\NTTS3653` and the touch range is 3200 × 2136.
Use `novatek_nt36532_o81_fw_tm.bin` from the Tianma variant's Android `odm`
image. The ARM64 package builds against KMDF 1.33 for the muyu WinPE test.
Build the muyu DSDT and SPI4 controller together. Define `MUYU_THP` for
all driver sources, as in `tools/build_muyu_touch.ps1` in Mu-Silicium.
This build uses a passive KMDF timer in D0. It requires the NT36532E
chip ID and a valid matrix header during startup. The driver reads the
60 by 40 matrix described in the `zeroHYH/muyu-mainline` touchscreen patch,
estimates finger positions and tracks up to ten contacts. Pen input is
disabled in this mode. GPIO SPI and basic touch worked on the THP8 PE.

### THP16 single-finger recovery

Version `22.39.16.0` can keep a new contact through one empty matrix
within 75 ms of touch-down. A second consecutive empty matrix releases
the contact. For strong samples up to 120 ms apart, the tracker can
retain the ID through a turn even before it has a reliable direction.
This check uses a time-dependent radius capped at 864 pixels for adjacent
samples and 960 pixels across one missed sample. A separate motion check
handles fast reversals. Weak samples can follow established motion across
a single gap when they agree with the predicted position. They cannot
start a contact.

`GapMatches` counts single-finger matches across one missed or invalid
sample. `OnsetRecoveries` counts the subset recovered before the contact
was stable. On an ID change, `LastChangeStep2` records the squared length
of the previous movement in pixels. `LastChangeFlags` stores the number
of invalid frames in bits 0–1. Bits 2, 3 and 4 indicate a missed sample,
a stable contact and a weak contact, respectively.

Offline replay covered 928 trajectories, including a 92,397 µs gap with
a displacement of (732, 334) pixels. The signed ARM64 decoder matched
the compiled C model for all ten slots across 6,293 polls. The gap and
distance came from tablet diagnostics. The replay direction was synthetic.
Check fast turns, quick retaps and weak touches on the panel.

### THP15 single-finger tracking

Version `22.39.15.0` keeps the THP14 joint assignment for multiple
contacts. For a single finger it measures elapsed time between real
samples and allows fast starts and acceleration. Longer jumps require
consistent direction once the finger has a motion history. One missed
sample has a wider distance bound. A weak cluster can follow a moving
finger for up to two frames and cannot start a contact. The tracker
reports measured positions, with no synthetic intermediate points.

The additional range is capped at 1440 pixels for adjacent samples and
2240 pixels across one missed sample. A single-finger gap over 150 ms
starts a new contact. Two taps with no intervening sample can still
look like a swipe. Test both on the panel.

The service parameters include `FastMatches` for retained single-finger
IDs moving at least 800 pixels, `IdChanges` for single-finger replacements,
`LastChangeUs` and `LastChangeDistance2` for the last such interval and
squared distance. `EmptyLifts` counts releases on empty matrices, including
ordinary lifts. `ForcedLifts` counts releases after three invalid or pen
frames. `MaxActiveUs` records the longest gap between successful active
reports. Counters are cumulative and published every three seconds.

### THP13 candidate

Version `22.39.13.0` rotates the 40-row raw matrix by 20 rows before
clustering. `RawRowOffset=20` and `CalibrationVersion=2` identify this
path. `CalMatrix` contains version 2, a reserved zero and six signed Q16
affine coefficients. The driver still accepts a valid version 1 map with
the old swap bit set and applies the affine coefficients only. It never
rotates the matrix twice.

The tracker reserves IDs awaiting a lift report and accounts for missed
frames when matching moving contacts. After header validation, subtype
`0x1D` at event offset 312 skips finger decoding. Three consecutive
missed or pen frames release prior contacts. A failed lift is retried
until the HID cache acknowledges it. These paths have offline coverage.
Touch timing and continuity need validation on the tablet.

### Earlier calibration builds

Version 22.39.10.253 reports the last coordinates on finger lift, contact
IDs 0 through 9 and a 239 by 163 mm panel. It advertises `CalibrationVersion=1`
in the service parameters. The THP9 PE monitor requests targets 1 through 5
using `CalTarget`. A stable single contact held for at least two frames
publishes `CalSample` on lift. Bits 31 through 24 identify the target,
bits 23 through 12 hold Y, and the low 12 bits hold X.

After validation the monitor writes `CalMatrix` as eight little-endian
32-bit integers. The fields are version 1, a flag for swapping the two
20-row halves before clustering, then two rows of three signed Q16 affine
coefficients. The driver accepts the mapping at the start of the next
contact and sets `CalApplied=1`. Calibration is optional and the WinPE
registry is temporary. Check the crosshair result and actual touch on
the device before reusing a mapping.

Version 22.39.10.254 includes the 20-row half-swap measured on the
muyu Tianma panel. It uses identity Q16 coefficients. Remove `CalMatrix`
from the service parameters before driver startup to run the five-point
test again. A malformed map is ignored. The timer waits 1 ms during
contact and 8 ms when idle, with a longer delay after repeated errors.

Tracking prioritizes strong clusters, matches the closest pairs first
and reserves released IDs for the lift report. A weaker cluster can
continue an existing contact for two frames. An established contact can
survive a single blank frame. The driver restores the last delivered HID
cache when a report fails. `ActiveUs` measures the average active poll
interval. `BadFrames`, `WeakFrames`, `Bridged` and `ReportErrors` track
read failures, weak matches, recovered gaps and reporting errors.

For a test build, use KMDF 1.33 headers, libraries and version macros
consistently. The minimum version in the driver must be 33. The THP6 PE
monitor reads `HKLM\SYSTEM\CurrentControlSet\Services\nt36xxx\Parameters`.
`Load` tracks driver creation through timer setup. `Stage` values 1 to 5
cover resource discovery, SPB, context allocation, settings and controller
startup. Stages 6 to 10 cover reset, chip identity, firmware validation,
upload and a valid matrix header. Stages 11 to 13 cover hardware readiness,
D0 and the first poll. Check `Error`, `Chip`, `Header` and `PollStatus`
alongside the SPI controller's first error in `muyu-pe.log`.

In this repository you can find the NT36523E controller driver for Windows (KMDF).
This driver only works with NT36523E controller found in Xiaomi Pad 6S Pro 12.4. For now, it only works with 3048x2032 resolution.

This repository has been forked from https://github.com/theR4K/SynapticsTouch for the base and modified to work with Focal Tech digitizers, and again it was forked from https://github.com/gus33000/FocalTechTouch.
Rest of the README is from the original fork. 

## Disclaimer
This driver is not finished.
It contains debug code and might be missing comments as well.
Tracing has been replaced with KdPrintEx for various reason making development easier on some versions of Windows.

Have fun =)
