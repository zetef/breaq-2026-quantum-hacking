// Photon Splitter (Arduino UNO R3): side channel PNS pe matrice WS2812 8x8 (docs/breaq-spec.md, Statia 1).
// Pulsurile albe nu poarta informatie; cele colorate scapa bitul de pe pozitia lor (rosu = 0, verde = 1).
// Pozitiile 0-47 = cele 12 caractere hex din BREAQ{...}, MSB first. Flag-ul nu apare pe serial.
#include <Adafruit_NeoPixel.h>
#include <BreaqCommon.h>
#include <LiquidCrystal.h>

#include "secrets.h"

// Test: fiecare puls colorat apare pe serial (pozitie, bit). 0 la eveniment.
#define PHOTON_TEST_SERIAL 0

const uint8_t PIN_MATRIX = 6;
const uint8_t PIN_NEXT = 7;
const uint8_t PIN_SLOW = 8;
const uint8_t NUM_PIXELS = 64;
// 64 LED-uri pe alb plin trag ~3.8 A; tinem luminozitatea mica si 1-8 pixeli aprinsi
const uint8_t BRIGHTNESS = 20;
// true daca randurile impare ale matricei merg de la dreapta la stanga (cablaj in zigzag)
const bool SERPENTINE = false;

const uint8_t N_BITS = 4 * breaq::FLAG_HEX_LEN;  // 48
const uint8_t COLORED_PER_ROUND = 15;            // ~30% din 48
const uint16_t LIT_MS = 150, GAP_MS = 50;        // 5 cadre/s
const uint16_t SLOW_LIT_MS = 900, SLOW_GAP_MS = 100;
const uint16_t MARK_MS = 400, ROUND_PAUSE_MS = 1500;
const uint16_t COMBO_MS = 2000, DEBOUNCE_MS = 30;

Adafruit_NeoPixel matrix(NUM_PIXELS, PIN_MATRIX, NEO_GRB + NEO_KHZ800);
LiquidCrystal lcd(A0, A1, A2, A3, A4, A5);

enum State { ENTER_ID, MARK, PULSE, GAP, PAUSE };
static State g_state = ENTER_ID;
static uint32_t g_since;
static char g_team[3] = "00";
static uint8_t g_digit;  // cifra editata la ENTER_ID
static uint8_t g_bits[N_BITS / 8];
static uint8_t g_order[N_BITS];  // permutare: bitii colorati se iau pe rand de aici
static uint8_t g_order_pos = N_BITS;
static uint8_t g_colored[N_BITS / 8];
static uint8_t g_pulse;
static uint16_t g_round;
static bool g_slow;

static bool bit_get(const uint8_t *bm, uint8_t i) { return (bm[i >> 3] >> (i & 7)) & 1; }
static void bit_set(uint8_t *bm, uint8_t i) { bm[i >> 3] |= 1 << (i & 7); }

// Pozitia logica (rand cu rand, de la stanga sus) -> indexul LED-ului in lant
static uint8_t led(uint8_t pos) {
	uint8_t row = pos / 8, col = pos % 8;
	return SERPENTINE && (row & 1) ? row * 8 + 7 - col : pos;
}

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
static Button g_next = {PIN_NEXT}, g_slow_btn = {PIN_SLOW};

static void show_one(uint8_t pos, uint32_t color) {
	matrix.clear();
	if (color) matrix.setPixelColor(led(pos), color);
	matrix.show();
}

static void lcd_id() {
	lcd.clear();
	lcd.print(F("ID echipa: "));
	lcd.print(g_team[0]);
	lcd.print(g_digit ? g_team[1] : '_');
	lcd.setCursor(0, 1);
	lcd.print(F("NEXT +1  SLOW ok"));
	lcd.setCursor(11 + g_digit, 0);
	lcd.cursor();
}

static void lcd_game() {
	lcd.noCursor();
	lcd.clear();
	lcd.print(F("Echipa "));
	lcd.print(g_team);
	lcd.setCursor(0, 1);
	lcd.print(F("Runda "));
	lcd.print(g_round);
	if (g_slow) lcd.print(F("  SLOW"));
}

static void enter_id() {
	g_state = ENTER_ID;
	g_digit = 0;
	strcpy(g_team, "00");
	matrix.clear();
	matrix.show();
	lcd_id();
}

