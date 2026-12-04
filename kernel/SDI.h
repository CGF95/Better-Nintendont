#ifndef __SDI_H__
#define __SDI_H__

#include "global.h"

#define PAGE_SIZE512				512

#define	SDIOHCR_RESPONSE			0x10
#define SDIOHCR_HOSTCONTROL			0x28
#define	SDIOHCR_POWERCONTROL		0x29
#define	SDIOHCR_CLOCKCONTROL		0x2c
#define	SDIOHCR_TIMEOUTCONTROL		0x2e
#define	SDIOHCR_SOFTWARERESET		0x2f
 
#define SDIOHCR_HOSTCONTROL_4BIT	0x02

#define	SDIO_DEFAULT_TIMEOUT		0xe
 
#define IOCTL_SDIO_WRITEHCREG		0x01
#define IOCTL_SDIO_READHCREG		0x02
#define IOCTL_SDIO_READCREG			0x03
#define IOCTL_SDIO_RESETCARD		0x04
#define IOCTL_SDIO_WRITECREG		0x05
#define IOCTL_SDIO_SETCLK			0x06
#define IOCTL_SDIO_SENDCMD			0x07
#define IOCTL_SDIO_SETBUSWIDTH		0x08
#define IOCTL_SDIO_READMCREG		0x09
#define IOCTL_SDIO_WRITEMCREG		0x0A
#define IOCTL_SDIO_GETSTATUS		0x0B
#define IOCTL_SDIO_GETOCR			0x0C
#define IOCTL_SDIO_READDATA			0x0D
#define IOCTL_SDIO_WRITEDATA		0x0E
 
#define SDIOCMD_TYPE_BC				1
#define SDIOCMD_TYPE_BCR			2
#define SDIOCMD_TYPE_AC				3
#define SDIOCMD_TYPE_ADTC			4
 
#define SDIO_RESPONSE_NONE			0
#define SDIO_RESPONSE_R1			1
#define SDIO_RESPONSE_R1B			2
#define SDIO_RESPOSNE_R2			3
#define SDIO_RESPONSE_R3			4
#define SDIO_RESPONSE_R4			5
#define SDIO_RESPONSE_R5			6
#define SDIO_RESPONSE_R6			7
 
#define SDIO_CMD_GOIDLE				0x00
#define	SDIO_CMD_ALL_SENDCID		0x02
#define SDIO_CMD_SENDRCA			0x03
#define SDIO_CMD_SELECT				0x07
#define SDIO_CMD_DESELECT			0x07
#define	SDIO_CMD_SENDIFCOND			0x08
#define SDIO_CMD_SENDCSD			0x09
#define SDIO_CMD_SENDCID			0x0A
#define SDIO_CMD_SENDSTATUS			0x0D
#define SDIO_CMD_SETBLOCKLEN		0x10
#define SDIO_CMD_READBLOCK			0x11
#define SDIO_CMD_READMULTIBLOCK		0x12
#define SDIO_CMD_WRITEBLOCK			0x18
#define SDIO_CMD_WRITEMULTIBLOCK	0x19
#define SDIO_CMD_APPCMD				0x37
 
#define SDIO_ACMD_SETBUSWIDTH		0x06
#define SDIO_ACMD_SENDSCR			0x33
#define	SDIO_ACMD_SENDOPCOND		0x29

#define	SDIO_STATUS_CARD_INSERTED		0x1
#define	SDIO_STATUS_CARD_INITIALIZED	0x10000
#define SDIO_STATUS_CARD_SDHC			0x100000

struct _sdioresponse
{
	u32 rsp_fields[3];
	u32 acmd12_response;
};

struct _sdiorequest
{
	u32 cmd;
	u32 cmd_type;
	u32 rsp_type;
	u32 arg;
	u32 blk_cnt;
	u32 blk_size;
	void *dma_addr;
	u32 isdma;
	u32 pad0;
};

struct _sdiomsg //just there for easy alignment
{
	struct _sdiorequest request;
	ioctlv iovec[3];
	u32 pad0;
	struct _sdioresponse response;
};

s32 SDHCInit( void );
void SDHCShutdown( void );
bool sdio_ReadSectors(sec_t sector, sec_t numSectors,void* buffer);
bool sdio_WriteSectors(sec_t sector, sec_t numSectors,const void* buffer);

/*
 * SD card interface for GameCube ROM hacks.
 * The ARM kernel polls shared memory at SDIF_BASE and performs raw
 * sector reads/writes on the Wii's front SD slot.
 *
 * From the PPC game side this region appears at 0x93026600 (cached)
 * or 0xD3026600 (uncached). Use the uncached address so the ARM
 * sees writes without manual cache flushing.
 */
#define SDIF_BASE		0x13026600
#define SDIF_MAGIC		0x5344494F	/* 'SDIO' */

enum SDIFCommandType
{
	SDIF_CMD_NONE	= 0,
	SDIF_CMD_READ,
	SDIF_CMD_WRITE,
	SDIF_CMD_STATUS,

	/* File-system commands (handled with Nintendont's FATFS driver).
	   sector = file offset, count = byte size, buffer = MEM1 phys addr. */
	SDIF_CMD_READ_FILE	= 0x10,
	SDIF_CMD_WRITE_FILE,
	SDIF_CMD_DELETE_FILE,
	SDIF_CMD_MKDIR,
	SDIF_CMD_FILE_SIZE,		/* returns the file size in cmd->count */
	SDIF_CMD_READ_DIR,		/* lists files in a directory: buffer receives
							   packed SDIF_DIR_ENTRY_LEN-byte ASCII names,
							   count = buffer size in / entry count out */
	SDIF_CMD_READ_SUBDIRS,	/* same as SDIF_CMD_READ_DIR, but lists only the
							   subdirectories of a directory instead of files */

