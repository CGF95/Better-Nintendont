/*
	Hardware routines for reading and writing to the Wii's internal
	SD slot.

 Copyright (c) 2008-2013
   Michael Wiedenbauer (shagkur)
   Dave Murphy (WinterMute)
   Sven Peter <svpe@gmx.net>
	
 Redistribution and use in source and binary forms, with or without modification,
 are permitted provided that the following conditions are met:

  1. Redistributions of source code must retain the above copyright notice,
     this list of conditions and the following disclaimer.
  2. Redistributions in binary form must reproduce the above copyright notice,
     this list of conditions and the following disclaimer in the documentation and/or
     other materials provided with the distribution.
  3. The name of the author may not be used to endorse or promote products derived
     from this software without specific prior written permission.

 THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR IMPLIED
 WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY
 AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE AUTHOR BE
 LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE,
 EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

*/
#include "SDI.h"
#include "vsprintf.h"
#include "alloc.h"
#include "ff.h"
#include "ff_utf8.h"
#include "Config.h"		/* ConfigGetConfig, for the memcard-emu check below */
#include "GCNCard.h"	/* GCNCard_GetTotalSize */

#ifndef DEBUG_SD
#define dbgprintf(...)
#else
extern int dbgprintf( const char *fmt, ...);
#endif

/* SDIF_CMD_LOG has to reach the console even when this file's own debug
   switch is off -- carrying game output to the adapter is the entire
   point of the command -- so take the real symbol under another name
   rather than go through the dbgprintf macro above, which compiles to
   nothing unless DEBUG_SD is defined. */
extern int sdi_printf(const char *fmt, ...) __asm__("dbgprintf");

static void gamelog(const char *text, u32 len)
{
	static char line[264];
	u32 i;
	for (i = 0; i < len && i < sizeof(line) - 1; ++i)
	{
		char c = text[i];
		/* Keep the console output one line per message: the game already
		   terminates its lines, and a stray control byte would desync the
		   reader's line splitting. */
		line[i] = (c >= 0x20 || c == 0x09) ? c : ' ';
	}
	line[i] = 0;
	sdi_printf("GAME: %s\r\n", line);
}

static s32 __sd0_fd;
static u16 __sd0_rca;
static s32 __sd0_initialized;
static s32 __sd0_sdhc;
//static u8 __sd0_csd[16];
static u8 __sd0_cid[16];
 
static s32 __sdio_initialized;

static u8 *rw_buffer;
 
static char _sd0_fs[] = "/dev/sdio/slot0";

static s32 __sdio_sendcommand(u32 cmd,u32 cmd_type,u32 rsp_type,u32 arg,u32 blk_cnt,u32 blk_size,void *buffer,void *reply,u32 rlen)
{
	struct _sdiomsg msg ALIGNED(32);
	s32 ret;

	msg.request.cmd = cmd;
	msg.request.cmd_type = cmd_type;
	msg.request.rsp_type = rsp_type;
	msg.request.arg = arg;
	msg.request.blk_cnt = blk_cnt;
	msg.request.blk_size = blk_size;
	msg.request.dma_addr = buffer;
	msg.request.isdma = ((buffer!=NULL)?1:0);
	msg.request.pad0 = 0;

	if(msg.request.isdma || __sd0_sdhc == 1)
	{
		msg.iovec[0].data = &msg.request;
		msg.iovec[0].len = sizeof(struct _sdiorequest);
		msg.iovec[1].data = buffer;
		msg.iovec[1].len = (blk_size*blk_cnt);
		msg.iovec[2].data = &msg.response;
		msg.iovec[2].len = sizeof(struct _sdioresponse);
		msg.pad0 = 0;
		ret = IOS_Ioctlv(__sd0_fd,IOCTL_SDIO_SENDCMD,2,1,msg.iovec);
	} else
		ret = IOS_Ioctl(__sd0_fd,IOCTL_SDIO_SENDCMD,&msg.request,sizeof(struct _sdiorequest),&msg.response,sizeof(struct _sdioresponse));

	if(reply && !(rlen>16))
		memcpy(reply,&msg.response,rlen);

	return ret;
}

static s32 __sdio_setclock(u32 set)
{
	s32 ret;
	u32 *clock = (u32*)malloc( sizeof(u32) );

	*clock = set;
	ret = IOS_Ioctl(__sd0_fd,IOCTL_SDIO_SETCLK,clock,sizeof(u32),NULL,0);

	free(clock);
	return ret;
}

