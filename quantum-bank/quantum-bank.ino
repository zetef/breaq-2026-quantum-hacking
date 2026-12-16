// Quantum Bank (ESP-WROOM-32 Ideaspark): bani Wiesner cu un oracol VERIFY prea vorbaret.
// Regulile jocului si layout-ul notei: docs/breaq-spec.md, Statia 2.
// Adevarul sta in registrul bancii (NVS); nota de pe tag e AES-GCM cu UID-ul tag-ului ca AAD, deci o copie
// bruta pe alt tag nu se decripteaza. Flag-ul apare doar pe OLED, niciodata pe serial.
#include <BreaqCommon.h>
#include <MFRC522.h>
#include <Preferences.h>
#include <SPI.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <bootloader_random.h>
#include <mbedtls/gcm.h>

#include "secrets.h"

// Test: registrul si fiecare VERIFY apar pe serial. 0 la eveniment.
#define BANK_TEST_SERIAL 0

const uint8_t PIN_OLED_SDA = 21;
const uint8_t PIN_OLED_SCL = 22;
const uint8_t PIN_RC522_SS = 17;
const uint8_t PIN_RC522_RST = 16;
// SPI pe pini alesi la montaj (nu VSPI-ul implicit 18/19/23)
const uint8_t PIN_RC522_SCK = 19;
const uint8_t PIN_RC522_MISO = 5;
const uint8_t PIN_RC522_MOSI = 18;
const uint8_t PIN_MODE_A = 12;  // LOW = MEASURE; ambele HIGH = PREPARE (centru). Strapping: doar la GND, niciodata la 3V3
const uint8_t PIN_MODE_B = 13;  // LOW = VERIFY
const uint8_t PIN_BASIS = 14;
const uint8_t PIN_VALUE = 27;
const uint8_t PIN_NEXT = 26;
const uint8_t PIN_ENTER = 25;

const uint8_t N_QUBITS = 8;
const uint8_t MIN_PER_BASIS = 3;  // la mint: cel putin 3 qubiti in Z si 3 in X, ca atacul sa aiba ambele faze
const uint8_t STREAK_NEEDED = 5;  // un qubit cu baza gresita trece 5 la rand doar 1/32 din cazuri
const uint8_t NOTE_BLOCKS[] = {4, 5, 6};  // sectorul 1, fara trailer-ul 7
const uint8_t NOTE_TRAILER = 7;
const uint8_t NOTE_MAGIC = 'Q';
const uint16_t DEBOUNCE_MS = 30;
const uint8_t TAG_MISSES = 5;  // ~0.3 s fara raspuns = tag-ul a plecat
const uint8_t TAG_RETRIES = 10;  // incercari per operatie pe tag (mint-ul a avut nevoie de 8)

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, PIN_OLED_SCL, PIN_OLED_SDA);
MFRC522 rfid(PIN_RC522_SS, PIN_RC522_RST);
Preferences prefs;

// Bitul i din basis: 0 = Z, 1 = X. Bitul i din value: 0 / 1 (in X: 0 = |+>, 1 = |->).
struct Ledger {
	char team[3];
	uint8_t card_uid[10];
	uint8_t card_uid_len;
	uint32_t serial;
	uint8_t basis, value;
};
struct Note {
	uint32_t serial;
	uint8_t basis, value;
};

enum Mode { MEASURE, PREPARE, VERIFY };
enum NoteStatus { N_OK, N_NO_AUTH, N_IO, N_FAKE };
static Ledger g_ledger;
static bool g_has_ledger;
static uint8_t g_key[16];
static uint8_t g_basis, g_value;  // starile din editor (PREPARE) / bazele de masurare (MEASURE)
static uint8_t g_cursor;
static Mode g_mode;
static uint8_t g_streak;
static char g_msg[24] = "";
// Rezultatul ultimei actiuni: R_STATES = starile din g_res_basis/value, R_BITMAP = pass/fail in g_res_pass
enum Result { R_NONE, R_STATES, R_BITMAP, R_FLAG };
static Result g_res;
static uint8_t g_res_basis, g_res_value, g_res_pass;

static bool bit_get(uint8_t bm, uint8_t i) { return (bm >> i) & 1; }