	/* Physical-memory-to-physical-memory copy, done by the ARM directly --
	   no PPC store instructions touch the destination, which is what makes
	   this usable for MEM2: PPC bulk stores into MEM2 DSI-fault on real
	   Nintendont-on-Wii hardware, but the ARM's own bus access to MEM2 is
	   unrestricted, same as its access to MEM1.
	   buffer = source PPC address (cached alias, e.g. 0x80xxxxxx or
	   0x90xxxxxx), sector = destination PPC address (same alias rules),
	   count = byte length. Direction is just whichever side the caller
	   made src vs dst -- MEM1->MEM2 and MEM2->MEM1 use the same command. */
	SDIF_CMD_MEM2_COPY,

	/* Reports the MEM2 region reserved for gz savestate snapshots:
	   buffer = physical base (0 if unavailable), count = size in bytes.
	   See SDIF_GZMEM_BASE below for why this is asked for rather than
	   hardcoded on the game side. */
	SDIF_CMD_GET_GZMEM,

	/* Print a line from the game to the kernel's debug output.
	   buffer = MEM1 address of the text, count = length.

	   The game cannot reach a USB Gecko itself: EXIImm from the game is
	   dispatched by device number in EXI.c and anything that is not a
	   memory card, SRAM/RTC or SP1 is dropped, so an EXI-based gecko
	   driver on the game side writes into nothing. Routing the line here
	   instead gets it onto the same console output the kernel already
	   uses, which is the only path that actually reaches the adapter. */
	SDIF_CMD_LOG,

	/* Copy a whole savestate in one command instead of one round trip per
	   chunk. buffer = MEM1 address of an SDIFChunk array, count = how many,
	   sector = physical base of the MEM2 window to move to or from.

	   SAVE reads the game's memory into the window, LOAD writes it back.
	   Chunks are laid out back to back in the window in table order, so the
	   caller does not pass an offset per chunk.

	   Cache discipline is split between the two sides and neither half works
	   alone: the PPC must write back its chunks before a SAVE and invalidate
	   them after a LOAD, while this side syncs its own view around each copy.
	   Getting that wrong does not fail loudly -- it silently moves stale
	   bytes. */
	SDIF_CMD_SNAPSHOT_SAVE,
	SDIF_CMD_SNAPSHOT_LOAD,
};

/*
 * MEM2 reserved for gz savestate snapshots.
 *
 * 0x12000000 is RealDI's disc front cache (real-disc mode only) and, further
 * up, the Triforce SegaBoot/DIMM buffers -- none of which exist in a normal
 * SD/USB-loaded session, which is the only way twwgz is ever used. Ends well
 * below SegaBoot (0x12A80000) and the always-live DI read buffer
 * (0x12E80000).
 *
 * This is a real reservation, not scavenging: the game side asks for it via
 * SDIF_CMD_GET_GZMEM instead of hardcoding an address, so the kernel can
 * refuse (returning 0) in the modes where the region genuinely is in use.
 * The previous approach -- the game probing MEM2 for an apparently-free
 * window -- picked 0x13618000 and silently overran into IOS's own memory at
 * 0x13620000, hanging the console on any write crossing that line; a probe
 * cannot tell "free" from "not touched in the last two seconds."
 */
/* Computed, not fixed: everything at SDIF_GZMEM_FLOOR is the memcard
 * emulation image followed by the ISO read cache, and the memcard's size is
 * a user config option (up to 16MB per slot, MEM_CARD_SIZE) that can run
 * well past the nominal cache budget. Starting after whichever of the two
 * reaches higher keeps a large emulated card from silently landing inside
 * this region. The ceiling is the DI read buffer, which is always live; the
 * RealDI front cache and the Triforce SegaBoot/DIMM buffers sit below it but
 * only exist in modes SDIF_CMD_GET_GZMEM already refuses outright. */
#define SDIF_GZMEM_FLOOR	0x11000000	/* memcard emu + ISO cache base */
#define SDIF_GZMEM_CACHE	0x00300000	/* CACHE_SIZE in ISO.c */
#define SDIF_GZMEM_CEIL		0x12E80000	/* DI_READ_BUFFER in DI.c */

#define SDIF_PATH_LEN	64
#define SDIF_DIR_ENTRY_LEN	32

/* One span of game memory in a snapshot. Deliberately minimal: the window
   layout is implied by table order, so there is nothing to keep in sync
   between the two sides beyond the table itself. */
typedef struct _sdifchunk
{
	u32 addr;	/* MEM1 address of the span */
	u32 size;	/* bytes */
} SDIFChunk;

typedef struct _sdifcommand
{
	vu32 magic;		/* SDIF_MAGIC when the interface is initialized */
	vu32 command;	/* SDIF_CMD_* */
	vu32 sector;	/* start sector (LBA) or file offset */
	vu32 count;		/* number of 512-byte sectors or byte size */
	vu32 buffer;	/* MEM1 physical address (e.g. 0x80XXXXXX) */
	vu32 result;	/* 0 = success, non-zero = error */
	char path[SDIF_PATH_LEN];	/* null-terminated SD path, e.g. "/twwgz/settings.bin" */

	/* SD read health, accumulated by sdio_ReadSectors. Counters rather than
	   log lines on purpose: dbgprintf blocks on the EXI bus, and the read path
	   runs with FatFs state held and the game's DI thread waiting on it, so a
	   burst of failures used to mean a burst of blocking writes from inside
	   that window. Appended at the end of the struct so a PPC side built
	   against the older layout still finds every field it knows about. */
	vu32 sdRecovered;	/* reads that needed a retry and got there */
	vu32 sdFailed;		/* reads that failed every attempt */
} SDIFCommand;

bool SDIF_Init( void );
void SDIF_Poll( void );

#endif