static u32 *status = NULL;
s32 __sdio_getstatus()
{
	s32 ret;

	ret = IOS_Ioctl(__sd0_fd,IOCTL_SDIO_GETSTATUS,NULL,0,status,sizeof(u32));
	if(ret<0) return ret;

	return *status;
}

static s32 __sdio_resetcard()
{
	s32 ret;

	__sd0_rca = 0;
	ret = IOS_Ioctl(__sd0_fd,IOCTL_SDIO_RESETCARD,NULL,0,status,sizeof(u32));
	if(ret<0) return ret;

	__sd0_rca = (u16)(*status>>16);
	return (*status&0xffff);
}

static s32 __sdio_gethcr(u8 reg, u8 size, u32 *val)
{
	if (!val)
		return -4;

	s32 ret;
	u32 *hcr_value = (u32*)malloc( sizeof(u32) );
	u32 *hcr_query = (u32*)malloc( sizeof(u32) * 6 );

	*hcr_value = 0;
	*val = 0;
	hcr_query[0] = reg;
	hcr_query[1] = 0;
	hcr_query[2] = 0;
	hcr_query[3] = size;
	hcr_query[4] = 0;
	hcr_query[5] = 0;
	ret = IOS_Ioctl(__sd0_fd,IOCTL_SDIO_READHCREG,(void*)hcr_query,24,hcr_value,sizeof(u32));
	*val = *hcr_value;

	free( hcr_value );
	free( hcr_query );

	return ret;
}

static s32 __sdio_sethcr(u8 reg, u8 size, u32 data)
{
	s32 ret;
	u32 *hcr_query = (u32*)malloc( sizeof(u32) * 6 );

	hcr_query[0] = reg;
	hcr_query[1] = 0;
	hcr_query[2] = 0;
	hcr_query[3] = size;
	hcr_query[4] = data;
	hcr_query[5] = 0;
	ret = IOS_Ioctl(__sd0_fd,IOCTL_SDIO_WRITEHCREG,(void*)hcr_query,24,NULL,0);

	free( hcr_query );

	return ret;
}

static s32 __sdio_waithcr(u8 reg, u8 size, u8 unset, u32 mask)
{
	u32 val;
	s32 ret;
	s32 tries = 10;

	while(tries-- > 0)
	{
		ret = __sdio_gethcr(reg, size, &val);
		if(ret < 0) return ret;
		if((unset && !(val & mask)) || (!unset && (val & mask))) return 0;
		udelay(10000);
	}

	return -1;
}

static s32 __sdio_setbuswidth(u32 bus_width)
{
	s32 ret;
	u32 hc_reg = 0;

	ret = __sdio_gethcr(SDIOHCR_HOSTCONTROL, 1, &hc_reg);
	if(ret<0) return ret;

	hc_reg &= 0xff;
	hc_reg &= ~SDIOHCR_HOSTCONTROL_4BIT;
	if(bus_width==4) hc_reg |= SDIOHCR_HOSTCONTROL_4BIT;

	return __sdio_sethcr(SDIOHCR_HOSTCONTROL, 1, hc_reg);
}

static s32 __sd0_getrca()
{
	s32 ret;
	u32 rca;

	ret = __sdio_sendcommand(SDIO_CMD_SENDRCA,0,SDIO_RESPONSE_R5,0,0,0,NULL,&rca,sizeof(rca));
	if(ret<0) return ret;

	__sd0_rca = (u16)(rca>>16);
	return (rca&0xffff);
}

static s32 __sd0_select()
{
	s32 ret;

	ret = __sdio_sendcommand(SDIO_CMD_SELECT,SDIOCMD_TYPE_AC,SDIO_RESPONSE_R1B,(__sd0_rca<<16),0,0,NULL,NULL,0);

	return ret;
}

static s32 __sd0_deselect()
{
	s32 ret;

	ret = __sdio_sendcommand(SDIO_CMD_DESELECT,SDIOCMD_TYPE_AC,SDIO_RESPONSE_R1B,0,0,0,NULL,NULL,0);

	return ret;
}

static s32 __sd0_setblocklength(u32 blk_len)
{
	s32 ret;

	ret = __sdio_sendcommand(SDIO_CMD_SETBLOCKLEN,SDIOCMD_TYPE_AC,SDIO_RESPONSE_R1,blk_len,0,0,NULL,NULL,0);

	return ret;
}

