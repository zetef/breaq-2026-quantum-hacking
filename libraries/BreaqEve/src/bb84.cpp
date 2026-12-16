#include "bb84.h"

#include <BreaqCommon.h>
#include <mbedtls/aes.h>
#include <string.h>

namespace eve {

uint16_t bm_count(const uint8_t *bm) {
	uint16_t n = 0;
	for (uint16_t i = 0; i < BB84_BITMAP_BYTES; i++) n += __builtin_popcount(bm[i]);
	return n;
}

uint8_t sym_keystream(const uint8_t *k_link, size_t k_len, uint32_t nonce, uint16_t idx) {
	uint8_t msg[8] = {'Q', 'S'};
	memcpy(msg + 2, &nonce, 4);
	memcpy(msg + 6, &idx, 2);
	uint8_t mac[32];
	breaq::hmac_sha256(k_link, k_len, msg, sizeof(msg), mac);
	return mac[0] & 3;
}

void key_add_bit(KeyBits &k, bool bit) {
	if (k.n >= BB84_N) return;
	bm_set(k.bits, k.n, bit);
	k.n++;
}

void derive_key(uint16_t block, uint32_t nonce, const KeyBits &k, uint8_t out[32]) {
	static const char LABEL[] = "BREAQ-BB84";
	breaq::Sha256 ctx;
	breaq::sha256_init(&ctx);
	breaq::sha256_update(&ctx, (const uint8_t *)LABEL, sizeof(LABEL) - 1);
	breaq::sha256_update(&ctx, (const uint8_t *)&block, 2);
	breaq::sha256_update(&ctx, (const uint8_t *)&nonce, 4);
	breaq::sha256_update(&ctx, (const uint8_t *)&k.n, 2);
	breaq::sha256_update(&ctx, k.bits, (k.n + 7) / 8);
	breaq::sha256_final(&ctx, out);
}

bool aes_ctr(const uint8_t key32[32], uint8_t *buf, size_t len) {
	mbedtls_aes_context aes;
	mbedtls_aes_init(&aes);
	uint8_t counter[16], stream[16];
	memcpy(counter, key32 + 16, 16);
	size_t off = 0;
	bool ok = mbedtls_aes_setkey_enc(&aes, key32, 128) == 0 &&
	          mbedtls_aes_crypt_ctr(&aes, len, &off, counter, stream, buf, buf) == 0;
	mbedtls_aes_free(&aes);
	return ok;
}

}  // namespace eve
