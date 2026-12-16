// Eve's Dilemma - Eve (ESP32-C3 Super Mini)
// Eve sta pe sectiunea detasabila a tubului: receptorul spre Alice, emitatorul spre Bob. Echipa o comanda
// de pe ecran: RETRIMITE (masoara si retrimite) si DURATA / PAUZA purtatoarei IR spre Bob, aplicate de la
// blocul urmator. Ce combinatie orbeste detectorul lui Bob e descris in docs/breaq-spec.md, Statia 3.
// Firmware-ul nu afiseaza simbolurile (a,b). Flag-ul merge doar pe UART spre ecran (eve/screen).
//
// Protocolul cu ecranul, linii de text la 115200 (aceleasi comenzi merg si pe USB, pentru test):
//   ecran -> Eve:  T07  (ID echipa)   R1 / R0  (retrimite)   D<ms>  (durata)   P<ms>  (pauza)
//   Eve -> ecran:  T07   R1 / R0   D<ms>   P<ms>  (confirmari; valorile din afara listelor se ignora)
//                  B<bloc> <R> <D> <P>                                     bloc nou, cu setarile lui
//                  S<t|s|q>                                faza: transmisie, sifting, esantion + verdict
//                  E<128 hex>  O<128 hex>      pulsurile prinse de Eve / detectate de Bob (bitmap, live)
//                  V<bloc> <prinse> <retrimise> <detectate> <erori> <esantion> <ok>   verdictul lui Bob
//                  F<echipa> <flag>                                        cifrul decriptat
//                  X<echipa> <cifru hex>                                   cifru care nu se decripteaza
#include <BreaqEve.h>
#include "secrets.h"  // K_LINK (canalul IR, comun cu Alice si Bob)

// Test: flag-ul apare si pe serialul USB. 0 la eveniment (USB-ul lui Eve e sigilat, flag-ul doar pe ecran).
#define EVE_FLAG_ON_USB 0

static const eve::Role SELF = eve::ROLE_EVE;

static HardwareSerial &Screen = Serial1;
static bool g_relay = true, g_relay_next = true;  // RETRIMITE
static uint16_t g_dur_ms = eve::EVE_DUR_DEFAULT, g_dur_next = eve::EVE_DUR_DEFAULT;          // DURATA
static uint16_t g_period_ms = eve::EVE_PERIOD_DEFAULT, g_period_next = eve::EVE_PERIOD_DEFAULT;  // PAUZA
static uint32_t g_seen_sent_ms;
static char g_team[3];  // "" pana se introduce pe ecran
static uint16_t g_block;
static uint32_t g_nonce;
static bool g_active;
static uint8_t g_seen[eve::BB84_BITMAP_BYTES];  // pulsuri deja prinse (si ecoul propriu, daca ajunge)
static uint8_t g_bits[eve::BB84_BITMAP_BYTES];  // bitul masurat de Eve
static uint16_t g_captured, g_relayed;
static uint8_t g_k32[32];
static bool g_have_key;

// Coada de cadre spre Bob: Eve ramane in urma lui Alice cu purtatoarele de blinding
static uint32_t g_queue[eve::BB84_N];
static uint16_t g_q_head, g_q_tail;
static uint32_t g_tx_free_ms;  // cel mai devreme moment pentru urmatoarea emisie
static uint32_t g_carrier_ms;
static bool g_carrier_sent;
static bool g_frame_since_carrier;  // intre doua lumini trece cel putin un cadru, altfel Eve nu mai retrimite

static void on_frame(uint32_t bits) {
	uint16_t idx;
	uint8_t enc;
	if (!g_active || !eve::qframe_unpack(bits, idx, enc) || idx >= eve::BB84_N || eve::bm_get(g_seen, idx)) return;
	eve::bm_set(g_seen, idx, true);
	g_captured++;
	if (!g_relay) return;
	const uint8_t *k = (const uint8_t *)K_LINK;
	uint8_t ks = eve::sym_keystream(k, sizeof(K_LINK) - 1, g_nonce, idx);
	uint8_t sym = enc ^ ks;
	uint8_t my_basis = esp_random() & 1;
	uint8_t bit = my_basis == eve::sym_basis(sym) ? eve::sym_bit(sym) : (esp_random() & 1);
	eve::bm_set(g_bits, idx, bit);
	g_queue[g_q_tail++] = eve::qframe_pack(idx, eve::sym_make(my_basis, bit) ^ ks);
}

