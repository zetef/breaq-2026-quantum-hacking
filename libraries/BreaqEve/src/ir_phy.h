// Strat fizic IR pentru Eve's Dilemma: KY-005 (TX, activ pe HIGH) -> VS1838B (RX, activ pe LOW).
// Codare pe distanta intre pulsuri (ca NEC): fiecare bit = un mark de purtatoare 38 kHz + un spatiu;
// bitul se citeste din perioada dintre inceputurile a doua mark-uri consecutive, care nu e afectata
// de scurtarea mark-urilor in receptor (masurat: 600 us trimis -> ~520-600 us vazut).
// Cadru: header (mark lung) + N biti MSB first + mark de stop care inchide ultimul bit.
#pragma once
#include <Arduino.h>

namespace eve {

// Timpi de emisie (us)
const uint16_t IR_HDR_MARK_US = 2400;
const uint16_t IR_HDR_SPACE_US = 1200;
const uint16_t IR_MARK_US = 600;
const uint16_t IR_SPACE0_US = 600;    // perioada bit 0 = 1200 us
const uint16_t IR_SPACE1_US = 1700;   // perioada bit 1 = 2300 us
const uint32_t IR_CARRIER_HZ = 38000;
// Liniste minima intre cadre. Cu 10 ms AGC-ul VS1838B pierde ~90% din cadre; 30 ms merge, 50 ms lasa
// rezerva (masurat: 2459 cadre fara pierderi). Se aplica si la emisia lui Eve.
const uint32_t IR_FRAME_GAP_MS = 50;

// Praguri de receptie (us)
const uint32_t IR_GLITCH_US = 200;              // LOW sau HIGH mai scurt e zgomot (vazut: 86-130 us)
const uint32_t IR_MARK_MIN_US = 250, IR_MARK_MAX_US = 1200;
const uint32_t IR_HDR_MIN_US = 1600, IR_HDR_MAX_US = 3500;
const uint32_t IR_HDR_PERIOD_MIN_US = 2900, IR_HDR_PERIOD_MAX_US = 4500;
const uint32_t IR_PERIOD_MIN_US = 900, IR_PERIOD_SPLIT_US = 1750, IR_PERIOD_MAX_US = 2800;
// Purtatoare continua mai lunga = blinding. VS1838B tine LOW-ul pana la ~400 ms (masurat).
const uint32_t IR_LONG_LOW_US = 50000;

// pin: DAT-ul emitatorului; implicit PIN_IR_TX (Alice il muta pe GPIO4, unde nu are receptor).
bool ir_tx_begin(uint8_t pin);
bool ir_tx_begin();  // pe PIN_IR_TX
// Trimite un cadru (blocant, ~4 ms + ~1.2-2.3 ms per bit).
bool ir_send_bits(uint32_t bits, uint8_t nbits);
// Purtatoare continua (blinding). Tine-o sub ~300 ms: peste ~400 ms receptorul se desensibilizeaza.
bool ir_send_carrier(uint32_t ms);

enum IrEventType : uint8_t { IR_NONE, IR_FRAME, IR_LONG_LOW };

struct IrEvent {
	IrEventType type;
	uint32_t bits;    // IR_FRAME: bitii, MSB first
	uint32_t t_us;    // inceputul header-ului / al LOW-ului lung
	uint32_t low_us;  // IR_LONG_LOW: durata
};

bool ir_rx_begin(uint8_t frame_bits);
// Proceseaza fronturile primite; intoarce true cand are un eveniment.
bool ir_rx_poll(IrEvent &ev);
// Fronturi pierdute pentru ca bufferul ISR era plin (ar trebui sa ramana 0).
uint32_t ir_rx_overflows();

// Diagnostic: de ce se pierd cadrele.
struct IrRxStats {
	uint32_t marks, glitches, headers, frames;
	uint32_t bad_mark, bad_hdr_period, bad_period;  // cadru abandonat din cauza asta
	uint32_t last_bad_mark_us, last_bad_period_us, last_bad_bit;
	uint32_t min_mark_us, max_mark_us;               // mark-uri de date acceptate
};
const IrRxStats &ir_rx_stats();

// Cadrul unui puls cuantic: index (9, in clar) | simbol criptat (2) | CRC-8 (8). Un CRC gresit =
// puls pierdut, nu eroare, ca zgomotul IR sa nu urce QBER-ul.
const uint8_t QFRAME_IDX_BITS = 9;
const uint8_t QFRAME_BITS = QFRAME_IDX_BITS + 2 + 8;
uint32_t qframe_pack(uint16_t idx, uint8_t sym);
bool qframe_unpack(uint32_t bits, uint16_t &idx, uint8_t &sym);

}  // namespace eve
