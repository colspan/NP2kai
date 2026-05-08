//
//  Cバススキャナデバイス (CTI POP-199/299 series)
//  Emulation of C-bus scanner extension board for NP2kai
//
//  Based on analysis of SCAN.EXE / POPSCAN.EXE asm disassembly:
//    - INT 0x39: C-bus main data read (port 0xC8000)
//    - INT 0x35: Device identification (port 0xC8002)
//    - INT 0x3D: Driver status (port 0xC8002)
//    - INT 0x3A: Mode setting (out 0x25, al)
//    - INT 0x38: IRQ enable
//    - INT 0x3B: Mode/parameter write to hardware
//    - INT 0x3C: FPU pointer setup (ES:BX -> FPU data area)
//    - INT 0x34: FPU data conversion
//    - lock mov es:[0x25a0]: scan-in-progress mutex
//

#if defined(SUPPORT_SCSNCB)

#include	<compiler.h>
#include	<pccore.h>
#include	<io/iocore.h>
#include	<cbus/cbuscore.h>
#include	<cbus/scsncb.h>
#include	<sound/fmboard.h>

#include	<math.h>

// ---- constants ----

static const UINT8 irqnum_table[4] = {3, 5, 6, 12};

_SCSNCB	scsn;

// ---- helpers ----

static SINT32 scsn_transfer_clock(UINT32 dpi);

static void scsn_irq_assert(void) {
	pic_setirq(scsn.irqnum);
	scsn.intreq = SCN_IRQ_SIG;
}

static void scsn_irq_deassert(void) {
	pic_resetirq(scsn.irqnum);
	scsn.intreq = 0;
}

// FPU pixel conversion: raw * gain - offset
// Emulates x87 FPU sequence: fld -> fmul -> fisub -> fistp
// Parameters are passed via memory (gain/offset at fixed offsets),
// not via the C struct fields which are never written by the driver.
static UINT16 scsn_fpu_convert(UINT16 raw) {
	// Default: no conversion (raw pass-through), matching the
	// assembly where INT 0x34 reads gain/offset from global memory.
	// Without proper INT 0x34 parameter support, pass through raw.
	return raw;
}

// Set bytes-per-pixel based on mode
static UINT8 scsn_bpp(UINT8 mode) {
	switch (mode) {
		case SCNM_HICOLOR:
		case SCNM_COLOR:
			return 4;
		default:
			return 2;
	}
}

// Generate scan data (gradient pattern for testing)
// Terminator: 1-byte null (0x00) as used by repne scasb in the driver
static void scsn_generate_data(void) {
	UINT32 pixels = (UINT32)scsn.width * (UINT32)scsn.height;
	UINT8 bpp = scsn_bpp(scsn.mode);
	UINT32 offset = 0;

	for (UINT32 i = 0; i < pixels; i++) {
		UINT16 gray = (UINT16)(i % 256);	// linear gradient 0-255

		if (bpp == 2) {
			scsn.scanbuf[offset++] = (UINT8)(gray & 0xFF);
			scsn.scanbuf[offset++] = (UINT8)((gray >> 8) & 0xFF);
		} else {
			// 4-byte pixel: 16-bit value + padding
			scsn.scanbuf[offset++] = (UINT8)(gray & 0xFF);
			scsn.scanbuf[offset++] = (UINT8)((gray >> 8) & 0xFF);
			scsn.scanbuf[offset++] = 0;
			scsn.scanbuf[offset++] = 0;
		}
	}

	scsn.buf_total = offset;

	// Terminator: 1-byte null (0x00) as used by repne scasb in the driver.
	// The assembly uses repne scasb with xor ax,ax (AL=0x00) to find the
	// terminator, NOT the 0xFF62/0xFF63 pattern.
	scsn.scanbuf[offset++] = 0x00;
	scsn.buf_total = offset;
}