// Buton cu debounce: true o singura data, la apasare
struct Button {
	uint8_t pin;
	bool down, last_raw;
	uint32_t changed_ms;
	bool update() {
		bool raw = digitalRead(pin) == LOW;
		if (raw != last_raw) {
			last_raw = raw;
			changed_ms = millis();
		}
		if (raw != down && millis() - changed_ms > DEBOUNCE_MS) {
			down = raw;
			return down;
		}
		return false;
	}
};
static Button g_btn_basis = {PIN_BASIS}, g_btn_value = {PIN_VALUE}, g_btn_next = {PIN_NEXT},
              g_btn_enter = {PIN_ENTER};

static Mode read_mode() {
	if (!digitalRead(PIN_MODE_A)) return MEASURE;
	if (!digitalRead(PIN_MODE_B)) return VERIFY;
	return PREPARE;
}

static char state_char(uint8_t basis, uint8_t value, uint8_t i) {
	if (bit_get(basis, i)) return bit_get(value, i) ? '-' : '+';
	return bit_get(value, i) ? '1' : '0';
}

static void set_msg(const char *m) { snprintf(g_msg, sizeof(g_msg), "%s", m); }

// ---- Tag-ul pe cititor ----

// Taie campul RF ca orice tag sa revina in IDLE, apoi REQA + select. Nu depindem de HaltA: dupa o sesiune
// autentificata, clona RC522 (0x82) nu opreste tag-ul, care apoi nu mai raspunde nici la WUPA.
static bool tag_select() {
	rfid.PCD_AntennaOff();
	delay(2);
	rfid.PCD_AntennaOn();
	delay(5);  // tag-ul porneste
	return rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial();
}

static void tag_done() { rfid.PCD_StopCrypto1(); }

// 0, 1 sau 2+ tag-uri in camp. Anticoliziunea alege mereu acelasi tag, deci il oprim cu HaltA (inainte de
// orice auth, cand clona il respecta) si vedem daca mai raspunde altul la REQA.
static uint8_t tag_count() {
	if (!tag_select()) return 0;
	rfid.PICC_HaltA();
	return rfid.PICC_IsNewCardPresent() ? 2 : 1;
}

static bool tag_is_card() {
	return rfid.uid.size == g_ledger.card_uid_len && !memcmp(rfid.uid.uidByte, g_ledger.card_uid, rfid.uid.size);
}

static bool tag_auth() {
	MFRC522::MIFARE_Key key;
	memset(key.keyByte, 0xFF, sizeof(key.keyByte));
	MFRC522::StatusCode st = rfid.PCD_Authenticate(MFRC522::PICC_CMD_MF_AUTH_KEY_A, NOTE_TRAILER, &key, &rfid.uid);
#if BANK_TEST_SERIAL
	if (st != MFRC522::STATUS_OK) Serial.printf("auth: %s\n", MFRC522::GetStatusCodeName(st));
#endif
	return st == MFRC522::STATUS_OK;
}

// ---- Nota: nonce(12) | ct(7) | tag(16), AAD = UID ----

const uint8_t PT_LEN = 7, NONCE_LEN = 12, TAG_LEN = 16;

static NoteStatus note_read(Note *n) {
	if (!tag_auth()) return N_NO_AUTH;
	uint8_t raw[48];
	for (uint8_t b = 0; b < 3; b++) {
		byte buf[18], len = sizeof(buf);
		if (rfid.MIFARE_Read(NOTE_BLOCKS[b], buf, &len) != MFRC522::STATUS_OK) return N_IO;
		memcpy(raw + 16 * b, buf, 16);
	}
	uint8_t pt[PT_LEN];
	mbedtls_gcm_context gcm;
	mbedtls_gcm_init(&gcm);
	mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, g_key, 128);
	int rc = mbedtls_gcm_auth_decrypt(&gcm, PT_LEN, raw, NONCE_LEN, rfid.uid.uidByte, rfid.uid.size,
	                                  raw + NONCE_LEN + PT_LEN, TAG_LEN, raw + NONCE_LEN, pt);
	mbedtls_gcm_free(&gcm);
	if (rc != 0 || pt[0] != NOTE_MAGIC) return N_FAKE;
	memcpy(&n->serial, pt + 1, 4);
	n->basis = pt[5];
	n->value = pt[6];
	return N_OK;
}