// Lumina merge tot blocul, chiar fara cadre de retrimis; cadrele asteapta IR_FRAME_GAP_MS dupa ea
static void pump_tx() {
	if (!g_active || (int32_t)(millis() - g_tx_free_ms) < 0) return;
	bool queued = g_q_head != g_q_tail;
	if (g_dur_ms && (!g_carrier_sent || millis() - g_carrier_ms >= g_period_ms) &&
	    (g_frame_since_carrier || !queued)) {
		g_carrier_ms = millis();
		eve::ir_send_carrier(g_dur_ms);  // blocheaza DURATA ms
		g_carrier_sent = true;
		g_frame_since_carrier = false;
	} else if (queued) {
		uint32_t f = g_queue[g_q_head++];
		eve::ir_send_bits(f, eve::QFRAME_BITS);
		g_frame_since_carrier = true;
		g_relayed++;
		digitalWrite(eve::PIN_LED, (g_relayed >> 3) & 1);
	} else {
		return;
	}
	g_tx_free_ms = millis() + eve::IR_FRAME_GAP_MS;
}

static void send_bitmap(char tag, const uint8_t *bm) {
	char line[2 + 2 * eve::BB84_BITMAP_BYTES + 1];
	line[0] = tag;
	for (uint16_t i = 0; i < eve::BB84_BITMAP_BYTES; i++) sprintf(line + 1 + 2 * i, "%02x", bm[i]);
	Screen.printf("%s\n", line);
}

static void on_sift(const eve::MsgSift &s) {
	eve::KeyBits key = {};
	for (uint16_t i = 0; i < eve::BB84_N; i++)
		if (eve::bm_get(s.match, i) && !eve::bm_get(s.sample, i)) eve::key_add_bit(key, eve::bm_get(g_bits, i));
	eve::derive_key(g_block, g_nonce, key, g_k32);
	g_have_key = true;
}

static void on_cipher(const eve::MsgCipher &c) {
	char pt[eve::CIPHER_MAX + 1] = {};
	uint8_t len = min(c.len, eve::CIPHER_MAX);
	memcpy(pt, c.ct, len);
	eve::aes_ctr(g_k32, (uint8_t *)pt, len);
	bool good = len == 6 + 12 + 1 && memcmp(pt, "BREAQ{", 6) == 0 && pt[len - 1] == '}';
	for (int i = 6; good && i < 18; i++) good = isxdigit(pt[i]) && !isupper(pt[i]);
	if (!good) {
		// Cheia lui Eve nu e cea a lui Bob: arata doar cifrul
		Screen.printf("X%.2s ", c.team);
		for (uint8_t i = 0; i < len; i++) Screen.printf("%02x", c.ct[i]);
		Screen.print('\n');
		Serial.printf("[Eve] bloc %u: echipa %.2s, cifrul nu se decripteaza\n", g_block, c.team);
		return;
	}
	Screen.printf("F%.2s %s\n", c.team, pt);
#if EVE_FLAG_ON_USB
	Serial.printf("[Eve] bloc %u: echipa %.2s, cifru decriptat: %s\n", g_block, c.team, pt);
#else
	Serial.printf("[Eve] bloc %u: echipa %.2s, cifru decriptat, trimis pe ecran\n", g_block, c.team);
#endif
}

static void send_team() {
	if (!g_team[0]) return;
	eve::MsgTeamId t = {};
	memcpy(t.id, g_team, 2);
	eve::link_send_n(eve::MSG_TEAM_ID, &t, sizeof(t));
}

static void on_command(const char *cmd) {
	if (cmd[0] == 'T' && isdigit(cmd[1]) && isdigit(cmd[2]) && !cmd[3]) {
		if (strncmp(g_team, cmd + 1, 2) != 0) {
			memcpy(g_team, cmd + 1, 2);
			g_team[2] = 0;
			send_team();
			Serial.printf("[Eve] echipa %s\n", g_team);
		}
		Screen.printf("T%s\n", g_team);
	} else if (cmd[0] == 'R' && (cmd[1] == '0' || cmd[1] == '1') && !cmd[2]) {
		bool on = cmd[1] == '1';
		if (on != g_relay_next) Serial.printf("[Eve] de la blocul urmator: retrimite %s\n", on ? "DA" : "NU");
		g_relay_next = on;
		Screen.printf("R%c\n", cmd[1]);
	} else if ((cmd[0] == 'D' || cmd[0] == 'P') && isdigit(cmd[1])) {
		char *end;
		unsigned long ms = strtoul(cmd + 1, &end, 10);
		if (*end) return;
		bool dur = cmd[0] == 'D';
		if (dur ? !eve::eve_dur_valid(ms) : !eve::eve_period_valid(ms)) return;
		uint16_t &next = dur ? g_dur_next : g_period_next;
		if (ms != next) Serial.printf("[Eve] de la blocul urmator: %s %lu ms\n", dur ? "durata" : "pauza", ms);
		next = ms;
		Screen.printf("%c%lu\n", cmd[0], ms);
	}
}

