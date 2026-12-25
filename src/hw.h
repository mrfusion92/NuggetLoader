/* SPDX-License-Identifier: GPL-2.0 */
/* Amiga hardware registers used by NuggetLoader (usable from C and assembly). */
#ifndef NL_HW_H
#define NL_HW_H

#define CUSTOM		0xdff000
/* Offsets from CUSTOM */
#define DMACONR		0x002
#define VPOSR		0x004
#define SERDATR		0x018
#define SERDAT		0x030
#define SERPER		0x032
#define DIWSTRT		0x08e
#define DIWSTOP		0x090
#define DDFSTRT		0x092
#define DDFSTOP		0x094
#define DMACON		0x096
#define INTENA		0x09a
#define INTREQ		0x09c
#define COP1LCH		0x080
#define COPJMP1		0x088
#define BPL1PTH		0x0e0
#define BPL1PTL		0x0e2
#define BPLCON0		0x100
#define BPLCON1		0x102
#define BPLCON2		0x104
#define BPL1MOD		0x108
#define BPL2MOD		0x10a
#define COLOR00		0x180
#define COLOR01		0x182

#define CIAA_PRA	0xbfe001
#define CIAA_DDRA	0xbfe201
#define CIAA_ICR	0xbfed01
#define CIAA_CRA	0xbfee01
#define CIAA_CRB	0xbfef01
#define CIAB_ICR	0xbfdd00
#define CIAB_CRA	0xbfde00
#define CIAB_CRB	0xbfdf00

/* Zorro autoconfig window */
#define EXPANSION	0xe80000

#endif