static void start_team() {
	char flag[breaq::FLAG_BUF_LEN];
	breaq::make_flag(STATION_SECRET, g_team, flag);
	memset(g_bits, 0, sizeof(g_bits));
	for (uint8_t k = 0; k < breaq::FLAG_HEX_LEN; k++) {
		char c = flag[6 + k];
		uint8_t v = c <= '9' ? c - '0' : c - 'a' + 10;
		for (uint8_t b = 0; b < 4; b++)
			if (v & (8 >> b)) bit_set(g_bits, 4 * k + b);
	}
	memset(flag, 0, sizeof(flag));
	randomSeed(micros());  // momentul apasarii e destul de aleator
	g_order_pos = N_BITS;
	g_round = 0;
	g_slow = false;
}

// Urmatorii COLORED_PER_ROUND biti din permutare; la capat, permutare noua (Fisher-Yates)
static void pick_colored() {
	memset(g_colored, 0, sizeof(g_colored));
	for (uint8_t n = 0; n < COLORED_PER_ROUND; n++) {
		if (g_order_pos >= N_BITS) {
			for (uint8_t i = 0; i < N_BITS; i++) g_order[i] = i;
			for (uint8_t i = N_BITS - 1; i > 0; i--) {
				uint8_t j = random(i + 1), t = g_order[i];
				g_order[i] = g_order[j];
				g_order[j] = t;
			}
			g_order_pos = 0;
		}
		bit_set(g_colored, g_order[g_order_pos++]);
	}
}

static void start_round() {
	g_round++;
	pick_colored();
#if PHOTON_TEST_SERIAL
	Serial.print(F("runda "));
	Serial.println(g_round);
#endif
	g_pulse = 0;
	lcd_game();
	// Marcaj de inceput de runda pentru video: randul 7 (pozitiile 56-63, nefolosite de flag) albastru
	matrix.clear();
	for (uint8_t pos = 56; pos < 64; pos++) matrix.setPixelColor(led(pos), matrix.Color(0, 0, 255));
	matrix.show();
	g_state = MARK;
	g_since = millis();
}

static uint32_t pulse_color(uint8_t i) {
	if (!bit_get(g_colored, i)) return matrix.Color(255, 255, 255);
	return bit_get(g_bits, i) ? matrix.Color(0, 255, 0) : matrix.Color(255, 0, 0);
}

void setup() {
#if PHOTON_TEST_SERIAL
	Serial.begin(115200);
#endif
	pinMode(PIN_NEXT, INPUT_PULLUP);
	pinMode(PIN_SLOW, INPUT_PULLUP);
	matrix.begin();
	matrix.setBrightness(BRIGHTNESS);
	lcd.begin(16, 2);
	enter_id();
}

void loop() {
	bool next = g_next.update(), slow = g_slow_btn.update();
	uint32_t now = millis();

	// NEXT + SLOW tinute COMBO_MS: inapoi la ID
	static uint32_t combo_ms;
	if (g_next.down && g_slow_btn.down) {
		if (!combo_ms) combo_ms = now;
		if (now - combo_ms > COMBO_MS && g_state != ENTER_ID) enter_id();
		return;
	}
	combo_ms = 0;

	if (g_state == ENTER_ID) {
		if (next) {
			g_team[g_digit] = g_team[g_digit] == '9' ? '0' : g_team[g_digit] + 1;
			lcd_id();
		} else if (slow) {
			if (g_digit == 0) {
				g_digit = 1;
				lcd_id();
			} else if (strcmp(g_team, "00") != 0) {
				start_team();
				start_round();
			}
		}
		return;
	}

	if (next) {
		start_round();
		return;
	}
	if (slow) {
		g_slow = !g_slow;
		lcd_game();
	}

	uint16_t lit = g_slow ? SLOW_LIT_MS : LIT_MS, gap = g_slow ? SLOW_GAP_MS : GAP_MS;
	switch (g_state) {
	case MARK:
		if (now - g_since < MARK_MS) return;
		show_one(0, 0);
		g_state = GAP;
		break;
	case PULSE:
		if (now - g_since < lit) return;
		show_one(0, 0);
		g_state = GAP;
		g_pulse++;
		break;
	case GAP:
		if (now - g_since < gap) return;
		if (g_pulse >= N_BITS) {
			g_state = PAUSE;
		} else {
			show_one(g_pulse, pulse_color(g_pulse));
#if PHOTON_TEST_SERIAL
			if (bit_get(g_colored, g_pulse)) {
				Serial.print(g_pulse);
				Serial.print(' ');
				Serial.println(bit_get(g_bits, g_pulse));
			}
#endif
			g_state = PULSE;
		}
		break;
	case PAUSE:
		if (now - g_since < ROUND_PAUSE_MS) return;
		start_round();
		return;
	default:
		break;
	}
	g_since = now;
}
