# Novatek NT36523E Controller Driver for Windows

The `muyu` branch adapts the driver for the Xiaomi Pad 7 Pro NT36532 over SPI.
The ACPI device ID is `ACPI\NTTS3653` and the touch range is 3200 × 2136.
Use `novatek_nt36532_o81_fw_tm.bin` from the Tianma variant's Android `odm`
image. The ARM64 package builds against KMDF 1.33 for the muyu WinPE test.
Build the SPI-only muyu DSDT and driver together. Define `MUYU_THP` for
all driver sources, as in `tools/build_muyu_touch.ps1` in Mu-Silicium.
This build uses a passive KMDF timer in D0. It requires the NT36532E
chip ID and a valid matrix header during startup. The driver reads the
60 by 40 matrix described in the `zeroHYH/muyu-mainline` touchscreen patch,
estimates finger positions and tracks up to ten contacts. Pen input is
disabled in this mode. SPI transfers and touch input need hardware validation.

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