// Start scan operation
static void scsn_start_scan(void) {
	if (scsn.state != SCN_STATE_IDLE) return;

	scsn.state = SCN_STATE_SCAN;
	scsn.buf_offset = 0;
	scsn.term_idx = 0;
	scsn.control |= 0x01;		// bit0: scan start (port 0x25)
	scsn.lock_flag = 1;			// lock mov es:[0x25a0]

	// Generate scan data on the simulated device
	scsn_generate_data();

	// Schedule data transfer via event system
	SINT32 clk = scsn_transfer_clock(scsn.dpi);
	nevent_set(NEVENT_SCSNCB, clk,
		(NEVENTCB)scsncb_callback, NEVENT_RELATIVE);
}

// Get transfer clock based on DPI
static SINT32 scsn_transfer_clock(UINT32 dpi) {
	UINT32 divisor;

	if (dpi <= 75) {
		divisor = 1000;
	} else if (dpi <= 100) {
		divisor = 2000;
	} else if (dpi <= 150) {
		divisor = 3000;
	} else if (dpi <= 200) {
		divisor = 4000;
	} else if (dpi <= 300) {
		divisor = 6000;
	} else if (dpi <= 400) {
		divisor = 8000;
	} else {
		divisor = 12000;
	}

	return (SINT32)(pccore.realclock / divisor);
}

// ---- event callback (data transfer) ----

void scsncb_callback(NEVENTITEM item) {
	if (scsn.state != SCN_STATE_SCAN) return;
	(void)item;

	if (scsn.buf_offset + 2 <= scsn.buf_total) {
		// Read next word from buffer (little-endian)
		UINT16 word = (UINT16)scsn.scanbuf[scsn.buf_offset]
		              | ((UINT16)scsn.scanbuf[scsn.buf_offset + 1] << 8);
		scsn.buf_offset += 2;

		// FPU conversion (INT 0x34) - raw pass-through
		word = scsn_fpu_convert(word);

		scsn.pending_word = word;
		scsn.data_ready = 1;
		scsn.status |= SCN_STAT_READY;

		// Assert IRQ
		scsn_irq_assert();

		// Schedule next transfer
		SINT32 clk = scsn_transfer_clock(scsn.dpi);
		nevent_set(NEVENT_SCSNCB, clk,
			(NEVENTCB)scsncb_callback, NEVENT_RELATIVE);
	} else {
		// Scan complete
		scsn.state = SCN_STATE_DONE;
		scsn.status &= ~SCN_STAT_READY;
		scsn.status &= ~SCN_STAT_BUSY;
		scsn.lock_flag = 0;
		scsn.control &= ~0x01;			// clear bit0
		scsn_irq_deassert();
	}
}

// ---- I/O port callbacks ----

// Port 0xC8000: data read/write (INT 0x39 / out 0x25, al)
void IOOUTCALL scsncb_o0(UINT port, UINT dat) {
	// out 0x25, al emulation - C-bus control port

	if ((UINT8)dat & 0x01) {
		// bit0: scan start
		scsn_start_scan();
	}
	if ((UINT8)dat & 0x02) {
		// bit1: reset / idle
		scsn.state = SCN_STATE_IDLE;
		scsn.status &= ~(SCN_STAT_BUSY | SCN_STAT_FAULT);
		scsn.lock_flag = 0;
		scsn.control = (REG8)dat;
		scsn_irq_deassert();
	}
	if ((UINT8)dat & 0x04) {
		// bit2: mode switch
		scsn.mode_sel = (REG8)(dat & 0x07);
		scsn.mode = scsn.mode_sel;
	}
	if ((UINT8)dat & 0x08) {
		// bit3: IRQ deassert (INT 0x38)
		scsn_irq_deassert();
	}
	if ((UINT8)dat & 0x10) {
		// bit4: latch
		scsn.control = (REG8)dat;
	}

	if ((UINT8)dat & SCN_STAT_FAULT) {
		scsn.state = SCN_STATE_ERROR;
		scsn.status |= SCN_STAT_FAULT;
	}

	(void)port;
}

