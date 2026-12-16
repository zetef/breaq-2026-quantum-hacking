// Flag per echipa: BREAQ{ primele FLAG_HEX_LEN caractere hex (lowercase) din
// HMAC-SHA256(secret_statie, team_id) }. Referinta: tools/flaggen.py.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace breaq {

const uint8_t FLAG_HEX_LEN = 12;
// "BREAQ{" + hex + "}" + '\0'
const uint8_t FLAG_BUF_LEN = 6 + FLAG_HEX_LEN + 1 + 1;

// team_id e un string ASCII exact cum il introduce echipa (ex. "07").
void make_flag(const char *secret, const char *team_id, char out[FLAG_BUF_LEN]);

}  // namespace breaq
