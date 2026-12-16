#include "ir_phy.h"

#include "BreaqEve.h"

namespace eve {

// ---- TX: RMT cu purtatoare hardware, ca WiFi-ul sa nu intinda timpii ----

static const uint32_t RMT_TICK_HZ = 1000000;  // 1 tick = 1 us; o jumatate de simbol tine max 32767 us
static const uint16_t CARRIER_CHUNK_US = 15000;
static uint8_t g_tx_pin = PIN_IR_TX;

bool ir_tx_begin(uint8_t pin) {
	g_tx_pin = pin;
	if (!rmtInit(g_tx_pin, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_1, RMT_TICK_HZ)) return false;
	// carrier_level = false: purtatoarea moduleaza nivelul HIGH (modulul KY-005 e activ pe HIGH)
	if (!rmtSetCarrier(g_tx_pin, true, false, IR_CARRIER_HZ, 0.5)) return false;
	return rmtSetEOT(g_tx_pin, LOW);
}

bool ir_tx_begin() { return ir_tx_begin(PIN_IR_TX); }

bool ir_send_bits(uint32_t bits, uint8_t nbits) {
	if (nbits == 0 || nbits > 32) return false;
	rmt_data_t sym[34];
	size_t n = 0;
	sym[n++] = {IR_HDR_MARK_US, 1, IR_HDR_SPACE_US, 0};
	for (int i = nbits - 1; i >= 0; i--)
		sym[n++] = {IR_MARK_US, 1, (bits >> i) & 1 ? IR_SPACE1_US : IR_SPACE0_US, 0};
	sym[n++] = {IR_MARK_US, 1, IR_SPACE0_US, 0};  // stop: inchide perioada ultimului bit
	return rmtWrite(g_tx_pin, sym, n, RMT_WAIT_FOR_EVER);
}

bool ir_send_carrier(uint32_t ms) {
	uint32_t us = ms * 1000;
	rmt_data_t sym[48];
	size_t n = 0;
	while (us >= 2 * CARRIER_CHUNK_US && n < 47) {
		sym[n++] = {CARRIER_CHUNK_US, 1, CARRIER_CHUNK_US, 1};
		us -= 2 * CARRIER_CHUNK_US;
	}
	if (us >= 2) sym[n++] = {(uint16_t)(us / 2), 1, (uint16_t)(us - us / 2), 1};
	if (n == 0) return true;
	return rmtWrite(g_tx_pin, sym, n, RMT_WAIT_FOR_EVER);
}

// ---- RX: ISR pune fronturile intr-un buffer circular, decodorul ruleaza in loop() ----

static const uint16_t EDGE_BUF = 256;  // putere a lui 2
static volatile uint32_t g_edge_t[EDGE_BUF];
static volatile uint8_t g_edge_low[EDGE_BUF];
static volatile uint16_t g_head, g_tail;
static volatile uint32_t g_overflows;

static void IRAM_ATTR on_rx_edge() {
	uint32_t now = micros();
	uint16_t next = (g_head + 1) & (EDGE_BUF - 1);
	if (next == g_tail) {
		g_overflows++;
		return;
	}
	g_edge_t[g_head] = now;
	g_edge_low[g_head] = digitalRead(PIN_IR_RX) == LOW;
	g_head = next;
}

// Starea decodorului
static uint8_t g_frame_bits;
static bool g_in_mark;           // LOW in curs
static bool g_have_mark;         // mark incheiat, inca nefinalizat (asteptam sa vedem daca e glitch HIGH)
static uint32_t g_mark_start, g_mark_end;
static int8_t g_nbits = -1;      // -1 = fara cadru; 0..N = biti primiti dupa header
static bool g_after_hdr;
static uint32_t g_last_start, g_hdr_start, g_bits;

bool ir_rx_begin(uint8_t frame_bits) {
	g_frame_bits = frame_bits;
	pinMode(PIN_IR_RX, INPUT_PULLUP);
	attachInterrupt(PIN_IR_RX, on_rx_edge, CHANGE);
	return true;
}

uint32_t ir_rx_overflows() { return g_overflows; }

static IrRxStats g_st = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, UINT32_MAX, 0};
const IrRxStats &ir_rx_stats() { return g_st; }