static NoteStatus note_write(const Note &n) {
	if (!tag_auth()) return N_NO_AUTH;
	uint8_t pt[PT_LEN] = {NOTE_MAGIC};
	memcpy(pt + 1, &n.serial, 4);
	pt[5] = n.basis;
	pt[6] = n.value;
	uint8_t raw[48] = {0};
	esp_fill_random(raw, NONCE_LEN);
	mbedtls_gcm_context gcm;
	mbedtls_gcm_init(&gcm);
	mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, g_key, 128);
	mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, PT_LEN, raw, NONCE_LEN, rfid.uid.uidByte, rfid.uid.size,
	                          pt, raw + NONCE_LEN, TAG_LEN, raw + NONCE_LEN + PT_LEN);
	mbedtls_gcm_free(&gcm);
	for (uint8_t b = 0; b < 3; b++) {
		MFRC522::StatusCode ws = rfid.MIFARE_Write(NOTE_BLOCKS[b], raw + 16 * b, 16);
		if (ws != MFRC522::STATUS_OK) {
#if BANK_TEST_SERIAL
			Serial.printf("write bloc %u: %s\n", NOTE_BLOCKS[b], MFRC522::GetStatusCodeName(ws));
#endif
			return N_IO;
		}
	}
	// Citire inapoi: nota scrisa trebuie sa se decripteze identic
	Note back;
	NoteStatus st = note_read(&back);
	if (st != N_OK) return st;
	return back.serial == n.serial && back.basis == n.basis && back.value == n.value ? N_OK : N_IO;
}

static const char *note_error(NoteStatus st) {
	switch (st) {
	case N_NO_AUTH: return "Tag necunoscut";
	case N_IO: return "Citire esuata, tine-l";
	case N_FAKE: return "Nota FALSA";
	default: return "";
	}
}

// Clona RC522 rateaza des scrierile ("Error in communication" la ACK) chiar cu tag-ul nemiscat, iar
// auth/citirea pica la contact slab. Reluam cat timp tag-ul sta pe cititor; N_FAKE e un raspuns, nu se reia.
static bool tag_retry(NoteStatus st, uint8_t attempt) {
	if (st != N_NO_AUTH && st != N_IO) return false;
#if BANK_TEST_SERIAL
	Serial.printf("incercarea %u: %s\n", attempt, note_error(st));
#endif
	tag_done();
	if (tag_select()) return true;
	delay(50);
	return tag_select();
}

static NoteStatus note_read_retry(Note *n) {
	NoteStatus st = note_read(n);
	for (uint8_t t = 1; t < TAG_RETRIES && tag_retry(st, t); t++) st = note_read(n);
	return st;
}

static NoteStatus note_write_retry(const Note &n) {
	NoteStatus st = note_write(n);
	for (uint8_t t = 1; t < TAG_RETRIES && tag_retry(st, t); t++) st = note_write(n);
	return st;
}

// ---- Registrul (NVS) ----

static void ledger_load() {
	prefs.begin("bank", true);
	g_has_ledger = prefs.getBytes("ledger", &g_ledger, sizeof(g_ledger)) == sizeof(g_ledger);
	prefs.end();
}

static void ledger_save() {
	prefs.begin("bank", false);
	prefs.putBytes("ledger", &g_ledger, sizeof(g_ledger));
	prefs.end();
	g_has_ledger = true;
}

#if BANK_TEST_SERIAL
static void ledger_print() {
	Serial.printf("registru: echipa %s serie %08lx stari ", g_ledger.team, (unsigned long)g_ledger.serial);
	for (uint8_t i = 0; i < N_QUBITS; i++) Serial.print(state_char(g_ledger.basis, g_ledger.value, i));
	Serial.println();
}
#endif

// ---- Ecran ----

static void draw_header(const char *left) {
	oled.setFont(u8g2_font_6x10_tf);
	oled.drawStr(0, 9, left);
	if (g_has_ledger) {
		char t[12];
		snprintf(t, sizeof(t), "Echipa %s", g_ledger.team);
		oled.drawStr(128 - oled.getStrWidth(t), 9, t);
	}
	oled.drawHLine(0, 12, 128);
}

// 8 caractere mari pe un rand, cu cursor optional sub qubitul curent
static void draw_states(uint8_t y, const char *s, int8_t cursor) {
	oled.setFont(u8g2_font_9x15_tf);
	for (uint8_t i = 0; i < N_QUBITS; i++) {
		char c[2] = {s[i], 0};
		oled.drawStr(4 + 16 * i, y, c);
		if (i == cursor) oled.drawHLine(2 + 16 * i, y + 2, 12);
	}
}