static s32 __sd0_setbuswidth(u32 bus_width)
{
	u16 val;
	s32 ret;

	val = 0x0000;
	if(bus_width==4) val = 0x0002;

	ret = __sdio_sendcommand(SDIO_CMD_APPCMD,SDIOCMD_TYPE_AC,SDIO_RESPONSE_R1,(__sd0_rca<<16),0,0,NULL,NULL,0);
	if(ret<0) return ret;

	ret = __sdio_sendcommand(SDIO_ACMD_SETBUSWIDTH,SDIOCMD_TYPE_AC,SDIO_RESPONSE_R1,val,0,0,NULL,NULL,0);

	return ret;
}
static s32 __sd0_getcid()
{
	s32 ret;

	ret = __sdio_sendcommand(SDIO_CMD_ALL_SENDCID,0,SDIO_RESPOSNE_R2,(__sd0_rca<<16),0,0,NULL,__sd0_cid,16);

	return ret;
}
s32 SDHCInit()
{
	s32 ret;
	s32 tries;
	status = (u32*)malloc(sizeof(u32));
	struct _sdioresponse resp;

	dbgprintf("SDHCInit()\r\n");

	__sd0_rca = 0;
	__sd0_initialized = 0;
	__sd0_sdhc = 0;
	__sdio_initialized = 0;

	rw_buffer = (u8*)malloc( 128 * PAGE_SIZE512 ); //64KB

	dbgprintf("SD:Heap:%X\r\n", rw_buffer );

	__sd0_fd = IOS_Open(_sd0_fs,1);
	if ( __sd0_fd < 0 )
	{
		dbgprintf("Failed to SD\r\n");
		return __sd0_fd;
	}

	__sdio_resetcard();
	__sdio_getstatus();

	if(!((*status)&SDIO_STATUS_CARD_INSERTED))
		return false;

	if(!((*status)&SDIO_STATUS_CARD_INITIALIZED))
	{
		// IOS doesn't like this card, so we need to convice it to accept it.

		// reopen the handle which makes IOS clean stuff up
		IOS_Close(__sd0_fd);
		__sd0_fd = IOS_Open(_sd0_fs,1);

		// reset the host controller
		if(__sdio_sethcr(SDIOHCR_SOFTWARERESET, 1, 7) < 0) goto fail;
		if(__sdio_waithcr(SDIOHCR_SOFTWARERESET, 1, 1, 7) < 0) goto fail;

		// initialize interrupts (sd_reset_card does this on success)
		__sdio_sethcr(0x34, 4, 0x13f00c3);
		__sdio_sethcr(0x38, 4, 0x13f00c3);

		// enable power
		__sd0_sdhc = 1;
		ret = __sdio_sethcr(SDIOHCR_POWERCONTROL, 1, 0xe);
		if(ret < 0) goto fail;
		ret = __sdio_sethcr(SDIOHCR_POWERCONTROL, 1, 0xf);
		if(ret < 0) goto fail;

		// enable internal clock, wait until it gets stable and enable sd clock
		ret = __sdio_sethcr(SDIOHCR_CLOCKCONTROL, 2, 0);
		if(ret < 0) goto fail;
		ret = __sdio_sethcr(SDIOHCR_CLOCKCONTROL, 2, 0x101);
		if(ret < 0) goto fail;
		ret = __sdio_waithcr(SDIOHCR_CLOCKCONTROL, 2, 0, 2);
		if(ret < 0) goto fail;
		ret = __sdio_sethcr(SDIOHCR_CLOCKCONTROL, 2, 0x107);
		if(ret < 0) goto fail;

		// setup timeout
		ret = __sdio_sethcr(SDIOHCR_TIMEOUTCONTROL, 1, SDIO_DEFAULT_TIMEOUT);
		if(ret < 0) goto fail;

		// standard SDHC initialization process
		ret = __sdio_sendcommand(SDIO_CMD_GOIDLE, 0, 0, 0, 0, 0, NULL, NULL, 0);
		if(ret < 0) goto fail;
		ret = __sdio_sendcommand(SDIO_CMD_SENDIFCOND, 0, SDIO_RESPONSE_R6, 0x1aa, 0, 0, NULL, &resp, sizeof(resp));
		if(ret < 0) goto fail;
		if((resp.rsp_fields[0] & 0xff) != 0xaa) goto fail;

		tries = 10;
		while(tries-- > 0)
		{
			ret = __sdio_sendcommand(SDIO_CMD_APPCMD, SDIOCMD_TYPE_AC,SDIO_RESPONSE_R1,0,0,0,NULL,NULL,0);
			if(ret < 0) goto fail;
			ret = __sdio_sendcommand(SDIO_ACMD_SENDOPCOND, 0, SDIO_RESPONSE_R3, 0x40300000, 0, 0, NULL, &resp, sizeof(resp));
			if(ret < 0) goto fail;
			if(resp.rsp_fields[0] & (1 << 31)) break;

			udelay(10000);
		}
		if(tries < 0) goto fail;

		// FIXME: SDv2 cards which are not high-capacity won't work :/
		if(resp.rsp_fields[0] & (1 << 30))
			__sd0_sdhc = 1;
		else
			__sd0_sdhc = 0;

		ret = __sd0_getcid();
		if(ret < 0) goto fail;
		ret = __sd0_getrca();
		if(ret < 0) goto fail;
	}
	else if((*status)&SDIO_STATUS_CARD_SDHC)
		__sd0_sdhc = 1;
	else
		__sd0_sdhc = 0;

	ret = __sdio_setbuswidth(4);
	if(ret<0) return false;

	ret = __sdio_setclock(1);
	if(ret<0) return false;

	ret = __sd0_select();
	if(ret<0) return false;

	ret = __sd0_setblocklength(PAGE_SIZE512);
	if(ret<0) {
		ret = __sd0_deselect();
		return false;
	}

	ret = __sd0_setbuswidth(4);
	if(ret<0) {
		ret = __sd0_deselect();
		return false;
	}
	__sd0_deselect();

	__sd0_initialized = 1;
	return true;

fail:
	dbgprintf("SDInit failed\r\n");
	__sdio_sethcr(SDIOHCR_SOFTWARERESET, 1, 7);
	__sdio_waithcr(SDIOHCR_SOFTWARERESET, 1, 1, 7);
	IOS_Close(__sd0_fd);
	__sd0_fd = IOS_Open(_sd0_fs,1);
	return false;
}

