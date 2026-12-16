// Eve's Dilemma - Alice (ESP32-C3 Super Mini)
// BB84 in bucla: un bloc de BB84_N pulsuri IR, sifting si QBER cu Bob pe ESP-NOW, iar la OK
// trimite AES-CTR(cheie, flag) pe canalul public. Protocolul e descris in libraries/BreaqEve/src/bb84.h.
#include <BreaqCommon.h>
#include <BreaqEve.h>
#include "secrets.h"  // STATION_SECRET (flag) si K_LINK (canalul IR, comun cu Bob)

static const eve::Role SELF = eve::ROLE_ALICE;
static const uint8_t PIN_IR_TX = 4;  // DAT-ul KY-005 pe Alice (Eve ramane pe eve::PIN_IR_TX = 1)
static const uint32_t REPORT_TIMEOUT_MS = 15000;  // Bob asteapta BB84_RX_SILENCE_MS dupa BLOCK_END
static const uint32_t VERDICT_TIMEOUT_MS = 5000;
static const uint32_t PAUSE_MS = 3000;            // intre blocuri

enum State { START, WAIT_REPORT, WAIT_VERDICT, PAUSE };

static State g_state = START;
static uint32_t g_since;
static uint16_t g_block;
static uint32_t g_nonce;
static uint8_t g_sym[eve::BB84_N];  // simbolurile in clar ale blocului curent
static eve::MsgSift g_sift;
static char g_team[3] = "00";       // vine de la Eve (MSG_TEAM_ID), introdus pe ecranul ei

static void set_state(State s) {
	g_state = s;
	g_since = millis();
}

static void send_block() {
	g_block++;
	g_nonce = esp_random();
	for (uint16_t i = 0; i < eve::BB84_N; i++) g_sym[i] = esp_random() & 3;
	eve::MsgBlockStart st = {g_block, g_nonce, eve::BB84_N};
	eve::link_send_n(eve::MSG_BLOCK_START, &st, sizeof(st));
	Serial.printf("[Alice] bloc %u: trimit %u pulsuri (echipa %s)\n", g_block, eve::BB84_N, g_team);
	delay(eve::BB84_START_LEAD_MS);
	const uint8_t *k = (const uint8_t *)K_LINK;
	for (uint16_t i = 0; i < eve::BB84_N; i++) {
		uint8_t enc = g_sym[i] ^ eve::sym_keystream(k, sizeof(K_LINK) - 1, g_nonce, i);
		eve::ir_send_bits(eve::qframe_pack(i, enc), eve::QFRAME_BITS);
		digitalWrite(eve::PIN_LED, (i >> 3) & 1);
		delay(eve::IR_FRAME_GAP_MS);
	}
	digitalWrite(eve::PIN_LED, HIGH);
	eve::MsgBlockEnd end = {g_block};
	eve::link_send_n(eve::MSG_BLOCK_END, &end, sizeof(end));
	set_state(WAIT_REPORT);
}

static void on_report(const eve::MsgBobReport &r) {
	memset(&g_sift, 0, sizeof(g_sift));
	g_sift.block = g_block;
	for (uint16_t i = 0; i < eve::BB84_N; i++) {
		if (!eve::bm_get(r.detected, i) || eve::bm_get(r.bases, i) != eve::sym_basis(g_sym[i])) continue;
		eve::bm_set(g_sift.match, i, true);
		if (esp_random() % eve::BB84_SAMPLE_ONE_IN == 0) {
			eve::bm_set(g_sift.sample, i, true);
			eve::bm_set(g_sift.values, i, eve::sym_bit(g_sym[i]));
		}
	}
	eve::link_send_n(eve::MSG_SIFT, &g_sift, sizeof(g_sift));
	Serial.printf("[Alice] bloc %u: Bob a detectat %u, potrivite %u, esantion %u\n", g_block,
	              eve::bm_count(r.detected), eve::bm_count(g_sift.match), eve::bm_count(g_sift.sample));
	set_state(WAIT_VERDICT);
}