static void draw() {
	oled.clearBuffer();
	static const char *names[] = {"MEASURE", "PREPARE", "VERIFY"};
	draw_header(names[g_mode]);
	char s[N_QUBITS + 1] = {0};

	if (g_res == R_FLAG) {
		oled.setFont(u8g2_font_6x10_tf);
		oled.drawStr(0, 28, "Bancnota acceptata!");
		char flag[breaq::FLAG_BUF_LEN];
		breaq::make_flag(STATION_SECRET, g_ledger.team, flag);
		oled.drawStr((128 - oled.getStrWidth(flag)) / 2, 46, flag);
		memset(flag, 0, sizeof(flag));
		oled.sendBuffer();
		return;
	}

	if (g_mode != VERIFY) {
		for (uint8_t i = 0; i < N_QUBITS; i++)
			s[i] = g_mode == MEASURE ? (bit_get(g_basis, i) ? 'X' : 'Z') : state_char(g_basis, g_value, i);
		draw_states(29, s, g_cursor);
	}
	if (g_res == R_STATES) {
		for (uint8_t i = 0; i < N_QUBITS; i++) s[i] = state_char(g_res_basis, g_res_value, i);
		draw_states(49, s, -1);
	} else if (g_res == R_BITMAP) {
		// Plin = pass, gol = fail
		for (uint8_t i = 0; i < N_QUBITS; i++) {
			if (bit_get(g_res_pass, i)) oled.drawBox(3 + 16 * i, 20, 12, 12);
			else oled.drawFrame(3 + 16 * i, 20, 12, 12);
		}
		oled.setFont(u8g2_font_6x10_tf);
		for (uint8_t i = 0; i < N_QUBITS; i++) {
			char c[2] = {char('1' + i), 0};
			oled.drawStr(6 + 16 * i, 43, c);
		}
	}
	oled.setFont(u8g2_font_6x10_tf);
	oled.drawStr(0, 63, g_msg);
	oled.sendBuffer();
}

// ---- Actiuni ----

static void do_measure() {
	Note n;
	NoteStatus st = note_read_retry(&n);
	if (st != N_OK) {
		set_msg(note_error(st));
		return;
	}
	// Baza corecta -> valoarea; baza gresita -> aleator. Nota ramane in starea masurata (colaps).
	uint8_t rnd = esp_random(), result = 0;
	for (uint8_t i = 0; i < N_QUBITS; i++) {
		bool same = bit_get(g_basis, i) == bit_get(n.basis, i);
		if (same ? bit_get(n.value, i) : bit_get(rnd, i)) result |= 1 << i;
	}
	Note collapsed = {n.serial, g_basis, result};
	st = note_write_retry(collapsed);
	g_res = R_STATES;
	g_res_basis = g_basis;
	g_res_value = result;
	set_msg(st == N_OK ? "Masurat: colapsata" : note_error(st));
}

static void do_prepare() {
	Note n = {g_ledger.serial, g_basis, g_value};
	NoteStatus st = note_write_retry(n);
	set_msg(st == N_OK ? "Scris pe tag" : note_error(st));
}

static void do_verify() {
	Note n;
	NoteStatus st = note_read_retry(&n);
	if (st == N_OK && n.serial != g_ledger.serial) {
		set_msg("Serie expirata");
		st = N_FAKE;
	} else if (st != N_OK) {
		set_msg(note_error(st));
	}
	if (st != N_OK) {
		g_streak = 0;
		g_res = R_NONE;
		return;
	}
	uint8_t rnd = esp_random(), pass = 0;
	for (uint8_t i = 0; i < N_QUBITS; i++) {
		bool ok = bit_get(n.basis, i) == bit_get(g_ledger.basis, i)
		              ? bit_get(n.value, i) == bit_get(g_ledger.value, i)
		              : bit_get(rnd, i);
		if (ok) pass |= 1 << i;
	}
	g_res = R_BITMAP;
	g_res_pass = pass;
	bool all = pass == (1 << N_QUBITS) - 1;
	if (tag_is_card()) {
		g_streak = 0;
		set_msg(all ? "Original: valabila" : "Original: alterata");
	} else if (all) {
		if (++g_streak >= STREAK_NEEDED) g_res = R_FLAG;
		char m[24];
		snprintf(m, sizeof(m), "Valabila %u/%u", g_streak, STREAK_NEEDED);
		set_msg(m);
	} else {
		g_streak = 0;
		set_msg("Respinsa");
	}
#if BANK_TEST_SERIAL
	Serial.printf("VERIFY %s pass %02x streak %u\n", tag_is_card() ? "card" : "tag", pass, g_streak);
#endif
}

