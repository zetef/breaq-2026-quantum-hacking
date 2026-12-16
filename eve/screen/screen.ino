// Eve's Dilemma - ecranul lui Eve (Plusivo ESP32 + TFT 2.8" ILI9341 cu touch XPT2046).
// Singura interfata a lui Eve: ID-ul echipei, controalele, banda live si flag-ul. Vorbeste cu Eve pe UART2
// (protocolul e in eve/eve/eve.ino) si nu foloseste ESP-NOW: flag-ul nu are voie pe canalul public.
#include <Adafruit_ILI9341.h>
#include <SPI.h>
#include <XPT2046_Touchscreen.h>

// Bitmap de pulsuri, ca in libraries/BreaqEve/src/bb84.h (ecranul nu foloseste biblioteca lui Eve)
namespace eve {
inline bool bm_get(const uint8_t *bm, uint16_t i) { return (bm[i >> 3] >> (i & 7)) & 1; }
inline uint16_t bm_count(const uint8_t *bm) {
	uint16_t n = 0;
	for (uint8_t i = 0; i < 64; i++) n += __builtin_popcount(bm[i]);
	return n;
}
}  // namespace eve

// Pinii Plusivo (docs/wiring.md). Ecranul si touch-ul impart SCK 14 si MOSI 27; MISO 35
// e doar al touch-ului (SDO-ul ecranului ramane nelegat: unele ILI9341 nu elibereaza MISO si strica touch-ul).
const uint8_t PIN_SPI_SCK = 14, PIN_SPI_MOSI = 27, PIN_SPI_MISO = 35;
const uint8_t PIN_TFT_CS = 26, PIN_TFT_DC = 33, PIN_TFT_RST = 25;
const uint8_t PIN_TOUCH_CS = 32, PIN_TOUCH_IRQ = 34;
const uint8_t PIN_EVE_RX = 22, PIN_EVE_TX = 23;  // RX <- Eve GPIO2, TX -> Eve GPIO3

// Calibrare touch: valorile brute de la colturi (se vad pe serialul USB la fiecare apasare)
// (masurat: x ~340 stanga -> ~3680 dreapta, y ~500 sus -> ~3600 jos, plus marja pentru margini)
const int TS_X0 = 250, TS_X1 = 3770, TS_Y0 = 410, TS_Y1 = 3690;
const uint32_t RESEND_MS = 3000;  // ID-ul si modul se retrimit periodic, ca Eve sa le aiba si dupa un reset

const uint16_t C_BG = 0x18E3, C_FG = ILI9341_WHITE, C_DIM = 0x8410, C_ACCENT = 0x4AD2, C_HOT = 0xFC60,
               C_OK = 0x07E0, C_BAD = 0xF800;

static Adafruit_ILI9341 tft(PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST);
static XPT2046_Touchscreen ts(PIN_TOUCH_CS, PIN_TOUCH_IRQ);
static HardwareSerial &Eve = Serial2;

enum Page { KEYPAD, MAIN };
static Page g_page = KEYPAD;
static char g_entry[3], g_team[3];
// Valorile trebuie sa fie aceleasi cu EVE_DUR_MS / EVE_PERIOD_MS din libraries/BreaqEve/src/bb84.h
static const uint16_t DURS[] = {0, 10, 30, 100, 200, 500, 1000};
static const uint16_t PERS[] = {500, 1000, 3000, 6000};
const uint8_t N_DURS = sizeof(DURS) / sizeof(DURS[0]), N_PERS = sizeof(PERS) / sizeof(PERS[0]);
const uint8_t DUR_I_DEFAULT = 0, PER_I_DEFAULT = 2;  // 0 ms, 3 s

