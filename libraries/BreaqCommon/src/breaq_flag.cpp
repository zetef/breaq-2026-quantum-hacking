#include "breaq_flag.h"

#include <string.h>

#include "breaq_sha256.h"

namespace breaq {

void make_flag(const char *secret, const char *team_id, char out[FLAG_BUF_LEN]) {
	static const char hex[] = "0123456789abcdef";
	uint8_t mac[32];
	hmac_sha256((const uint8_t *)secret, strlen(secret),
	            (const uint8_t *)team_id, strlen(team_id), mac);
	memcpy(out, "BREAQ{", 6);
	for (uint8_t i = 0; i < FLAG_HEX_LEN; i++) {
		uint8_t b = mac[i / 2];
		out[6 + i] = hex[(i & 1) ? (b & 0x0f) : (b >> 4)];
	}
	out[6 + FLAG_HEX_LEN] = '}';
	out[6 + FLAG_HEX_LEN + 1] = '\0';
}

}  // namespace breaq
