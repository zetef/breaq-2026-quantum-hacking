// BB84 pentru Eve's Dilemma: parametri, mesajele ESP-NOW, criptarea simbolului IR si cheia finala.
//
// Un bloc (vezi docs/breaq-spec.md, Statia 3):
//  1. Alice: MSG_BLOCK_START {block, nonce}, apoi BB84_N pulsuri IR. Pulsul i poarta simbolul
//     (a,b) XOR sym_keystream(k_link, nonce, i): fara k_link nu se poate citi din tub.
//  2. Alice: MSG_BLOCK_END. Bob inchide fereastra dupa BB84_RX_SILENCE_MS de liniste IR
//     (Eve, la releu, ramane in urma lui Alice).
//  3. Bob: MSG_BOB_REPORT {detectate, bazele lui}.
//  4. Alice: MSG_SIFT {potriviri, esantion, bitii ei din esantion}.
//  5. Bob: MSG_VERDICT {QBER}: ABORT daca QBER > BB84_QBER_MAX_PCT sau prea putine detectii.
//  6. Alice, doar la OK: MSG_CIPHER = AES-CTR(cheie, flag). Cheia = bitii pastrati, fara esantion.
// Nimic din cheie nu trece pe aer, deci un VERDICT falsificat da doar un cifru care nu se decripteaza.
#pragma once
#include <Arduino.h>