static void on_verdict(const eve::MsgVerdict &v) {
	Serial.printf("[Alice] bloc %u: QBER %.1f%% (%u/%u) -> %s\n", g_block, eve::qber_pct(v.errors, v.sample),
	              v.errors, v.sample, v.ok ? "OK" : "ABORT");
	if (v.ok) {
		eve::KeyBits key = {};
		for (uint16_t i = 0; i < eve::BB84_N; i++)
			if (eve::bm_get(g_sift.match, i) && !eve::bm_get(g_sift.sample, i)) eve::key_add_bit(key, eve::sym_bit(g_sym[i]));
		uint8_t k32[32];
		eve::derive_key(g_block, g_nonce, key, k32);
		char flag[breaq::FLAG_BUF_LEN];
		breaq::make_flag(STATION_SECRET, g_team, flag);
		eve::MsgCipher c = {};
		c.block = g_block;
		memcpy(c.team, g_team, 2);
		c.len = strlen(flag);
		memcpy(c.ct, flag, c.len);
		eve::aes_ctr(k32, c.ct, c.len);
		eve::link_send_n(eve::MSG_CIPHER, &c, sizeof(c));
		Serial.printf("[Alice] bloc %u: cheie %u biti (amprenta %02x%02x%02x%02x), cifru trimis\n", g_block, key.n,
		              k32[0], k32[1], k32[2], k32[3]);
	}
	set_state(PAUSE);
}

void setup() {
	Serial.begin(115200);
	pinMode(eve::PIN_LED, OUTPUT);
	digitalWrite(eve::PIN_LED, HIGH);
	if (!eve::link_begin(SELF, nullptr)) Serial.println("ESP-NOW init a esuat");
	if (!eve::ir_tx_begin(PIN_IR_TX)) Serial.println("IR TX (RMT) init a esuat");
	Serial.printf("[%s] pornit\n", eve::role_name(SELF));
	set_state(PAUSE);
}

void loop() {
	eve::Msg m;
	while (eve::link_poll(m)) {
		uint16_t block;
		memcpy(&block, m.payload, 2);
		if (m.hdr.type == eve::MSG_TEAM_ID && m.len >= sizeof(eve::MsgTeamId)) {
			eve::MsgTeamId t;
			memcpy(&t, m.payload, sizeof(t));
			if (isdigit(t.id[0]) && isdigit(t.id[1]) && strncmp(g_team, t.id, 2) != 0) {
				memcpy(g_team, t.id, 2);
				Serial.printf("[Alice] echipa %s\n", g_team);
			}
		} else if (block != g_block) {
			continue;  // mesaj vechi sau duplicat
		} else if (g_state == WAIT_REPORT && m.hdr.type == eve::MSG_BOB_REPORT && m.len >= sizeof(eve::MsgBobReport)) {
			static eve::MsgBobReport r;
			memcpy(&r, m.payload, sizeof(r));
			on_report(r);
		} else if (g_state == WAIT_VERDICT && m.hdr.type == eve::MSG_VERDICT && m.len >= sizeof(eve::MsgVerdict)) {
			eve::MsgVerdict v;
			memcpy(&v, m.payload, sizeof(v));
			on_verdict(v);
		}
	}

	switch (g_state) {
	case START: send_block(); break;
	case WAIT_REPORT:
		if (millis() - g_since > REPORT_TIMEOUT_MS) {
			Serial.printf("[Alice] bloc %u: Bob nu a raspuns, abandonez blocul\n", g_block);
			set_state(PAUSE);
		}
		break;
	case WAIT_VERDICT:
		if (millis() - g_since > VERDICT_TIMEOUT_MS) {
			Serial.printf("[Alice] bloc %u: fara verdict de la Bob, abandonez blocul\n", g_block);
			set_state(PAUSE);
		}
		break;
	case PAUSE:
		if (millis() - g_since > PAUSE_MS) set_state(START);
		break;
	}
}
