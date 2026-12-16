// Test pe host: SHA-256 pe vectori cunoscuti + flag-uri printate pentru
// comparatie cu tools/flaggen.py (vezi tests/host/run.sh).
#include <stdio.h>
#include <string.h>

#include "breaq_flag.h"
#include "breaq_sha256.h"

static int check_sha(const char *msg, const char *expect) {
	breaq::Sha256 ctx;
	uint8_t out[32];
	char hex[65];
	breaq::sha256_init(&ctx);
	breaq::sha256_update(&ctx, (const uint8_t *)msg, strlen(msg));
	breaq::sha256_final(&ctx, out);
	for (int i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", out[i]);
	if (strcmp(hex, expect) != 0) {
		fprintf(stderr, "SHA FAIL '%s': %s\n", msg, hex);
		return 1;
	}
	return 0;
}

int main(int argc, char **argv) {
	int fails = 0;
	fails += check_sha("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
	fails += check_sha("abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	fails += check_sha("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
	                   "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
	if (fails) return 1;

	// argv[1] = secret, restul = ID-uri; iesire identica cu flaggen.py
	for (int i = 2; i < argc; i++) {
		char flag[breaq::FLAG_BUF_LEN];
		breaq::make_flag(argv[1], argv[i], flag);
		printf("%s,%s\n", argv[i], flag);
	}
	return 0;
}
