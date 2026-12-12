#pragma once

#include <wdm.h>
#include <wdf.h>
#include <controller.h>

/*
* Rob Green, a member of the NTDEV list, provides the
* following set of macros that'll keep you from having
* to scratch your head and count zeros ever again.
* Using these defintions, all you'll have to do is write:
*
* interval.QuadPart = RELATIVE(SECONDS(5));
*/

#ifndef ABSOLUTE
#define ABSOLUTE(wait) (wait)
#endif

#ifndef RELATIVE
#define RELATIVE(wait) (-(wait))
#endif

#ifndef NANOSECONDS
#define NANOSECONDS(nanos) \
	(((signed __int64)(nanos)) / 100L)
#endif

#ifndef MICROSECONDS
#define MICROSECONDS(micros) \
	(((signed __int64)(micros)) * NANOSECONDS(1000L))
#endif

#ifndef MILLISECONDS
#define MILLISECONDS(milli) \
	(((signed __int64)(milli)) * MICROSECONDS(1000L))
#endif

#ifndef SECONDS
#define SECONDS(seconds) \
	(((signed __int64)(seconds)) * MILLISECONDS(1000L))
#endif

#define SPI_WRITE_MASK(a)	(a | 0x80)
#define SPI_READ_MASK(a)	(a & 0x7F)

#define ENG_RST_ADDR 0x7FFF80       //0x1FFF80?
#define SWRST_N8_ADDR 0x1FB43E

#define NT36XXX_PAGE_CHIP_INFO	0x1FB104
#define NT36XXX_PAGE_CRC	    0x1FB535

//NT36532E memory map
#define EVENT_BUF_ADDR 0x11C400
/* Phase 2 Host Download */
#define BOOT_RDY_ADDR 0x1FB50D
#define TX_AUTO_COPY_EN 0x1FC925
/* BLD CRC */
#define ILM_LENGTH_ADDR 0x1FB518
#define DLM_LENGTH_ADDR 0x1FB530
#define ILM_DES_ADDR 0x1FB528
#define DLM_DES_ADDR 0x1FB52C
#define G_ILM_CHECKSUM_ADDR 0x1FB500
#define G_DLM_CHECKSUM_ADDR 0x1FB504

#ifdef MUYU_THP
#define NVT_TRANSFER_LEN 4096
#else
#define NVT_TRANSFER_LEN (63 * 1024)
#endif

#define FWBUFFER_SIZE 0x3C000

enum nt36xxx_cmds {
    NT36XXX_CMD_ENTER_SLEEP = 0x11,
    NT36XXX_CMD_ENTER_WKUP_GESTURE = 0x13,
    NT36XXX_CMD_UNLOCK = 0x35,
    NT36XXX_CMD_BOOTLOADER_RESET = 0x69,
    NT36XXX_CMD_SW_RESET = 0xaa,
    NT36XXX_CMD_SET_PAGE = 0xff,
};

enum nt36xxx_spi_events {
    NT36XXX_EVT_REPORT = 0x00,
    NT36XXX_EVT_CRC = 0x35,
    NT36XXX_EVT_CHIPID = 0x7f,
    NT36XXX_EVT_HOST_CMD = 0x50,
    NT36XXX_EVT_HS_OR_SUBCMD = 0x51,   /* Handshake or subcommand byte */
    NT36XXX_EVT_RESET_COMPLETE = 0x60,
    NT36XXX_EVT_FWINFO = 0x78,
    NT36XXX_EVT_PROJECTID = 0x9a,
};

NTSTATUS
NVTLoadFirmwareFile(
    WDFDEVICE FxDevice,
    SPB_CONTEXT* SpbContext
);

int nt36xxx_bootloader_reset(IN SPB_CONTEXT* SpbContext);

int nt36xxx_eng_reset(IN SPB_CONTEXT* SpbContext);

int nt36xxx_set_page(IN SPB_CONTEXT* SpbContext, IN unsigned int pageaddr);

NTSTATUS nvt_set_custom_cmd(SPB_CONTEXT* SpbContext, unsigned char cmd, unsigned short value);