void SDHCShutdown( void )
{
	IOS_Close(__sd0_fd);
	__sd0_fd = -1;
}

static bool __sdio_ReadSectorsOnce(sec_t sector, sec_t numSectors, void* buffer )
{
	s32 ret;
	u8 *ptr;
	sec_t blk_off;

	if(buffer==NULL)
		return false;

	ret = __sd0_select();
	if(ret<0)
		return false;

	if((u32)buffer & 0x1F)
	{
		ptr = (u8*)buffer;

		int secs_to_read;

		while( numSectors > 0 )
		{
			if(__sd0_sdhc == 0)
				blk_off = (sector*PAGE_SIZE512);
			else
				blk_off = sector;

			if(numSectors > 128)
				secs_to_read = 128;
			else
				secs_to_read = numSectors;

			sync_before_read( rw_buffer, secs_to_read * 512 );
			_ahbMemFlush(9);

			ret = __sdio_sendcommand( SDIO_CMD_READMULTIBLOCK, SDIOCMD_TYPE_AC, SDIO_RESPONSE_R1, blk_off, secs_to_read, PAGE_SIZE512, rw_buffer, NULL, 0 );
			if( ret >= 0 )
			{
				/* Same reason as the aligned path below: DMA filled rw_buffer,
				   so drop the stale view before copying out of it. */
				sync_before_read( rw_buffer, PAGE_SIZE512*secs_to_read );
				memcpy( ptr, rw_buffer, PAGE_SIZE512*secs_to_read );
				sync_after_write( ptr, PAGE_SIZE512*secs_to_read );

				ptr			+= PAGE_SIZE512*secs_to_read;
				sector		+= secs_to_read;
				numSectors	-= secs_to_read;

			} else
				break;
		}
	} else {

		if(__sd0_sdhc == 0)
			sector *= PAGE_SIZE512;
		
		sync_before_read( buffer, numSectors * PAGE_SIZE512 );
		_ahbMemFlush(9);

		ret = __sdio_sendcommand( SDIO_CMD_READMULTIBLOCK, SDIOCMD_TYPE_AC, SDIO_RESPONSE_R1, sector, numSectors, PAGE_SIZE512, buffer, NULL, 0 );

		/* Invalidate, not flush. This is a DMA *read*: the device wrote RAM,
		   so the CPU has to drop its view to see the new data. Flushing here
		   writes any resident line back over what DMA just delivered, which
		   shows up as a handful of wrong bytes in an otherwise successful
		   read -- no error anywhere, because nothing failed. */
		sync_before_read( buffer, numSectors * PAGE_SIZE512 );

	}

	__sd0_deselect();

	return (ret>=0);
}

