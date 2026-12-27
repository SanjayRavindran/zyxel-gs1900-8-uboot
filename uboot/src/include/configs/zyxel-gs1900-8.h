/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef __CONFIG_ZYXEL_GS1900_8_H
#define __CONFIG_ZYXEL_GS1900_8_H

#define CFG_SYS_SDRAM_BASE		0x80000000
#ifdef CONFIG_SKIP_LOWLEVEL_INIT
#define CFG_SYS_RAM_USABLE_SIZE		0x06000000
#else
#define CFG_SYS_RAM_USABLE_SIZE		0x08000000
#endif
#define CFG_SYS_INIT_SP_OFFSET		0x400000

#define CFG_SYS_BAUDRATE_TABLE	{ 9600, 19200, 38400, 57600, 115200 }

#define CFG_EXTRA_ENV_SETTINGS \
	"ethaddr=10:7b:ef:e4:03:ba\0" \
	"ipaddr=192.168.1.92\0" \
	"serverip=192.168.1.15\0" \
	"netmask=255.255.255.0\0" \
	"netretry=no\0" \
	"recovery_file=gs1900-8-recovery.bin\0" \
	"sysupgrade_file=gs1900-8-sysupgrade.bin\0" \
	"tftp_boot=tftpboot 0x82000000 ${recovery_file} && gs1900bootm 0x82000000\0" \
	"tftp_restore=tftpboot 0x81000000 ${sysupgrade_file} && gs1900restore 0x81000000 ${filesize} && gs1900boot\0" \
	"recovery=echo '*** GS1900-8 RECOVERY ***'; mw.l 0xbf00ff80 0; mw.l 0xbf00ff84 0; if run tftp_boot; then true; else echo 'TFTP failed. Shell ready.'; fi\0"

#endif
