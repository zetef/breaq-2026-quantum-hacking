#!/usr/bin/env python3
"""Implementarea de referinta a flag-urilor per echipa (trebuie sa coincida cu
libraries/BreaqCommon/src/breaq_flag.cpp).

    flag = "BREAQ{" + hmac_sha256(secret, team_id).hex()[:12] + "}"

Exemple:
    tools/flaggen.py SECRET 07 12
    tools/flaggen.py SECRET --range 1 30 --width 2 > flags.csv
"""
import argparse
import hashlib
import hmac

FLAG_HEX_LEN = 12


def make_flag(secret: str, team_id: str) -> str:
	mac = hmac.new(secret.encode(), team_id.encode(), hashlib.sha256).hexdigest()
	return "BREAQ{" + mac[:FLAG_HEX_LEN] + "}"


def main() -> None:
	ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	ap.add_argument("secret", help="secretul statiei (din secrets.h)")
	ap.add_argument("ids", nargs="*", help="ID-uri de echipa, exact cum se introduc pe statie")
	ap.add_argument("--range", nargs=2, type=int, metavar=("FROM", "TO"), help="genereaza ID-uri numerice FROM..TO")
	ap.add_argument("--width", type=int, default=2, help="zero-padding pentru --range (implicit 2: 07)")
	args = ap.parse_args()

	ids = list(args.ids)
	if args.range:
		ids += [str(i).zfill(args.width) for i in range(args.range[0], args.range[1] + 1)]
	if not ids:
		ap.error("da cel putin un ID sau --range")
	for team_id in ids:
		print(f"{team_id},{make_flag(args.secret, team_id)}")


if __name__ == "__main__":
	main()