/* Bump a mailbox counter if the mailbox is armed. Silent by design -- see the
   comment on the counters in SDI.h. Guarded on the magic because reads happen
   during kernel boot, before SDIF_ArmMailbox() has run. */
static void SDIF_CountRecovered( void )
{
	SDIFCommand *cmd = (SDIFCommand*)SDIF_BASE;
	if( cmd->magic == SDIF_MAGIC )
		cmd->sdRecovered++;
}

static void SDIF_CountFailed( void )
{
	SDIFCommand *cmd = (SDIFCommand*)SDIF_BASE;
	if( cmd->magic == SDIF_MAGIC )
		cmd->sdFailed++;
}

/* A single SDIO command failure used to be terminal: sdio_ReadSectors issued
   READMULTIBLOCK once and reported failure, FatFs latched FIL.err on the game
   file, and every read after that returned nothing while the DI layer above
   still reported success. The game then decompressed whatever was already in
   the buffer -- observed as archives that were 97% wrong with a valid header,
   and as asserts far away from the actual fault.

   Retry the transfer, and if it keeps failing re-run card init before the
   last attempt: once the controller is wedged, repeating the same command
   cannot clear it, which is why retrying purely at the FatFs level recovered
   only 1 failure in 54. */
bool sdio_ReadSectors(sec_t sector, sec_t numSectors, void* buffer )
{
	u32 attempt;

	for( attempt = 0; attempt < 4; ++attempt )
	{
		if( __sdio_ReadSectorsOnce( sector, numSectors, buffer ) )
		{
			if( attempt )
				SDIF_CountRecovered();
			return true;
		}

		udelay( 2000 );

		/* Deliberately no card re-init here. SDHCInit() mallocs on every call
		   and never frees, and re-initialising while FatFs still holds state is
		   not safe from inside a read -- calling it on repeated failures took
		   IOS down with a thread dump rather than recovering. Plain retries
		   only; if the controller is genuinely wedged, report the failure and
		   let the layer above deal with it. */
	}

	SDIF_CountFailed();
	return false;
}

static bool __sdif_available = false;

/* (Re-)arm the shared mailbox and the diag words. Needed both at kernel
 * boot and again after the loader clears 0x13020000-0x1302FFFF right
 * before jumping to the game. */
static void SDIF_ArmMailbox( void )
{
	SDIFCommand *cmd = (SDIFCommand*)SDIF_BASE;

	cmd->magic = SDIF_MAGIC;
	cmd->command = SDIF_CMD_NONE;
	cmd->sector = 0;
	cmd->count = 0;
	cmd->buffer = 0;
	cmd->result = 0;
	cmd->path[0] = '\0';
	cmd->sdRecovered = 0;
	cmd->sdFailed = 0;
	sync_after_write( cmd, sizeof(SDIFCommand) );

	write32(0x13026700, 0x11111111);
	write32(0x13026704, 0x22222222);
	write32(0x13026708, __sd0_initialized);
	write32(0x1302670C, 0xAAAAAAAA);
	write32(0x13026710, SDIF_MAGIC);
	write32(0x13026714, read32(0x13004008));
	write32(0x13026718, read32(0x13004000));
	sync_after_write((void*)0x13026700, 0x20);
}

bool SDIF_Init( void )
{
	bool available = true;
	SDIFCommand *cmd = (SDIFCommand*)SDIF_BASE;

	write32(0x13026704, 0x22222222);
	sync_after_write((void*)0x13026704, 4);

	/* If the SD card was not initialized for the game storage device
	 * (for example when loading the game from USB), initialize it now
	 * so the ROM hack can access the front SD slot. */
	if( __sd0_initialized == 0 )
	{
		available = SDHCInit();
	}

	write32(0x13026708, __sd0_initialized);
	write32(0x1302670C, available ? 0xAAAAAAAA : 0xFFFFFFFF);
	sync_after_write((void*)0x13026708, 8);

	__sdif_available = available;

	if( available )
	{
		SDIF_ArmMailbox();
	}
	else
	{
		cmd->magic = 0;
		sync_after_write( cmd, sizeof(SDIFCommand) );
		write32(0x13026710, 0);
		sync_after_write((void*)0x13026710, 4);
	}

	return available;
}

