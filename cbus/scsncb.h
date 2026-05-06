
//
//  Cバススキャナデバイス (CTI POP-199/299 series)
//

#if !defined(SUPPORT_SCSNCB)

#define scsncb_initialize()
#define	scsncb_deinitialize()
#define	scsncb_midipanic()

#else

#pragma once

#include	<compiler.h>
#include	<pccore.h>
#include	<nevent.h>
#include	<io/pic.h>

// ---- constants ----

#define	SCSNCB_DEVICE_ID	0x199			// CTI POP series
#define	SCSNCB_TERM_LO		0x62			// scasb terminator
#define	SCSNCB_TERM_HI		0x63

#define	SCSNCB_MAXWIDTH		1600
#define	SCSNCB_MAXHEIGHT	2400
#define	SCSNCB_MAXBUF		(SCSNCB_MAXWIDTH * SCSNCB_MAXHEIGHT * 4)

// scan modes (es:[0x25d2]:[0x166])
enum {
	SCNM_MONO		= 0,	// black & white
	SCNM_GRAY		= 1,	// 256-level grayscale
	SCNM_HICOLOR	= 2,	// Hi-Colors 15/16-bit
	SCNM_COLOR		= 3,	// 24-bit colors
	SCNM_HIGHRES	= 4,	// high resolution
	SCNM_MODES		= 5
};

// device states
enum {
	SCN_STATE_IDLE		= 0,
	SCN_STATE_SCAN,
	SCN_STATE_DONE,
	SCN_STATE_ERROR
};

// status bits (for port 0x25 readback)
enum {
	SCN_STAT_BUSY		= 0x01,	// scan in progress
	SCN_STAT_DR			= 0x02,	// data ready (INT 0x39)
	SCN_STAT_FAULT		= 0x04,	// error
	SCN_STAT_READY		= 0x80	// INT 0x39 readable
};

// IRQ signature
#define	SCN_IRQ_SIG		0xAA

typedef struct {
	// ---- settings ----
	UINT8		enable;			// device enabled
	UINT16	port;			// base I/O port (e.g. 0xC8000)
	UINT8		irqnum;			// IRQ number
	UINT8		mode;			// scan mode
	UINT32	dpi;			// resolution (dots per inch)
	UINT16	width;			// scan width (dots)
	UINT16	height;			// scan height (dots)

	// ---- C-bus registers ----
	REG8		status;			// scanner status byte
	REG8		control;		// control port 0x25 (out 0x25, al)
	REG8		mode_sel;		// mode selector es:[0x25d2]:[0x166]
	REG8		lock_flag;		// lock mov es:[0x25a0]

	// ---- scan buffer ----
	UINT8		scanbuf[SCSNCB_MAXBUF];
	UINT32	buf_offset;		// read pointer
	UINT32	buf_total;		// total data length

	// ---- FPU conversion params ----
	double	gain;			// FPU gain
	double	offset;			// FPU offset
	UINT8		crvflg;			// gamma correction flag
	UINT8		tht;			// target highlight
	UINT8		thl;			// target shadow

	// ---- state ----
	UINT8		state;			// IDLE / SCAN / DONE / ERROR
	UINT8		intreq;			// IRQ request flag
	UINT8		data_ready;		// INT 0x39 data ready
	UINT16	pending_word;	// next data word
	UINT8		term_idx;		// terminator index (0 or 1)

} _SCSNCB, *SCSNCB;

#ifdef __cplusplus
extern "C" {
#endif

extern	_SCSNCB	scsn;

void scsncb_construct(void);
void scsncb_destruct(void);
void scsncb_reset(const NP2CFG *pConfig);
void scsncb_bind(void);
void scsncb_callback(NEVENTITEM item);

// I/O port callbacks
void IOOUTCALL scsncb_o0(UINT port, UINT dat);
void IOOUTCALL scsncb_o2(UINT port, UINT dat);
UINT IOINPCALL scsncb_i0(UINT port);
UINT IOINPCALL scsncb_i2(UINT port);

#ifdef __cplusplus
}
#endif

#endif	/* SUPPORT_SCSNCB */