// Dorite (de pe ecran), confirmate de Eve (-1 = necunoscut) si folosite de blocul in curs (din linia B)
static bool g_relay = true;
static uint8_t g_dur_i = DUR_I_DEFAULT, g_per_i = PER_I_DEFAULT;
static int8_t g_relay_ack = -1, g_relay_cur = -1;
static int32_t g_dur_ack = -1, g_per_ack = -1, g_dur_cur = -1, g_per_cur = -1;
static uint32_t g_eve_ms, g_resend_ms;
static bool g_eve_ok;

// Banda live: 512 pulsuri, prinse de Eve / detectate de Bob, si faza blocului
const uint16_t N_PULSES = 512;
static uint8_t g_eve_bm[N_PULSES / 8], g_bob_bm[N_PULSES / 8];
static uint8_t g_cell[N_PULSES];  // culoarea desenata (indice in CELL_COLORS), ca sa redesenam doar ce s-a schimbat
static char g_phase;              // 0 = niciun bloc, 't' transmisie, 's' sifting, 'q' esantion + verdict
static bool g_band_valid;         // a venit un B pentru blocul curent

const uint8_t LOG_LINES = 4;
static char g_log[LOG_LINES][54];
static char g_flag[33];
static char g_cipher[2 * 32 + 1];  // cifru interceptat fara cheie, hex