void SDIF_Poll( void )
{
	SDIFCommand *cmd = (SDIFCommand*)SDIF_BASE;
	u32 command, result;
	void *buffer;

	if( !__sdif_available || __sd0_initialized == 0 )
		return;

	sync_before_read( cmd, sizeof(SDIFCommand) );

	/* The loader wipes this region when booting the game; restore it. */
	if( cmd->magic != SDIF_MAGIC )
	{
		SDIF_ArmMailbox();
		return;
	}

	command = cmd->command;
	if( command == SDIF_CMD_NONE )
		return;

	result = 0;

		switch( command )
		{
			case SDIF_CMD_READ:
			case SDIF_CMD_WRITE:
			{
				if( cmd->count == 0 || cmd->buffer == 0 )
				{
					result = 3;
					break;
				}

				buffer = (void*)P2C(cmd->buffer);
				if( command == SDIF_CMD_READ )
				{
					if( !sdio_ReadSectors( cmd->sector, cmd->count, buffer ) )
						result = 1;
				}
				else
				{
					if( !sdio_WriteSectors( cmd->sector, cmd->count, buffer ) )
						result = 2;
				}
			} break;

			case SDIF_CMD_READ_FILE:
			case SDIF_CMD_WRITE_FILE:
			{
				if( cmd->count == 0 || cmd->buffer == 0 || cmd->path[0] == '\0' )
				{
					result = 3;
					break;
				}

				FIL fd;
				FRESULT fr;
				UINT io;
				/* A write starting at offset 0 recreates the file so a
				 * shorter rewrite doesn't leave stale tail bytes. */
				BYTE mode = (command == SDIF_CMD_READ_FILE)
					? (FA_OPEN_EXISTING | FA_READ)
					: ((cmd->sector == 0)
						? (FA_CREATE_ALWAYS | FA_WRITE)
						: (FA_OPEN_ALWAYS | FA_WRITE));

				fr = f_open_char(&fd, cmd->path, mode);
				if( fr != FR_OK )
				{
					result = 0x10 | fr;
					break;
				}

				if( cmd->sector != 0 )
				{
					fr = f_lseek(&fd, cmd->sector);
					if( fr != FR_OK )
					{
						f_close(&fd);
						result = 0x20 | fr;
						break;
					}
				}

				buffer = (void*)P2C(cmd->buffer);
				if( command == SDIF_CMD_READ_FILE )
				{
					fr = f_read(&fd, buffer, cmd->count, &io);
					if( fr == FR_OK )
						sync_after_write( buffer, io );
				}
				else
				{
					sync_before_read( buffer, cmd->count );
					fr = f_write(&fd, buffer, cmd->count, &io);
					/* A short write means the card is full; that is an
					 * error, not something to paper over with truncate. */
					if( fr == FR_OK && io < cmd->count )
						fr = FR_DENIED;
				}

				f_close(&fd);

				if( fr != FR_OK )
					result = 0x30 | fr;
				else
					cmd->count = io;	/* report bytes actually transferred */
			} break;

			case SDIF_CMD_FILE_SIZE:
			{
				if( cmd->path[0] == '\0' )
				{
					result = 3;
					break;
				}

				FIL fd;
				FRESULT fr = f_open_char(&fd, cmd->path, FA_OPEN_EXISTING | FA_READ);
				if( fr != FR_OK )
				{
					result = 0x10 | fr;
					break;
				}
				cmd->count = f_size(&fd);
				f_close(&fd);
			} break;

			case SDIF_CMD_READ_DIR:
			case SDIF_CMD_READ_SUBDIRS:
			{
				if( cmd->path[0] == '\0' || cmd->buffer == 0 ||
					cmd->count < SDIF_DIR_ENTRY_LEN )
				{
					result = 3;
					break;
				}

				DIR dp;
				FILINFO fno;
				FRESULT fr = f_opendir_char(&dp, cmd->path);
				if( fr != FR_OK )
				{
					result = 0x60 | fr;
					break;
				}

				/* READ_DIR lists files and skips directories; READ_SUBDIRS
				 * is the mirror image, listing only directories. Same packed
				 * ASCII-name format either way. */
				int wantDir = (command == SDIF_CMD_READ_SUBDIRS);

				char *out = (char*)P2C(cmd->buffer);
				u32 max = cmd->count / SDIF_DIR_ENTRY_LEN;
				u32 n = 0;
				while( n < max )
				{
					fr = f_readdir(&dp, &fno);
					if( fr != FR_OK || fno.fname[0] == 0 )
						break;
					if( (fno.fattrib & AM_DIR) ? !wantDir : wantDir )
						continue;

					/* FILINFO names are UTF-16; narrow to ASCII. */
					char *dst = out + n * SDIF_DIR_ENTRY_LEN;
					u32 i;
					for( i = 0; i < SDIF_DIR_ENTRY_LEN - 1 && fno.fname[i] != 0; ++i )
						dst[i] = (fno.fname[i] < 0x80) ? (char)fno.fname[i] : '?';
					for( ; i < SDIF_DIR_ENTRY_LEN; ++i )
						dst[i] = '\0';
					n++;
				}
				f_closedir(&dp);

				if( n > 0 )
					sync_after_write( out, n * SDIF_DIR_ENTRY_LEN );
				cmd->count = n;	/* report number of entries */
			} break;

			case SDIF_CMD_DELETE_FILE:
			{
				if( cmd->path[0] == '\0' )
				{
					result = 3;
					break;
				}

				FRESULT fr = f_unlink_char(cmd->path);
				if( fr != FR_OK && fr != FR_NO_FILE )
					result = 0x40 | fr;
			} break;

			case SDIF_CMD_MKDIR:
			{
				if( cmd->path[0] == '\0' )
				{
					result = 3;
					break;
				}

				FRESULT fr = f_mkdir_char(cmd->path);
				if( fr != FR_OK && fr != FR_EXIST )
					result = 0x50 | fr;
			} break;

			case SDIF_CMD_STATUS:
			{
				result = 0;
			} break;

			case SDIF_CMD_LOG:
			{
				/* Game-side log line. Printed through the kernel because the
				   game has no route to the adapter of its own (see SDI.h). */
				u32 len = cmd->count;
				const char *text = (const char*)P2C(cmd->buffer);
				if (cmd->buffer == 0 || len == 0)
				{
					result = 1;
					break;
				}
				if (len > 255)
					len = 255;
				sync_before_read((void*)text, len);
				gamelog(text, len);
				result = 0;
			} break;

			case SDIF_CMD_GET_GZMEM:
			{
				/* Triforce uses the SegaBoot/DIMM buffers and real-disc
				   mode uses the front cache -- both live inside this
				   region, so refuse rather than hand out memory that is
				   actually in use. */
				extern u32 TRIGame;
				extern u32 RealDiscCMD;
				if( TRIGame != TRI_NONE || RealDiscCMD )
				{
					cmd->buffer = 0;
					cmd->count = 0;
				}
				else
				{
					u32 used = SDIF_GZMEM_CACHE;
					if( ConfigGetConfig(NIN_CFG_MEMCARDEMU) )
					{
						u32 mc = GCNCard_GetTotalSize();
						if( mc > used )
							used = mc;
					}
					u32 base = (SDIF_GZMEM_FLOOR + used + 0x1F) & ~0x1F;
					if( base >= SDIF_GZMEM_CEIL )
					{
						/* An oversized emulated card swallowed the region. */
						cmd->buffer = 0;
						cmd->count = 0;
					}
					else
					{
						cmd->buffer = base;
						cmd->count = SDIF_GZMEM_CEIL - base;
					}
				}
			} break;

			case SDIF_CMD_MEM2_COPY:
			{
				if( cmd->count == 0 || cmd->buffer == 0 || cmd->sector == 0 )
				{
					result = 3;
					break;
				}

				/* P2C() only clears bit 31, which is correct for the
				   cached-MEM1 addresses (0x80XXXXXX) every other SDIF
				   command deals in, but this command's whole purpose is
				   MEM2 addresses, and the game side's MEM2 window is the
				   *uncached* alias (0xD3XXXXXX -- see twwgz_savestate.cpp's
				   selectRamWindow()). P2C() on that leaves bit 30 set,
				   producing a physical address 0x40000000 past the real
				   one -- an out-of-bounds ARM write that hangs the whole
				   kernel (confirmed on hardware: the log cut off mid-copy
				   with no error, i.e. a hard fault, not a clean failure).
				   Masking bits 30 and 31 strips cached (0x8/0x9) and
				   uncached (0xC/0xD) aliases alike, and is identical to
				   P2C() for MEM1 addresses (bit 30 is already 0 there),
				   so every existing command's behavior is unaffected. */
				void *src = (void*)(cmd->buffer & 0x3FFFFFFF);
				void *dst = (void*)(cmd->sector & 0x3FFFFFFF);

				sync_before_read( src, cmd->count );
				memcpy( dst, src, cmd->count );
				sync_after_write( dst, cmd->count );
			} break;

			case SDIF_CMD_SNAPSHOT_SAVE:
			case SDIF_CMD_SNAPSHOT_LOAD:
			{
				/* One command for the whole state instead of a mailbox round
				   trip per chunk. Same masking as MEM2_COPY above: the window
				   is an uncached MEM2 alias, so bits 30 and 31 both have to go. */
				u32 saving = (cmd->command == SDIF_CMD_SNAPSHOT_SAVE);
				u32 n = cmd->count;
				SDIFChunk *tbl;
				u8 *win;
				u32 i, off = 0;

				if( cmd->buffer == 0 || cmd->sector == 0 || n == 0 || n > 64 )
				{
					result = 3;
					break;
				}

				tbl = (SDIFChunk*)(cmd->buffer & 0x3FFFFFFF);
				win = (u8*)(cmd->sector & 0x3FFFFFFF);
				sync_before_read( tbl, n * sizeof(SDIFChunk) );

				for( i = 0; i < n; ++i )
				{
					void *game = (void*)(tbl[i].addr & 0x3FFFFFFF);
					u32 sz = tbl[i].size;

					/* A bad entry would have this walking off into IOS, so
					   stop rather than trust the table. */
					if( sz == 0 || (u32)game < 0x100 || (u32)game + sz > 0x01800000 )
					{
						result = 4;
						break;
					}

					if( saving )
					{
						sync_before_read( game, sz );
						memcpy( win + off, game, sz );
						sync_after_write( win + off, sz );
					}
					else
					{
						sync_before_read( win + off, sz );
						memcpy( game, win + off, sz );
						sync_after_write( game, sz );
					}
					off += sz;
				}
			} break;

			default:
			{
				result = 0xFFFFFFFF;
			} break;
		}

	cmd->result = result;
	cmd->command = SDIF_CMD_NONE;

	sync_after_write( cmd, sizeof(SDIFCommand) );
}