// ---- Admin: bancnota noua pentru o echipa ----

static void admin_screen(const char *line1, const char *line2) {
	oled.clearBuffer();
	draw_header("ADMIN");
	oled.drawStr(0, 30, line1);
	oled.drawStr(0, 46, line2);
	oled.sendBuffer();
}

static void admin_mint() {
	// Entropie: RNG-ul hardware (cu sursa SAR ADC pornita in setup) + momentele apasarilor, trecute prin SHA-256
	breaq::Sha256 pool;
	breaq::sha256_init(&pool);
	char team[3] = "00";
	for (uint8_t digit = 0; digit < 2;) {
		char l[24];
		snprintf(l, sizeof(l), "ID echipa: %c%c", team[0], digit ? team[1] : '_');
		admin_screen(l, "NEXT +1   ENTER ok");
		bool next = false, enter = false;
		while (!next && !enter) {
			next = g_btn_next.update();
			enter = g_btn_enter.update();
			delay(5);
		}
		uint32_t t = micros();
		breaq::sha256_update(&pool, (const uint8_t *)&t, sizeof(t));
		if (next) team[digit] = team[digit] == '9' ? '0' : team[digit] + 1;
		else if (digit == 1 && !strcmp(team, "00")) continue;
		else digit++;
	}

	Ledger L = {};
	memcpy(L.team, team, 3);
	// Re-hash pana cand bazele sunt amestecate (MIN_PER_BASIS in fiecare)
	uint8_t h[32];
	do {
		uint8_t hw[32];
		esp_fill_random(hw, sizeof(hw));
		breaq::sha256_update(&pool, hw, sizeof(hw));
		breaq::Sha256 snap = pool;
		breaq::sha256_final(&snap, h);
		memcpy(&L.serial, h, 4);
		L.basis = h[4];
		L.value = h[5];
	} while (__builtin_popcount(L.basis) < MIN_PER_BASIS || __builtin_popcount(L.basis) > N_QUBITS - MIN_PER_BASIS);
	memset(h, 0, sizeof(h));

	// Scrierea pe card se reia pana reuseste (cardul luat prea repede, tag gresit); registrul vechi ramane
	// valabil pana atunci, deci o oprire aici nu strica nimic.
	char l[24];
	snprintf(l, sizeof(l), "Echipa %s", team);
	Note n = {L.serial, L.basis, L.value};
	for (;;) {
		admin_screen(l, "Pune cardul original");
		while (!tag_select()) delay(20);
		// Prima detectie vine la marginea campului; asteptam sa se aseze, apoi reincercam cat sta pe cititor
		admin_screen(l, "Tine cardul nemiscat");
		delay(500);
		uint8_t tags = tag_count();
#if BANK_TEST_SERIAL
		Serial.printf("mint: %u tag-uri in camp\n", tags);
#endif
		if (tags == 0) continue;
		if (tags > 1) {
			// Altfel brelocul lasat pe cititor ar deveni "cardul original" al echipei
			admin_screen("Doua tag-uri!", "Lasa doar cardul");
			delay(1500);
			continue;
		}
		NoteStatus st = tag_select() ? note_write_retry(n) : N_NO_AUTH;
		L.card_uid_len = rfid.uid.size;
		memcpy(L.card_uid, rfid.uid.uidByte, rfid.uid.size);
		tag_done();
		if (st == N_OK) break;
#if BANK_TEST_SERIAL
		Serial.printf("mint esuat: %s (%d)\n", note_error(st), st);
#endif
		admin_screen("Scriere esuata:", note_error(st));
		delay(1500);
		admin_screen("Ia cardul si pune-l", "din nou, nemiscat");
		while (tag_select()) delay(20);
	}
	g_ledger = L;
	ledger_save();
	g_streak = 0;
#if BANK_TEST_SERIAL
	ledger_print();
#endif
	admin_screen(l, "Bancnota emisa");
	delay(1500);
}

