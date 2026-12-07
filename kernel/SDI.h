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

	SDIF_CMD_READ_FILE	= 0x10,
	SDIF_CMD_WRITE_FILE,
	SDIF_CMD_DELETE_FILE,
	SDIF_CMD_MKDIR,
	SDIF_CMD_FILE_SIZE,
	SDIF_CMD_READ_DIR,
	SDIF_CMD_READ_SUBDIRS,
	SDIF_CMD_MEM2_COPY,

	SDIF_CMD_GET_GZMEM,

	SDIF_CMD_LOG,

	SDIF_CMD_SNAPSHOT_SAVE,
	SDIF_CMD_SNAPSHOT_LOAD,
};

#define SDIF_GZMEM_FLOOR	0x11000000	/* memcard emu + ISO cache base */
#define SDIF_GZMEM_CACHE	0x00300000	/* CACHE_SIZE in ISO.c */
#define SDIF_GZMEM_CEIL		0x12E80000	/* DI_READ_BUFFER in DI.c */

#define SDIF_PATH_LEN	64
#define SDIF_DIR_ENTRY_LEN	32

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

	/* SD read health counters; appended last so older PPC builds keep their offsets. */
	vu32 sdRecovered;	/* reads that needed a retry and got there */
	vu32 sdFailed;		/* reads that failed every attempt */
} SDIFCommand;

bool SDIF_Init( void );
void SDIF_Poll( void );

#endif