// Citeste linii de comenzi de pe un stream; buf tine linia in curs
static void read_commands(Stream &in, char *buf, size_t cap, size_t &n) {
	while (in.available()) {
		char ch = in.read();
		if (ch == '\n' || ch == '\r') {
			buf[n] = 0;
			if (n) on_command(buf);
			n = 0;
		} else if (n + 1 < cap) {
			buf[n++] = ch;
		}
	}
}

void setup() {
	Serial.begin(115200);
	pinMode(eve::PIN_LED, OUTPUT);
	digitalWrite(eve::PIN_LED, HIGH);
	Screen.begin(115200, SERIAL_8N1, eve::PIN_SCREEN_RX, eve::PIN_SCREEN_TX);
	if (!eve::link_begin(SELF, nullptr)) Serial.println("ESP-NOW init a esuat");
	if (!eve::ir_tx_begin()) Serial.println("IR TX (RMT) init a esuat");
	eve::ir_rx_begin(eve::QFRAME_BITS);
	Serial.printf("[%s] pornit: retrimite DA, durata %u ms, pauza %u ms (comenzi: T07, R1/R0, D<ms>, P<ms>)\n",
	              eve::role_name(SELF), g_dur_ms, g_period_ms);
}

void loop() {
	static char usb_buf[8], scr_buf[8];
	static size_t usb_n, scr_n;
	read_commands(Serial, usb_buf, sizeof(usb_buf), usb_n);
	read_commands(Screen, scr_buf, sizeof(scr_buf), scr_n);

	eve::IrEvent ev;
	while (eve::ir_rx_poll(ev))
		if (ev.type == eve::IR_FRAME) on_frame(ev.bits);
	pump_tx();
	if (g_active && millis() - g_seen_sent_ms > 1000) {
		send_bitmap('E', g_seen);
		g_seen_sent_ms = millis();
	}

	eve::Msg m;
	while (eve::link_poll(m)) {
		uint16_t block;
		memcpy(&block, m.payload, 2);
		if (m.hdr.type == eve::MSG_BLOCK_START && m.len >= sizeof(eve::MsgBlockStart)) {
			eve::MsgBlockStart st;
			memcpy(&st, m.payload, sizeof(st));
			if (g_active && st.block == g_block) continue;  // duplicat
			g_block = st.block;
			g_nonce = st.nonce;
			memset(g_seen, 0, sizeof(g_seen));
			memset(g_bits, 0, sizeof(g_bits));
			g_captured = g_relayed = g_q_head = g_q_tail = 0;
			g_carrier_sent = g_have_key = g_frame_since_carrier = false;
			g_relay = g_relay_next;
			g_dur_ms = g_dur_next;
			g_period_ms = g_period_next;
			g_active = true;
			g_seen_sent_ms = millis();
			send_team();  // Alice poate fi repornita intre timp
			Serial.printf("[Eve] bloc %u: retrimite %s, durata %u ms, pauza %u ms\n", g_block, g_relay ? "DA" : "NU",
			              g_dur_ms, g_period_ms);
			Screen.printf("B%u %u %u %u\nSt\n", g_block, g_relay, g_dur_ms, g_period_ms);
		} else if (block != g_block) {
			continue;
		} else if (m.hdr.type == eve::MSG_PROGRESS && g_active && m.len >= sizeof(eve::MsgProgress)) {
			eve::MsgProgress p;
			memcpy(&p, m.payload, sizeof(p));
			send_bitmap('O', p.detected);
		} else if (m.hdr.type == eve::MSG_SIFT && g_active && m.len >= sizeof(eve::MsgSift)) {
			static eve::MsgSift s;
			memcpy(&s, m.payload, sizeof(s));
			if (!g_have_key) {  // prima copie
				send_bitmap('E', g_seen);
				Screen.print("Ss\n");
			}
			on_sift(s);
		} else if (m.hdr.type == eve::MSG_VERDICT && g_active && m.len >= sizeof(eve::MsgVerdict)) {
			eve::MsgVerdict v;
			memcpy(&v, m.payload, sizeof(v));
			g_active = false;
			digitalWrite(eve::PIN_LED, HIGH);
			Screen.print("Sq\n");
			Serial.printf("[Eve] bloc %u: prinse %u, retrimise %u, Bob: detectate %u, QBER %.1f%% (%u/%u) -> %s\n",
			              g_block, g_captured, g_relayed, v.detected, eve::qber_pct(v.errors, v.sample), v.errors, v.sample,
			              v.ok ? "OK" : "ABORT");
			Screen.printf("V%u %u %u %u %u %u %u\n", g_block, g_captured, g_relayed, v.detected, v.errors, v.sample, v.ok);
		} else if (m.hdr.type == eve::MSG_CIPHER && g_have_key && m.len >= 3) {
			eve::MsgCipher c = {};
			memcpy(&c, m.payload, min((size_t)m.len, sizeof(c)));
			g_have_key = false;
			on_cipher(c);
		}
	}
}