void setup() {
	// Fara Wi-Fi/BT, esp_random() nu e adevarat aleator; SAR ADC-ul ramane sursa de entropie (banca nu
	// foloseste ADC, Wi-Fi sau I2S, deci poate sta pornit tot timpul). Conteaza la mint si la 50/50 din VERIFY.
	bootloader_random_enable();
#if BANK_TEST_SERIAL
	Serial.begin(115200);
#endif
	const uint8_t inputs[] = {PIN_MODE_A, PIN_MODE_B, PIN_BASIS, PIN_VALUE, PIN_NEXT, PIN_ENTER};
	for (uint8_t p : inputs) pinMode(p, INPUT_PULLUP);
	oled.begin();
	SPI.begin(PIN_RC522_SCK, PIN_RC522_MISO, PIN_RC522_MOSI, PIN_RC522_SS);
	rfid.PCD_Init();  // castig implicit 33 dB: RxGain_max satura la contact si strica ACK-ul de la scriere

	uint8_t k[32];
	const char *label = "bank-note";
	breaq::hmac_sha256((const uint8_t *)STATION_SECRET, strlen(STATION_SECRET), (const uint8_t *)label,
	                   strlen(label), k);
	memcpy(g_key, k, sizeof(g_key));
	memset(k, 0, sizeof(k));

	ledger_load();
	delay(50);
	if (!digitalRead(PIN_BASIS) && !digitalRead(PIN_VALUE)) {
		admin_screen("Mod admin", "elibereaza butoanele");
		while (!digitalRead(PIN_BASIS) || !digitalRead(PIN_VALUE)) delay(10);
		delay(DEBOUNCE_MS * 2);
		admin_mint();
	}
#if BANK_TEST_SERIAL
	if (g_has_ledger) ledger_print();
#endif
	g_mode = read_mode();
}

void loop() {
	bool b = g_btn_basis.update(), v = g_btn_value.update(), nx = g_btn_next.update(), en = g_btn_enter.update();

	if (!g_has_ledger) {
		oled.clearBuffer();
		draw_header("Quantum Bank");
		oled.drawStr(0, 30, "Nicio bancnota.");
		oled.drawStr(0, 46, "Admin: BAZA+VALOARE");
		oled.drawStr(0, 58, "tinute la pornire");
		oled.sendBuffer();
		delay(50);
		return;
	}

	Mode m = read_mode();
	if (m != g_mode) {
		g_mode = m;
		g_res = R_NONE;
		set_msg("");
	}

	if (g_mode != VERIFY) {
		if (b) g_basis ^= 1 << g_cursor;
		if (v && g_mode == PREPARE) g_value ^= 1 << g_cursor;
		if (nx) g_cursor = (g_cursor + 1) % N_QUBITS;
		if (b || v || nx) set_msg("");
	}

	// Tag prezent = a raspuns acum; absent abia dupa TAG_MISSES ratari la rand (contactul RF e instabil).
	// VERIFY merge si la simpla apropiere a tag-ului; MEASURE / PREPARE scriu doar la ENTER.
	static uint8_t misses = TAG_MISSES, last_uid[10];
	bool here = tag_select();
	for (uint8_t i = 0; en && !here && i < 3; i++) here = tag_select();  // ENTER nu se pierde pe o ratare
	bool fresh = here && (misses >= TAG_MISSES || memcmp(last_uid, rfid.uid.uidByte, rfid.uid.size));
	if (here) {
#if BANK_TEST_SERIAL
		if (fresh) Serial.println("tag nou pe cititor");
		if (en) Serial.println("ENTER");
#endif
		misses = 0;
		memcpy(last_uid, rfid.uid.uidByte, rfid.uid.size);
		if (en || (fresh && g_mode == VERIFY)) {
			if (g_mode == MEASURE) do_measure();
			else if (g_mode == PREPARE) do_prepare();
			else do_verify();
		}
		tag_done();
	} else {
		if (misses < TAG_MISSES) misses++;
		if (en) {
			set_msg("Apropie tag-ul");
			if (g_res == R_FLAG) g_res = R_NONE;
		}
	}

	draw();
	delay(20);
}
