// SHA-256 si HMAC-SHA256 portabile, fara dependinte (UNO nu are mbedtls).
// Fara Arduino.h, ca sa se compileze si in testele de pe host.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace breaq {

struct Sha256 {
	uint32_t state[8];
	uint64_t bitlen;
	uint8_t buf[64];
	uint8_t buflen;
};

void sha256_init(Sha256 *ctx);
void sha256_update(Sha256 *ctx, const uint8_t *data, size_t len);
void sha256_final(Sha256 *ctx, uint8_t out[32]);

void hmac_sha256(const uint8_t *key, size_t keylen,
                 const uint8_t *msg, size_t msglen, uint8_t out[32]);

}  // namespace breaq