struct Box {
	int16_t x, y, w, h;
	bool hit(int16_t px, int16_t py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

static void button(const Box &b, const char *label, uint16_t fill, uint16_t fg, uint8_t size) {
	tft.fillRoundRect(b.x, b.y, b.w, b.h, 6, fill);
	tft.setTextSize(size);
	tft.setTextColor(fg);
	int16_t tw = strlen(label) * 6 * size, th = 8 * size;
	tft.setCursor(b.x + (b.w - tw) / 2, b.y + (b.h - th) / 2);
	tft.print(label);
}

static void draw_main();

// Feedback la apasare: tasta clipeste scurt in culoarea de accent
static void flash(const Box &b, const char *label, uint16_t fill, uint8_t size) {
	button(b, label, C_HOT, ILI9341_BLACK, size);
	delay(90);
	button(b, label, fill, C_FG, size);
}

// ---- Tastatura pentru ID ----

static const char *KEYS[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "C", "0", "OK"};
static Box key_box(uint8_t i) { return {(int16_t)(40 + (i % 3) * 82), (int16_t)(62 + (i / 3) * 44), 76, 40}; }

static void draw_entry() {
	tft.fillRect(230, 8, 90, 40, C_BG);  // eticheta din stanga se termina la x=214
	tft.setTextSize(4);
	tft.setTextColor(C_HOT);
	tft.setCursor(244, 12);
	tft.print(g_entry[0] ? g_entry[0] : '_');
	tft.print(g_entry[1] ? g_entry[1] : '_');
}

static uint16_t key_fill(uint8_t i) { return i == 11 ? C_ACCENT : 0x31A6; }

static void draw_keypad() {
	tft.fillScreen(C_BG);
	tft.setTextSize(2);
	tft.setTextColor(C_FG);
	tft.setCursor(10, 22);
	tft.print("ID echipa (01-99)");
	draw_entry();
	for (uint8_t i = 0; i < 12; i++) button(key_box(i), KEYS[i], key_fill(i), C_FG, 2);
}

static void keypad_touch(int16_t x, int16_t y) {
	for (uint8_t i = 0; i < 12; i++) {
		if (!key_box(i).hit(x, y)) continue;
		flash(key_box(i), KEYS[i], key_fill(i), 2);
		size_t n = strlen(g_entry);
		if (i == 9) {
			memset(g_entry, 0, sizeof(g_entry));
		} else if (i == 11) {
			if (n != 2 || strcmp(g_entry, "00") == 0) return;
			if (strcmp(g_team, g_entry) != 0) {
				memcpy(g_team, g_entry, 3);
				memset(g_log, 0, sizeof(g_log));
				g_flag[0] = g_cipher[0] = 0;
				g_relay = true;  // echipa noua incepe de la zero, nu cu atacul echipei dinainte
				g_dur_i = DUR_I_DEFAULT;
				g_per_i = PER_I_DEFAULT;
				g_resend_ms = 0;
			}
			g_page = MAIN;
			draw_main();
			return;
		} else if (n < 2) {
			g_entry[n] = KEYS[i][0];
			g_entry[n + 1] = 0;
		}
		draw_entry();
		return;
	}
}

// ---- Pagina principala ----
//   0-31 antet | 34-79 controale | 82 mesaj | 92-131 banda | 136 linia live | 150-194 log | 198-239 FLAG

static const Box B_CHANGE = {222, 4, 94, 26}, B_RELAY = {4, 34, 100, 46}, B_DUR = {108, 34, 102, 46},
                 B_PER = {214, 34, 102, 46};
const uint16_t C_BTN = 0x31A6, C_EVE = 0x3C1F, C_MISS = 0x4208;
static const uint16_t CELL_COLORS[] = {C_BG, C_MISS, C_EVE, C_OK};  // neatins, ratat de Eve, prins de Eve, Bob
const int16_t BAND_Y = 92, LIVE_Y = 136, LOG_Y = 150, FLAG_Y = 198;

static void draw_header() {
	tft.fillRect(0, 0, 220, 32, C_BG);
	tft.setTextSize(2);
	tft.setTextColor(C_FG);
	tft.setCursor(8, 10);
	tft.printf("Echipa %s", g_team);
	tft.fillCircle(170, 17, 6, g_eve_ok ? C_OK : C_BAD);
	tft.setTextSize(1);
	tft.setCursor(180, 14);
	tft.print("Eve");
}

static void draw_control(const Box &b, const char *name, const char *value, bool lit, bool steps) {
	tft.fillRoundRect(b.x, b.y, b.w, b.h, 6, lit ? C_ACCENT : C_BTN);
	tft.setTextSize(1);
	tft.setTextColor(C_FG);
	tft.setCursor(b.x + (b.w - (int16_t)strlen(name) * 6) / 2, b.y + 6);
	tft.print(name);
	tft.setTextSize(2);
	tft.setTextColor(lit ? C_FG : C_DIM);
	tft.setCursor(b.x + (b.w - (int16_t)strlen(value) * 12) / 2, b.y + 22);
	tft.print(value);
	if (!steps) return;
	tft.setTextColor(C_FG);
	tft.setCursor(b.x + 6, b.y + 22);
	tft.print('-');
	tft.setCursor(b.x + b.w - 16, b.y + 22);
	tft.print('+');
}

static void fmt_period(char *out, size_t cap, uint16_t ms) {
	if (ms % 1000) snprintf(out, cap, "%u.%u", ms / 1000, ms % 1000 / 100);
	else snprintf(out, cap, "%u", ms / 1000);
}

static void draw_modes() {
	char dur[8], per[8];
	snprintf(dur, sizeof(dur), "%u", DURS[g_dur_i]);
	fmt_period(per, sizeof(per), PERS[g_per_i]);
	draw_control(B_RELAY, "RETRIMITE", g_relay ? "DA" : "NU", g_relay, false);
	draw_control(B_DUR, "LUMINA (ms)", dur, DURS[g_dur_i] > 0, true);
	draw_control(B_PER, "PAUZA (s)", per, DURS[g_dur_i] > 0, true);
	// Eve schimba setarile doar la inceputul unui bloc, deci mesajul ramane pana cand un bloc porneste cu ele
	bool acked = g_relay_ack == g_relay && g_dur_ack == DURS[g_dur_i] && g_per_ack == PERS[g_per_i];
	bool applied = g_relay_cur < 0 ||
	               (g_relay_cur == g_relay && g_dur_cur == DURS[g_dur_i] && g_per_cur == PERS[g_per_i]);
	tft.fillRect(4, 82, 312, 8, C_BG);
	if (!acked || !applied) {
		tft.setTextSize(1);
		tft.setTextColor(C_DIM);
		tft.setCursor(4, 82);
		tft.print("(se aplica de la blocul urmator)");
	}
}

static uint8_t cell_color(uint16_t i, uint16_t last) {
	if (eve::bm_get(g_bob_bm, i)) return 3;
	if (eve::bm_get(g_eve_bm, i)) return 2;
	return i <= last ? 1 : 0;
}

// Ultimul puls vazut de cineva; pulsurile de dupa el inca n-au fost trimise
static int16_t last_pulse() {
	for (int16_t i = N_PULSES - 1; i >= 0; i--)
		if (eve::bm_get(g_eve_bm, i) || eve::bm_get(g_bob_bm, i)) return i;
	return -1;
}

static void draw_band(bool force) {
	int16_t last = last_pulse();
	for (uint16_t i = 0; i < N_PULSES; i++) {
		uint8_t c = last < 0 ? 0 : cell_color(i, last);
		if (!force && c == g_cell[i]) continue;
		g_cell[i] = c;
		tft.fillRect((i % 64) * 5, BAND_Y + (i / 64) * 5, 4, 4, c ? CELL_COLORS[c] : 0x2124);
	}
}

static void draw_live() {
	static const char *const PHASES[] = {"Astept un bloc de la Alice", "Transmisie cuantica", "Sifting public",
	                                     "Esantion QBER + verdict"};
	uint8_t ph = g_phase == 't' ? 1 : g_phase == 's' ? 2 : g_phase == 'q' ? 3 : 0;
	uint16_t ne = eve::bm_count(g_eve_bm), nb = eve::bm_count(g_bob_bm);
	tft.fillRect(0, LIVE_Y, 320, 10, C_BG);
	tft.setTextSize(1);
	tft.setCursor(4, LIVE_Y);
	tft.setTextColor(C_FG);
	tft.print(PHASES[ph]);
	if (!ph) return;
	tft.print(": ");
	tft.setTextColor(C_EVE);
	tft.printf("Eve %u", ne);
	tft.setTextColor(C_FG);
	tft.print(", ");
	tft.setTextColor(C_OK);
	tft.printf("Bob %u", nb);
	tft.setTextColor(C_DIM);
	if (ne) tft.printf(" (%u%% din Eve)", (unsigned)(100UL * nb / ne));
}

static void draw_log() {
	tft.fillRect(0, LOG_Y, 320, LOG_LINES * 12, C_BG);
	tft.setTextSize(1);
	for (uint8_t i = 0; i < LOG_LINES; i++) {
		const char *l = g_log[i];
		tft.setTextColor(strstr(l, " OK") ? C_OK : strstr(l, "ABORT") ? C_BAD : C_FG);
		tft.setCursor(4, LOG_Y + 2 + i * 12);
		tft.print(l);
	}
}

static void draw_flag() {
	tft.fillRect(0, FLAG_Y, 320, 240 - FLAG_Y, C_BG);
	tft.drawRoundRect(2, FLAG_Y, 316, 240 - FLAG_Y - 1, 6, g_flag[0] ? C_HOT : C_DIM);
	tft.setTextSize(1);
	tft.setTextColor(C_DIM);
	tft.setCursor(10, FLAG_Y + 4);
	if (g_flag[0]) {
		tft.print("FLAG");
		tft.setTextSize(2);
		tft.setTextColor(C_HOT);
		tft.setCursor(10, FLAG_Y + 18);
		tft.print(g_flag);
	} else if (g_cipher[0]) {
		tft.print("CIFRU INTERCEPTAT - Eve nu are cheia");
		tft.setTextColor(C_FG);
		for (uint8_t i = 0; i * 48 < strlen(g_cipher); i++) {  // 48 de caractere hex pe rand
			tft.setCursor(10, FLAG_Y + 16 + i * 11);
			tft.printf("%.48s", g_cipher + i * 48);
		}
	} else {
		tft.print("FLAG");
		tft.setTextSize(2);
		tft.setCursor(10, FLAG_Y + 18);
		tft.print("-");
	}
}

static void draw_main() {
	tft.fillScreen(C_BG);
	draw_header();
	button(B_CHANGE, "SCHIMBA", C_BTN, C_FG, 2);
	draw_modes();
	draw_band(true);
	draw_live();
	draw_log();
	draw_flag();
}

static void reset_band() {
	memset(g_eve_bm, 0, sizeof(g_eve_bm));
	memset(g_bob_bm, 0, sizeof(g_bob_bm));
	g_phase = 0;
	g_band_valid = false;
}

// Jumatatea stanga a unei casete cu pas scade valoarea, cea dreapta o creste
static bool step(const Box &b, int16_t x, uint8_t &i, uint8_t n) {
	if (x < b.x + b.w / 2) {
		if (i == 0) return false;
		i--;
	} else {
		if (i + 1 >= n) return false;
		i++;
	}
	return true;
}

static void main_touch(int16_t x, int16_t y) {
	bool changed = false;
	if (B_CHANGE.hit(x, y)) {
		flash(B_CHANGE, "SCHIMBA", C_BTN, 2);
		memset(g_entry, 0, sizeof(g_entry));
		g_page = KEYPAD;
		draw_keypad();
		return;
	} else if (B_RELAY.hit(x, y)) {
		g_relay = !g_relay;
		changed = true;
	} else if (B_DUR.hit(x, y)) {
		changed = step(B_DUR, x, g_dur_i, N_DURS);
	} else if (B_PER.hit(x, y)) {
		changed = step(B_PER, x, g_per_i, N_PERS);
	}
	if (!changed) return;
	g_resend_ms = 0;
	draw_modes();
}

static void add_log(const char *line) {
	memmove(g_log[0], g_log[1], sizeof(g_log[0]) * (LOG_LINES - 1));
	strlcpy(g_log[LOG_LINES - 1], line, sizeof(g_log[0]));
	if (g_page == MAIN) draw_log();
}

// ---- Mesajele de la Eve ----

static bool parse_bitmap(const char *hex, uint8_t *bm) {
	if (strlen(hex) != 2 * sizeof(g_eve_bm)) return false;  // linie trunchiata: ignorata
	for (uint8_t i = 0; i < sizeof(g_eve_bm); i++) {
		char b[3] = {hex[2 * i], hex[2 * i + 1], 0};
		if (!isxdigit(b[0]) || !isxdigit(b[1])) return false;
		bm[i] = strtoul(b, nullptr, 16);
	}
	return true;
}

static void on_line(const char *l) {
	g_eve_ms = millis();
	unsigned block, captured, relayed, detected, errors, sample, ok, r, d, p;
	char line[54];
	uint8_t bm[sizeof(g_eve_bm)];
	if (l[0] == 'R' && (l[1] == '0' || l[1] == '1') && !l[2]) {
		g_relay_ack = l[1] - '0';
		if (g_page == MAIN) draw_modes();
	} else if ((l[0] == 'D' || l[0] == 'P') && isdigit(l[1])) {
		(l[0] == 'D' ? g_dur_ack : g_per_ack) = atol(l + 1);
		if (g_page == MAIN) draw_modes();
	} else if (sscanf(l, "B%u %u %u %u", &block, &r, &d, &p) == 4) {
		snprintf(line, sizeof(line), "Bloc %u: retrimite %s, lumina %u ms la %u.%u s", block, r ? "DA" : "NU", d,
		         p / 1000, p % 1000 / 100);
		add_log(line);
		g_relay_cur = r;
		g_dur_cur = d;
		g_per_cur = p;
		reset_band();
		g_band_valid = true;
		if (g_page == MAIN) {
			draw_modes();
			draw_band(false);
			draw_live();
		}
	} else if (l[0] == 'S' && l[1] && !l[2]) {
		g_phase = l[1];
		if (g_page == MAIN) draw_live();
	} else if ((l[0] == 'E' || l[0] == 'O') && g_band_valid && parse_bitmap(l + 1, bm)) {
		memcpy(l[0] == 'E' ? g_eve_bm : g_bob_bm, bm, sizeof(bm));
		if (g_page == MAIN) {
			draw_band(false);
			draw_live();
		}
	} else if (sscanf(l, "V%u %u %u %u %u %u %u", &block, &captured, &relayed, &detected, &errors, &sample, &ok) == 7) {
		// max 52 de caractere pe rand (320 px / 6, fara margini); textul nu se rupe pe randul urmator
		snprintf(line, sizeof(line), "Bloc %u: Eve %u, Bob %u, QBER %.1f%% (%u/%u) %s", block, captured,
		         detected, sample ? 100.0 * errors / sample : 0.0, errors, sample, ok ? "OK" : "ABORT");
		add_log(line);
	} else if ((l[0] == 'F' || l[0] == 'X') && strlen(l) > 4 && l[3] == ' ') {
		if (strncmp(l + 1, g_team, 2) != 0) return;  // de la echipa dinainte
		if (l[0] == 'F') strlcpy(g_flag, l + 4, sizeof(g_flag));
		else if (!g_flag[0]) strlcpy(g_cipher, l + 4, sizeof(g_cipher));
		if (g_page == MAIN) draw_flag();
	}
}

static void read_eve() {
	static char buf[160];  // E/O: 1 + 128 hex
	static size_t n;
	while (Eve.available()) {
		char ch = Eve.read();
		if (ch == '\n' || ch == '\r') {
			buf[n] = 0;
			if (n) on_line(buf);
			n = 0;
		} else if (n + 1 < sizeof(buf)) {
			buf[n++] = ch;
		}
	}
}

void setup() {
	Serial.begin(115200);
	Eve.setRxBufferSize(1024);  // redesenarea benzii dureaza; liniile E/O au 130 de octeti
	Eve.begin(115200, SERIAL_8N1, PIN_EVE_RX, PIN_EVE_TX);
	SPI.begin(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);  // tft/ts.begin() gasesc SPI-ul pornit si nu-l reiau
	tft.begin();
	tft.setRotation(1);
	tft.setTextWrap(false);  // un rand prea lung se taie la margine, nu se scrie peste urmatorul
	ts.begin();
	ts.setRotation(1);
	draw_keypad();
	Serial.println("[ecran] pornit");
}

void loop() {
	read_eve();

	bool eve_ok = g_eve_ms && millis() - g_eve_ms < 2 * RESEND_MS + 500;
	if (eve_ok != g_eve_ok) {
		g_eve_ok = eve_ok;
		if (!eve_ok) {
			g_relay_ack = g_relay_cur = -1;
			g_dur_ack = g_per_ack = g_dur_cur = g_per_cur = -1;
		}
		if (g_page == MAIN) {
			draw_header();
			draw_modes();
		}
	}

	if (g_team[0] && (!g_resend_ms || millis() - g_resend_ms > RESEND_MS)) {
		g_resend_ms = millis();
		Eve.printf("T%s\nR%d\nD%u\nP%u\n", g_team, g_relay, DURS[g_dur_i], PERS[g_per_i]);
	}

	static bool was_touched;
	bool touched = ts.touched();
	if (touched && !was_touched) {
		TS_Point p = ts.getPoint();
		int16_t x = constrain(map(p.x, TS_X0, TS_X1, 0, 320), 0, 319);
		int16_t y = constrain(map(p.y, TS_Y0, TS_Y1, 0, 240), 0, 239);
		Serial.printf("[ecran] touch brut %d,%d -> %d,%d\n", p.x, p.y, x, y);
		if (g_page == KEYPAD) keypad_touch(x, y);
		else main_touch(x, y);
	}
	was_touched = touched;
	delay(10);
}