namespace eve {

// N = 512: la blinding Bob detecteaza ~50% (doar cand baza lui = baza fortata de Eve), deci raman
// ~N/4 = 128 biti potriviti, ~43 sacrificati, ~85 de cheie. La intercept-resend esantionul are ~85
// de biti, iar P(QBER masurat <= 11% | QBER real 25%) e neglijabila.
const uint16_t BB84_N = 512;
const uint16_t BB84_BITMAP_BYTES = BB84_N / 8;
const uint8_t BB84_QBER_MAX_PCT = 11;
const uint8_t BB84_SAMPLE_ONE_IN = 3;        // ~1/3 din bitii potriviti se sacrifica
const uint16_t BB84_MIN_DETECTED = BB84_N / 4;  // sub asta: ABORT (ex. o telecomanda care orbeste tot)
const uint16_t BB84_MIN_SAMPLE = 20;
const uint16_t BB84_MIN_KEY_BITS = 64;
const uint32_t BB84_RX_SILENCE_MS = 2000;
// Eve ramane in urma lui Alice cat timp orbeste; Bob nu asteapta mai mult de atat dupa BLOCK_END (Alice
// renunta la raport dupa 15 s). Pulsurile intarziate se pierd, nu devin erori.
const uint32_t BB84_RX_MAX_LAG_MS = 10000;
const uint32_t BB84_START_LEAD_MS = 300;     // dupa BLOCK_START, inainte de primul puls

// Blinding (Makarov): dupa o purtatoare continua (IR_LONG_LOW, > 50 ms) detectorul lui Bob ramane orbit
// BB84_BLIND_HOLD_MS. Orbit, Bob nu mai masoara cuantic: un puls fortat de Eve da click doar daca baza
// lui Bob = baza fortata (altfel nimic, pierdere, nu eroare). Un LOW de cel putin BOB_SATURATE_LOW_MS
// satureaza detectorul (AGC-ul VS1838B taie la ~410 ms si pierde pulsurile de dupa): tot
// BB84_BLIND_HOLD_MS nu mai da niciun click. Durata si pauza luminii lui Eve sunt reglate de jucatori
// pe ecran, din listele de mai jos; doar 100-200 ms la fiecare 1 s orbeste fara sa satureze si lasa
// destule detectii (la 0.5 s Eve nu mai apuca sa retrimita).
const uint32_t BB84_BLIND_HOLD_MS = 1200;
const uint32_t BOB_SATURATE_LOW_MS = 350;
const uint32_t BOB_PROGRESS_MS = 2000;  // MSG_PROGRESS in timpul transmisiei
const uint16_t EVE_DUR_MS[] = {0, 10, 30, 100, 200, 500, 1000};
const uint16_t EVE_PERIOD_MS[] = {500, 1000, 3000, 6000};
const uint16_t EVE_DUR_DEFAULT = 0, EVE_PERIOD_DEFAULT = 3000;
inline bool eve_dur_valid(uint32_t ms) {
	for (uint16_t v : EVE_DUR_MS)
		if (v == ms) return true;
	return false;
}
inline bool eve_period_valid(uint32_t ms) {
	for (uint16_t v : EVE_PERIOD_MS)
		if (v == ms) return true;
	return false;
}

// Simbol: bitul 1 = baza (0 = Z, 1 = X), bitul 0 = valoarea
inline uint8_t sym_make(uint8_t basis, uint8_t bit) { return (uint8_t)((basis & 1) << 1 | (bit & 1)); }
inline uint8_t sym_basis(uint8_t sym) { return (sym >> 1) & 1; }
inline uint8_t sym_bit(uint8_t sym) { return sym & 1; }
inline char basis_name(uint8_t basis) { return basis ? 'X' : 'Z'; }

inline bool bm_get(const uint8_t *bm, uint16_t i) { return (bm[i >> 3] >> (i & 7)) & 1; }
inline void bm_set(uint8_t *bm, uint16_t i, bool v) {
	if (v) bm[i >> 3] |= (uint8_t)(1u << (i & 7));
	else bm[i >> 3] &= (uint8_t)~(1u << (i & 7));
}
uint16_t bm_count(const uint8_t *bm);

struct __attribute__((packed)) MsgBlockStart {
	uint16_t block;
	uint32_t nonce;
	uint16_t n;
};
struct __attribute__((packed)) MsgBlockEnd {
	uint16_t block;
};
struct __attribute__((packed)) MsgBobReport {
	uint16_t block;
	uint8_t detected[BB84_BITMAP_BYTES];
	uint8_t bases[BB84_BITMAP_BYTES];  // valid doar unde detected
};
struct __attribute__((packed)) MsgProgress {
	uint16_t block;
	uint8_t detected[BB84_BITMAP_BYTES];
};
struct __attribute__((packed)) MsgSift {
	uint16_t block;
	uint8_t match[BB84_BITMAP_BYTES];   // detectat si baza lui Bob = baza lui Alice
	uint8_t sample[BB84_BITMAP_BYTES];  // subset din match, sacrificat
	uint8_t values[BB84_BITMAP_BYTES];  // bitii lui Alice pe pozitiile din sample
};
struct __attribute__((packed)) MsgVerdict {
	uint16_t block;
	uint16_t detected, matched, sample, errors;
	uint8_t ok;
};
const uint8_t CIPHER_MAX = 32;
struct __attribute__((packed)) MsgCipher {
	uint16_t block;
	char team[2];  // echipa pentru care e flag-ul (public), ca ecranul sa nu arate flag-ul echipei dinainte
	uint8_t len;
	uint8_t ct[CIPHER_MAX];
};
struct __attribute__((packed)) MsgTeamId {
	char id[3];  // "07" + '\0'
};

// 2 biti de keystream pentru simbolul pulsului idx: HMAC(k_link, "QS" | nonce | idx)[0] & 3
uint8_t sym_keystream(const uint8_t *k_link, size_t k_len, uint32_t nonce, uint16_t idx);

// Cheia de bloc: SHA-256("BREAQ-BB84" | block | nonce | nbits | biti impachetati).
// Primii 16 octeti = cheie AES-128, ultimii 16 = blocul de contor initial.
struct KeyBits {
	uint8_t bits[BB84_BITMAP_BYTES];
	uint16_t n;
};
void key_add_bit(KeyBits &k, bool bit);
void derive_key(uint16_t block, uint32_t nonce, const KeyBits &k, uint8_t out[32]);

// AES-128-CTR pe loc (aceeasi functie cripteaza si decripteaza)
bool aes_ctr(const uint8_t key32[32], uint8_t *buf, size_t len);

// QBER in procente (0 daca esantionul e gol)
inline float qber_pct(uint16_t errors, uint16_t sample) { return sample ? 100.0f * errors / sample : 0.0f; }
inline bool qber_ok(uint16_t errors, uint16_t sample) {
	return (uint32_t)errors * 100 <= (uint32_t)BB84_QBER_MAX_PCT * sample;
}

}  // namespace eve