// Un mark complet [start, start+len): header, bit de date sau LOW lung.
static bool finalize_mark(uint32_t start, uint32_t len, IrEvent &ev) {
	if (len < IR_GLITCH_US) {
		g_st.glitches++;
		return false;
	}
	g_st.marks++;
	if (len >= IR_LONG_LOW_US) {
		g_nbits = -1;
		ev = {IR_LONG_LOW, 0, start, len};
		return true;
	}
	if (len >= IR_HDR_MIN_US && len <= IR_HDR_MAX_US) {
		g_st.headers++;
		g_nbits = 0;
		g_after_hdr = true;
		g_bits = 0;
		g_hdr_start = g_last_start = start;
		return false;
	}
	if (g_nbits < 0) return false;
	if (len < IR_MARK_MIN_US || len > IR_MARK_MAX_US) {
		g_st.bad_mark++;
		g_st.last_bad_mark_us = len;
		g_st.last_bad_bit = g_nbits;
		g_nbits = -1;
		return false;
	}
	if (len < g_st.min_mark_us) g_st.min_mark_us = len;
	if (len > g_st.max_mark_us) g_st.max_mark_us = len;
	uint32_t period = start - g_last_start;
	g_last_start = start;
	if (g_after_hdr) {
		g_after_hdr = false;
		if (period < IR_HDR_PERIOD_MIN_US || period > IR_HDR_PERIOD_MAX_US) {
			g_st.bad_hdr_period++;
			g_st.last_bad_period_us = period;
			g_nbits = -1;
		}
		return false;  // primul mark de date deschide perioada bitului 0
	}
	if (period < IR_PERIOD_MIN_US || period > IR_PERIOD_MAX_US) {
		g_st.bad_period++;
		g_st.last_bad_period_us = period;
		g_st.last_bad_bit = g_nbits;
		g_nbits = -1;
		return false;
	}
	g_bits = (g_bits << 1) | (period > IR_PERIOD_SPLIT_US ? 1 : 0);
	if (++g_nbits < g_frame_bits) return false;
	g_nbits = -1;
	g_st.frames++;
	ev = {IR_FRAME, g_bits, g_hdr_start, 0};
	return true;
}

bool ir_rx_poll(IrEvent &ev) {
	ev.type = IR_NONE;
	while (g_tail != g_head) {
		uint32_t t = g_edge_t[g_tail];
		bool low = g_edge_low[g_tail];
		g_tail = (g_tail + 1) & (EDGE_BUF - 1);
		bool got = false;
		if (low) {
			if (g_in_mark) continue;
			g_in_mark = true;
			if (g_have_mark && t - g_mark_end < IR_GLITCH_US) {
				g_have_mark = false;  // HIGH scurt in mijlocul unui mark: il continuam
				continue;
			}
			if (g_have_mark) {
				g_have_mark = false;
				got = finalize_mark(g_mark_start, g_mark_end - g_mark_start, ev);
			}
			g_mark_start = t;
		} else {
			if (!g_in_mark) continue;
			g_in_mark = false;
			g_have_mark = true;
			g_mark_end = t;
		}
		if (got) return true;
	}
	// Ultimul mark se finalizeaza cand e clar ca nu urmeaza un glitch HIGH
	if (g_have_mark && !g_in_mark && micros() - g_mark_end >= IR_GLITCH_US) {
		g_have_mark = false;
		return finalize_mark(g_mark_start, g_mark_end - g_mark_start, ev);
	}
	return false;
}

// ---- Cadrul unui puls cuantic ----

static uint8_t crc8(const uint8_t *data, size_t len) {
	uint8_t crc = 0;
	for (size_t i = 0; i < len; i++) {
		crc ^= data[i];
		for (int b = 0; b < 8; b++) crc = crc & 0x80 ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
	}
	return crc;
}

static const uint16_t QFRAME_IDX_MASK = (1u << QFRAME_IDX_BITS) - 1;

uint32_t qframe_pack(uint16_t idx, uint8_t sym) {
	idx &= QFRAME_IDX_MASK;
	uint8_t d[3] = {(uint8_t)(idx >> 8), (uint8_t)idx, (uint8_t)(sym & 3)};
	return ((uint32_t)idx << 10) | ((uint32_t)(sym & 3) << 8) | crc8(d, 3);
}

bool qframe_unpack(uint32_t bits, uint16_t &idx, uint8_t &sym) {
	idx = (bits >> 10) & QFRAME_IDX_MASK;
	sym = (bits >> 8) & 3;
	uint8_t d[3] = {(uint8_t)(idx >> 8), (uint8_t)idx, sym};
	return crc8(d, 3) == (bits & 0xFF);
}

}  // namespace eve
