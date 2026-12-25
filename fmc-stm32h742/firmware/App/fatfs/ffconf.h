/*---------------------------------------------------------------------------/
/  FatFs Functional Configuration  (FatFs R0.15a, FFCONF_DEF 5380)
/
/  Tuned for the FMC SD-card CSV logger (App/sd/sd_spi.c + App/sd/sd_log.c):
/    - read/write enabled, f_mkfs enabled so a blank or oddly-formatted card is
/      auto-formatted to FAT rather than refused;
/    - 8.3 short names only (no LFN) to keep flash/RAM small — log files are
/      named LOGnnnn.CSV;
/    - no RTC: files get a fixed date stamp (FF_FS_NORTC), so get_fattime() is
/      not required;
/    - single volume, fixed 512-byte sectors, non-reentrant (single-threaded
/      super-loop), exFAT off.
/---------------------------------------------------------------------------*/

#define FFCONF_DEF	5380	/* must match FF_DEFINED in ff.h */

/*---------------------------------------------------------------------------/
/ Function Configurations
/---------------------------------------------------------------------------*/

#define FF_FS_READONLY	0
#define FF_FS_MINIMIZE	0
#define FF_USE_FIND		0
#define FF_USE_MKFS		1	/* auto-format blank / unknown-format cards */
#define FF_USE_FASTSEEK	0
#define FF_USE_EXPAND	0
#define FF_USE_CHMOD	0
#define FF_USE_LABEL	0
#define FF_USE_FORWARD	0
#define FF_USE_STRFUNC	0	/* we build CSV rows ourselves and use f_write */
#define FF_PRINT_LLI	0
#define FF_PRINT_FLOAT	0
#define FF_STRF_ENCODE	3

/*---------------------------------------------------------------------------/
/ Locale and Namespace Configurations
/---------------------------------------------------------------------------*/

#define FF_CODE_PAGE	437	/* U.S. */
#define FF_USE_LFN		0	/* 8.3 names only */
#define FF_MAX_LFN		255
#define FF_LFN_UNICODE	0
#define FF_LFN_BUF		255
#define FF_SFN_BUF		12
#define FF_FS_RPATH		0

/*---------------------------------------------------------------------------/
/ Drive/Volume Configurations
/---------------------------------------------------------------------------*/

#define FF_VOLUMES		1
#define FF_STR_VOLUME_ID	0
#define FF_VOLUME_STRS		"RAM","NAND","CF","SD","SD2","USB","USB2","USB3"
#define FF_MULTI_PARTITION	0
#define FF_MIN_SS		512
#define FF_MAX_SS		512
#define FF_LBA64		0
#define FF_MIN_GPT		0x10000000
#define FF_USE_TRIM		0

/*---------------------------------------------------------------------------/
/ System Configurations
/---------------------------------------------------------------------------*/

#define FF_FS_TINY		0
#define FF_FS_EXFAT		0
#define FF_FS_NORTC		1	/* no RTC: use the fixed date below */
#define FF_NORTC_MON	6
#define FF_NORTC_MDAY	7
#define FF_NORTC_YEAR	2026
#define FF_FS_NOFSINFO	0
#define FF_FS_LOCK		0
#define FF_FS_REENTRANT	0
#define FF_FS_TIMEOUT	1000