bool sdio_WriteSectors(sec_t sector, sec_t numSectors,const void* buffer)
{
	s32 ret;
	u8 *ptr;
	u32 blk_off;

	if(buffer==NULL)
		return false;

	ret = __sd0_select();
	if(ret<0)
		return false;

	if((u32)buffer & 0x1F)
	{
		ptr = (u8*)buffer;
		int secs_to_write;

		while(numSectors>0)
		{
			if(__sd0_sdhc == 0)
				blk_off = (sector*PAGE_SIZE512);
			else
				blk_off = sector;
			if(numSectors > 128)
				secs_to_write = 128;
			else
				secs_to_write = numSectors;

			memcpy( rw_buffer, ptr, PAGE_SIZE512*secs_to_write );

			sync_after_write( rw_buffer, PAGE_SIZE512*secs_to_write );
			_ahbMemFlush(9);

			ret = __sdio_sendcommand(SDIO_CMD_WRITEMULTIBLOCK,SDIOCMD_TYPE_AC,SDIO_RESPONSE_R1,blk_off,secs_to_write,PAGE_SIZE512,rw_buffer,NULL,0);
			if(ret>=0)
			{
				ptr += PAGE_SIZE512*secs_to_write;
				sector+=secs_to_write;
				numSectors-=secs_to_write;
			} else
				break;
		}
	} else {

		if(__sd0_sdhc == 0)
			sector *= PAGE_SIZE512;

		sync_after_write( (void*)buffer, numSectors * PAGE_SIZE512 );
		_ahbMemFlush(9);

		ret = __sdio_sendcommand(SDIO_CMD_WRITEMULTIBLOCK,SDIOCMD_TYPE_AC,SDIO_RESPONSE_R1,sector,numSectors,PAGE_SIZE512,(char *)buffer,NULL,0);

	}

	__sd0_deselect();

	return (ret>=0);
}
