// Eve's Dilemma - Bob (ESP32-C3 Super Mini)
// BB84: masoara fiecare puls IR intr-o baza aleasa aleator, raporteaza bazele, calculeaza QBER-ul pe
// esantionul sacrificat de Alice si da OK / ABORT. Protocolul e descris in libraries/BreaqEve/src/bb84.h.
#include <BreaqEve.h>
#include "secrets.h"  // K_LINK (canalul IR, comun cu Alice)

// Test: procentul de rezultate inversate intentionat (simuleaza un QBER mare fara Eve). 0 in productie.
#define BOB_TEST_FLIP_PCT 0

static const eve::Role SELF = eve::ROLE_BOB;

enum State { IDLE, COLLECT, WAIT_SIFT, WAIT_CIPHER };

static State g_state = IDLE;
static uint16_t g_block;
static uint32_t g_nonce, g_last_ir_ms;
static bool g_end_seen;
static uint32_t g_end_ms;
static eve::MsgBobReport g_rep;
static uint8_t g_result[eve::BB84_BITMAP_BYTES];
static uint8_t g_k32[32];
static uint16_t g_keybits;
static uint32_t g_blind_end;      // orbit pana la acest millis()
static uint32_t g_sat_end;        // saturat (lumina prea lunga) pana la acest millis()
static uint16_t g_blind_frames;  // pulsuri primite orbit in blocul curent
static uint16_t g_sat_frames;    // pulsuri pierdute saturat in blocul curent
static uint32_t g_progress_ms;

static void on_frame(uint32_t bits) {
	uint16_t idx;
	uint8_t enc;
	if (!eve::qframe_unpack(bits, idx, enc) || idx >= eve::BB84_N) return;
	g_last_ir_ms = millis();
	if (g_state != COLLECT || eve::bm_get(g_rep.detected, idx)) return;
	const uint8_t *k = (const uint8_t *)K_LINK;
	uint8_t sym = enc ^ eve::sym_keystream(k, sizeof(K_LINK) - 1, g_nonce, idx);
	uint8_t my_basis = esp_random() & 1;
	bool result;
	if ((int32_t)(g_sat_end - millis()) > 0) {
		g_sat_frames++;  // saturat: niciun click
		return;
	}
	if ((int32_t)(g_blind_end - millis()) > 0) {
		// Orbit: click doar daca baza fortata = baza lui Bob, altfel pulsul se pierde
		g_blind_frames++;
		if (my_basis != eve::sym_basis(sym)) return;
		result = eve::sym_bit(sym);
	} else {
		result = my_basis == eve::sym_basis(sym) ? eve::sym_bit(sym) : (esp_random() & 1);
	}
#if BOB_TEST_FLIP_PCT > 0
	if (esp_random() % 100 < BOB_TEST_FLIP_PCT) result = !result;
#endif
	eve::bm_set(g_rep.detected, idx, true);
	eve::bm_set(g_rep.bases, idx, my_basis);
	eve::bm_set(g_result, idx, result);
	digitalWrite(eve::PIN_LED, (idx >> 3) & 1);
}

// Detectiile de pana acum, publice (ecranul lui Eve le arata live). O copie: o pierdere nu conteaza.
static void send_progress() {
	eve::MsgProgress p = {g_block, {}};
	memcpy(p.detected, g_rep.detected, sizeof(p.detected));
	eve::link_send(eve::MSG_PROGRESS, &p, sizeof(p));
	g_progress_ms = millis();
}

static void send_report() {
	send_progress();
	eve::link_send_n(eve::MSG_BOB_REPORT, &g_rep, sizeof(g_rep));
	Serial.printf("[Bob] bloc %u: detectate %u din %u (primite orbit: %u, pierdute saturat: %u)\n", g_block,
	              eve::bm_count(g_rep.detected), eve::BB84_N, g_blind_frames, g_sat_frames);
	digitalWrite(eve::PIN_LED, HIGH);
	g_state = WAIT_SIFT;
}

static void on_sift(const eve::MsgSift &s) {
	uint16_t sample = 0, errors = 0;
	eve::KeyBits key = {};
	for (uint16_t i = 0; i < eve::BB84_N; i++) {
		if (!eve::bm_get(s.match, i)) continue;
		if (eve::bm_get(s.sample, i)) {
			sample++;
			if (eve::bm_get(g_result, i) != eve::bm_get(s.values, i)) errors++;
		} else {
			eve::key_add_bit(key, eve::bm_get(g_result, i));
		}
	}
	eve::MsgVerdict v = {g_block, eve::bm_count(g_rep.detected), eve::bm_count(s.match), sample, errors, 0};
	const char *why = "";
	if (v.detected < eve::BB84_MIN_DETECTED) why = "prea putine detectii";
	else if (sample < eve::BB84_MIN_SAMPLE || key.n < eve::BB84_MIN_KEY_BITS) why = "prea putini biti";
	else if (!eve::qber_ok(errors, sample)) why = "QBER prea mare, cineva asculta";
	v.ok = !*why;
	eve::link_send_n(eve::MSG_VERDICT, &v, sizeof(v));
	Serial.printf("[Bob] bloc %u: potrivite %u, esantion %u, erori %u -> QBER %.1f%% -> %s%s%s\n", g_block, v.matched,
	              sample, errors, eve::qber_pct(errors, sample), v.ok ? "OK" : "ABORT", *why ? ": " : "", why);
	if (v.ok) {
		eve::derive_key(g_block, g_nonce, key, g_k32);
		g_keybits = key.n;
		g_state = WAIT_CIPHER;
	} else {
		g_state = IDLE;
	}
}

