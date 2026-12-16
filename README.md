# BreaQ 2026 - Quantum Hacking

Firmware-ul stațiilor hardware din proba Quantum Hacking de la [BreaQ 2026](https://roqteam.ro/breaq.html), hackathonul de tehnologii cuantice organizat de RoQTeam, UPB și ATM (24-25 octombrie 2026, Institutul CAMPUS, POLITEHNICA București).

Fiecare stație simulează clasic (IR, LED-uri, RFID) un atac publicat asupra unui sistem cuantic, cu logica cuantică păstrată corect. Echipele rezolvă stațiile fizic și primesc un flag `BREAQ{...}` unic per echipă.

| Stație | Atac | Hardware | Cod |
| --- | --- | --- | --- |
| Photon Splitter | Photon-number splitting: pulsurile multi-foton scapă biți din flag | Arduino UNO R3, matrice WS2812 8×8, LCD 1602 | `photon-splitter/` |
| Quantum Bank | Bani cuantici Wiesner forjați printr-un oracol de verificare prea vorbăreț | ESP32 Ideaspark (OLED integrat), RC522 | `quantum-bank/` |
| Eve's Dilemma | BB84 pe IR: intercept-resend eșuează, detector blinding (Makarov) reușește | 3 × ESP32-C3 Super Mini (Alice, Bob, Eve), Plusivo ESP32 + TFT 2.8" | `eve/` |

Descrierea completă a stațiilor și a soluțiilor: [`docs/breaq-spec.md`](docs/breaq-spec.md). Cablajul: [`docs/wiring.md`](docs/wiring.md).

## Structură

```
photon-splitter/        Arduino UNO
quantum-bank/           ESP32 (ESP-WROOM-32)
eve/alice, eve/bob,     ESP32-C3 Super Mini
eve/eve
eve/screen              ecranul lui Eve (Plusivo ESP32 + TFT ILI9341 cu touch)
libraries/BreaqCommon/  SHA-256 / HMAC-SHA256 portabil și generarea flag-urilor (merge și pe AVR)
libraries/BreaqEve/     BB84, stratul fizic IR și canalul clasic ESP-NOW
tools/flaggen.py        implementarea de referință a flag-urilor (lista pentru CTFd)
tests/host/             compară implementarea C++ a flag-urilor cu cea din Python
```

## Build

Necesită [arduino-cli](https://arduino.github.io/arduino-cli/) cu core-urile `arduino:avr` și `esp32:esp32` 3.3.x (API-ul ESP-NOW din core 3.x).

```sh
make deps                               # core-uri și biblioteci
make test                               # teste pe host (g++ + python3)
make all                                # compilează toate stațiile
make upload-alice PORT=/dev/ttyACM0     # la fel: photon, bank, bob, eve, screen
make monitor PORT=/dev/ttyACM0
```

Sketch-urile cu secrete au nevoie de un `secrets.h` lângă `.ino`, copiat din `secrets.example.h` (`make` refuză să compileze fără el): `STATION_SECRET`, unic per placă, la Photon Splitter, Quantum Bank și Alice, plus cheia comună `K_LINK` (criptează simbolul din fiecare puls IR) la Alice, Bob și Eve. Ecranul nu are secrete.

## Flag-uri

```
BREAQ{ primele 12 caractere hex din HMAC-SHA256(secret_stație, ID_echipă) }
```

`ID_echipă` e stringul de două cifre introdus pe stație (`"01"`-`"99"`). Lista pentru CTFd:

```sh
python3 tools/flaggen.py SECRET --range 1 99
```

## Licență

Copyright (C) 2026 Ștefan-Alexandru Dediu, RoQTeam

Codul e publicat sub [GNU GPL v3](LICENSE) sau, la alegere, orice versiune ulterioară. Cine distribuie o versiune modificată sau un produs care îl conține (inclusiv firmware-ul încărcat pe plăci date mai departe) trebuie să publice sursa completă sub aceeași licență.