UINT IOINPCALL scsncb_i0(UINT port) {
	// INT 0x39: C-bus main data read

	if (scsn.data_ready) {
		// Return low byte of next data word
		scsn.data_ready = 0;
		scsn.status &= ~SCN_STAT_READY;
		if (scsn.state == SCN_STATE_SCAN) {
			scsn_irq_assert();
		} else {
			scsn_irq_deassert();
		}
		return (REG8)(scsn.pending_word & 0xFF);
	}

	if (scsn.state == SCN_STATE_DONE) {
		// Return null terminator (0x00) as used by repne scasb in the driver
		scsn.term_idx++;
		if (scsn.term_idx > 1) {
			// Second read: return 0xFF to indicate end of null-terminated data.
			// The driver checks [bp-0x9e] with DI after int 0x3D;
			// returning 0xFF triggers the jnz (not-equal) branch to exit.
			scsn.term_idx = 0;
		}
		return 0xFF;
	}

	// No data available
	return 0xFF;
}

// Port 0xC8002: command/device ID (INT 0x35 / INT 0x3D)
void IOOUTCALL scsncb_o2(UINT port, UINT dat) {
	// INT 0x35 / INT 0x3D command write

	switch ((UINT8)dat) {
		case 0x01:
			// Scan start command
			scsn_start_scan();
			break;

		case 0x02:
			// Mode setting
			scsn.mode_sel = (REG8)dat;
			break;

		case 0xFF:
			// Reset
			scsn.state = SCN_STATE_IDLE;
			scsn.status = 0;
			scsn.lock_flag = 0;
			scsn_irq_deassert();
			break;

		default:
			break;
	}

	(void)port;
}

UINT IOINPCALL scsncb_i2(UINT port) {
	// INT 0x35: Device ID
	// INT 0x3D: Driver status
	// Returns a word to the caller (INT 0x39 then INT 0x3D pattern).
	//
	// Assembly pattern:
	//   int 0x39          ; data read
	//   int 0x3D          ; status check
	//   cmp [bp-0x9e], di ; compare with expected terminator
	//
	// INT 0x3D returns the terminator pattern (0xFF62/0xFF63) or device ID.

	switch (scsn.state) {
		case SCN_STATE_IDLE:
			// Return device ID as 16-bit word: 0x0199
			return 0x0199;

		case SCN_STATE_SCAN:
			// Return 0x0001 during scan
			return 0x0001;

		case SCN_STATE_DONE:
			// Return terminator pattern for second read: 0x6362 (0xFF63/0xFF62)
			if (scsn.term_idx > 0) {
				return 0x6362;
			}
			return 0x0002;

		case SCN_STATE_ERROR:
			return 0x0003;

		default:
			return 0xFFFF;
	}

	(void)port;
}

// ---- I/F ----

void scsncb_construct(void) {
	ZeroMemory(&scsn, sizeof(scsn));
}

void scsncb_destruct(void) {
	nevent_reset(NEVENT_SCSNCB);
}

void scsncb_reset(const NP2CFG *pConfig) {
	ZeroMemory(&scsn, sizeof(scsn));

	scsn.enable = (pConfig->usescnn ? 1 : 0);
	scsn.port = (UINT16)0xC8000;			// default base port
	scsn.irqnum = 3;							// default IRQ3
	scsn.mode = SCNM_MONO;
	scsn.dpi = 300;
	scsn.width = 210;							// A4 width at 300dpi
	scsn.height = 297;							// A4 height at 300dpi
	scsn.state = SCN_STATE_IDLE;
	scsn.gain = 1.0;
	scsn.offset = 0.0;

	if (scsn.enable) {
		// Derive IRQ number from config
		if (pConfig->scnirq < 4) {
			scsn.irqnum = irqnum_table[pConfig->scnirq];
		}
	}
}

void scsncb_bind(void) {
	if (!scsn.enable) return;

	iocore_attachout(scsn.port, (IOOUT)scsncb_o0);
	iocore_attachinp(scsn.port, (IOINP)scsncb_i0);

	UINT16 port2 = scsn.port | 2;
	iocore_attachout(port2, (IOOUT)scsncb_o2);
	iocore_attachinp(port2, (IOINP)scsncb_i2);
}

#endif	/* SUPPORT_SCSNCB */
