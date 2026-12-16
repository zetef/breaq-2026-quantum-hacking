#!/usr/bin/env bash
# Compileaza codul comun pe host si il compara cu implementarea Python.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
src="$root/libraries/BreaqCommon/src"
out="$root/build/host"
mkdir -p "$out"

g++ -std=c++17 -Wall -Wextra -O2 -I"$src" \
	"$root/tests/host/test_flag.cpp" "$src/breaq_sha256.cpp" "$src/breaq_flag.cpp" \
	-o "$out/test_flag"

secrets=("test-secret" "un-secret-mult-mai-lung-decat-64-de-octeti-ca-sa-treaca-prin-ramura-de-hash-a-cheii-hmac")
ids=("01" "07" "30" "team-x" "")
for s in "${secrets[@]}"; do
	diff <("$out/test_flag" "$s" "${ids[@]}") <(python3 "$root/tools/flaggen.py" "$s" "${ids[@]}" 2>/dev/null || true) \
		|| { echo "FAIL: C++ si Python difera pentru secretul '$s'"; exit 1; }
done
echo "host tests OK"
