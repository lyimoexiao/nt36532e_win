# Novatek NT36523E Controller Driver for Windows

The `muyu` branch adapts the driver for the Xiaomi Pad 7 Pro NT36532 over SPI.
The ACPI device ID is `ACPI\NTTS3653` and the touch range is 3200 × 2136.
Use `novatek_nt36532_o81_fw_tm.bin` from the Tianma variant's Android `odm`
image. The ARM64 package builds against KMDF 1.33 for the muyu WinPE test.
Touch input and pen behavior still need hardware validation.

In this repository you can find the NT36523E controller driver for Windows (KMDF).
This driver only works with NT36523E controller found in Xiaomi Pad 6S Pro 12.4. For now, it only works with 3048x2032 resolution.

This repository has been forked from https://github.com/theR4K/SynapticsTouch for the base and modified to work with Focal Tech digitizers, and again it was forked from https://github.com/gus33000/FocalTechTouch.
Rest of the README is from the original fork. 

## Disclaimer
This driver is not finished.
It contains debug code and might be missing comments as well.
Tracing has been replaced with KdPrintEx for various reason making development easier on some versions of Windows.

Have fun =)