// Bob nu afiseaza flag-ul; verifica doar ca cifrul se decripteaza intr-un flag bine format.
static void on_cipher(const eve::MsgCipher &c) {
	uint8_t pt[eve::CIPHER_MAX + 1] = {};
	uint8_t len = min(c.len, eve::CIPHER_MAX);
	memcpy(pt, c.ct, len);
	eve::aes_ctr(g_k32, pt, len);
	bool good = len == 6 + 12 + 1 && memcmp(pt, "BREAQ{", 6) == 0 && pt[len - 1] == '}';
	for (int i = 6; good && i < 18; i++) good = isxdigit(pt[i]) && !isupper(pt[i]);
	Serial.printf("[Bob] bloc %u: cheie %u biti (amprenta %02x%02x%02x%02x), cifru %s\n", g_block, g_keybits,
	              g_k32[0], g_k32[1], g_k32[2], g_k32[3], good ? "decriptat corect" : "NU se decripteaza");
	g_state = IDLE;
}

void setup() {
	Serial.begin(115200);
	pinMode(eve::PIN_LED, OUTPUT);
	digitalWrite(eve::PIN_LED, HIGH);
	pinMode(eve::PIN_BASIS, INPUT_PULLUP);
	if (!eve::link_begin(SELF, nullptr)) Serial.println("ESP-NOW init a esuat");
	eve::ir_rx_begin(eve::QFRAME_BITS);
	Serial.printf("[%s] pornit%s\n", eve::role_name(SELF), BOB_TEST_FLIP_PCT ? " (TEST: rezultate inversate)" : "");
}

void loop() {
	eve::IrEvent ev;
	while (eve::ir_rx_poll(ev)) {
		if (ev.type == eve::IR_FRAME) on_frame(ev.bits);
		else if (ev.type == eve::IR_LONG_LOW && ev.low_us >= eve::BOB_SATURATE_LOW_MS * 1000)
			g_sat_end = millis() + eve::BB84_BLIND_HOLD_MS;
		else if (ev.type == eve::IR_LONG_LOW) g_blind_end = millis() + eve::BB84_BLIND_HOLD_MS;
	}

	eve::Msg m;
	while (eve::link_poll(m)) {
		uint16_t block;
		memcpy(&block, m.payload, 2);
		if (m.hdr.type == eve::MSG_BLOCK_START && m.len >= sizeof(eve::MsgBlockStart)) {
			eve::MsgBlockStart st;
			memcpy(&st, m.payload, sizeof(st));
			if (g_state == COLLECT && st.block == g_block) continue;  // duplicat
			g_block = st.block;
			g_nonce = st.nonce;
			memset(&g_rep, 0, sizeof(g_rep));
			g_rep.block = g_block;
			memset(g_result, 0, sizeof(g_result));
			g_end_seen = false;
			g_blind_frames = g_sat_frames = 0;
			g_progress_ms = millis();
			g_last_ir_ms = millis();
			g_state = COLLECT;
			Serial.printf("[Bob] bloc %u: astept pulsuri\n", g_block);
		} else if (block != g_block) {
			continue;
		} else if (m.hdr.type == eve::MSG_BLOCK_END && g_state == COLLECT) {
			if (!g_end_seen) g_end_ms = millis();
			g_end_seen = true;
		} else if (m.hdr.type == eve::MSG_SIFT && g_state == WAIT_SIFT && m.len >= sizeof(eve::MsgSift)) {
			static eve::MsgSift s;
			memcpy(&s, m.payload, sizeof(s));
			on_sift(s);
		} else if (m.hdr.type == eve::MSG_CIPHER && g_state == WAIT_CIPHER && m.len >= 3) {
			eve::MsgCipher c = {};
			memcpy(&c, m.payload, min((size_t)m.len, sizeof(c)));
			on_cipher(c);
		}
	}

	if (g_state == COLLECT && millis() - g_progress_ms > eve::BOB_PROGRESS_MS) send_progress();

	// Fereastra de detectie se inchide dupa BLOCK_END si BB84_RX_SILENCE_MS fara pulsuri IR,
	// dar cel tarziu la BB84_RX_MAX_LAG_MS dupa BLOCK_END
	if (g_state == COLLECT && g_end_seen &&
	    (millis() - g_last_ir_ms > eve::BB84_RX_SILENCE_MS || millis() - g_end_ms > eve::BB84_RX_MAX_LAG_MS))
		send_report();
}
