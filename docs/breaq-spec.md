# BreaQ 2026 - CTF hardware (Quantum Hacking)

Trei stații, fiecare reconstruind clasic (IR, LED-uri, RFID) un atac real din quantum hacking, cu logica păstrată corect.

| Stație | Atacul ilustrat | Controller | Restul componentelor |
| --- | --- | --- | --- |
| Photon Splitter | Photon-number splitting (side channel optic) | Arduino UNO R3 | WS2812 8×8, LCD 1602, 2 butoane |
| Quantum Bank | Forjarea banilor Wiesner prin oracol de verificare | ESP-WROOM-32 (OLED integrat) | RC522 + card + breloc, 4 butoane, comutator DPDT ON-OFF-ON |
| Eve's Dilemma | Intercept-resend + detector blinding pe BB84 | 3 × ESP32-C3 Super Mini | 2 perechi IR (KY-005 + KY-022), Plusivo ESP32 + TFT 2.8" ca ecran al lui Eve |

Cablajul complet e în `docs/wiring.md`.

### Flag-uri per echipă

- Echipa își introduce ID-ul (`01`-`99`) pe stație: cu butoanele la Photon Splitter, pe ecranul tactil la Eve, iar la Quantum Bank organizatorul îl setează în modul admin.
- Flag-ul = `"BREAQ{" + hex(HMAC-SHA256(secret_stație, ID))[:12] + "}"`, cu `secret_stație` diferit pe fiecare placă (`secrets.h`).
- `tools/flaggen.py SECRET --range 1 99` generează lista de flag-uri pentru CTFd.

## Stația 1 - Photon Splitter

Matricea WS2812 emite „pulsuri de fotoni” unul câte unul. Pulsurile cu un singur foton nu dezvăluie nimic; circa 30% sunt „multi-foton” și, ca în atacul PNS, scapă un bit al flag-ului, codat în culoare. Echipa filmează matricea, trece cadru cu cadru și citește biții scăpați. Fiecare rundă colorează alt subset, deci rundele se reiau până se adună tot flag-ul.

### Hardware și pinout (Arduino UNO R3)

UNO are logică de 5V, cât cere WS2812, deci nu trebuie level shifter. LCD-ul folosește pinii analogici ca digitali.

| Semnal | Pin UNO |
| --- | --- |
| WS2812 DIN (prin 330 Ω) | D6 |
| LCD RS, E, D4, D5, D6, D7 | A0, A1, A2, A3, A4, A5 |
| Buton NEXT | D7 -> GND, INPUT_PULLUP |
| Buton SLOW | D8 -> GND, INPUT_PULLUP |

### Logica firmware

1. Pe matrice se codează cele 12 caractere hex din interiorul `BREAQ{}`, 4 biți per caracter = 48 de poziții. Caracterul `k` stă pe pozițiile `4k..4k+3`, bitul cel mai semnificativ primul.
2. O rundă afișează pulsurile pe rând, la 5 cadre/s (150 ms aprins, 50 ms stins):
   - puls single-foton: pixelul ALB slab, fără informație;
   - puls multi-foton (15 din 48, ~30%): același pixel în CULOARE, roșu = bit 0, verde = bit 1.
3. Rândul de jos (pozițiile 56-63, nefolosite de flag) se aprinde albastru la începutul fiecărei runde, ca reper în video.
4. Fiecare rundă colorează următorii 15 biți dintr-o permutare aleatoare, deci toți biții apar colorați în cel mult 4 runde.
5. Butoane: la pornire ID-ul echipei (NEXT = cifra +1, SLOW = confirmă cifra). În joc NEXT = rundă nouă, SLOW = 1 cadru/s pornit/oprit, NEXT + SLOW ținute 2 s = înapoi la ID.

### Soluția

1. Echipa filmează o rundă, identifică pulsurile colorate și notează poziția + culoarea.
2. Repetă câteva runde; reuniunea pozițiilor colorate acoperă tot flag-ul.
3. Biții în ordine -> 12 caractere hex -> `BREAQ{...}`.

### Capcane

- Curent: luminozitate 20/255, maxim câțiva pixeli aprinși. 64 de LED-uri pe alb plin ar trage ~3.8 A.
- Cameră: culori saturate, cadre de cel puțin 150 ms.
- Contrast LCD: dacă textul nu apare, ajustează V0 (1 kΩ, apoi 2.2 kΩ).

## Stația 2 - Quantum Bank

Cardul e o „bancnotă cuantică” Wiesner: 8 qubiți, fiecare într-una din 4 stări `{Z0, Z1, X+, X-}`, cu bazele secrete. Vulnerabilitatea intenționată: VERIFY e un oracol prea vorbăreț, care arată pe OLED rezultatul fiecărui qubit și returnează bancnota după un eșec. Din tiparul pass/fail repetat echipa deduce bazele și valorile, apoi forjează bancnota pe breloc.

### Hardware și pinout (ESP-WROOM-32 Ideaspark)

| Semnal | Pin ESP32 |
| --- | --- |
| OLED SDA / SCL (integrat) | GPIO21 / GPIO22 |
| RC522 SCK | GPIO19 |
| RC522 MISO | GPIO5 |
| RC522 MOSI | GPIO18 |
| RC522 SS/SDA | GPIO17 |
| RC522 RST | GPIO16 |
| Comutator mod (MEASURE / PREPARE / VERIFY) | GPIO12 (MEASURE) + GPIO13 (VERIFY) |
| Buton BAZĂ (Z/X) | GPIO14 |
| Buton VALOARE (0/1) | GPIO27 |
| Buton NEXT qubit | GPIO26 |
| Buton ENTER | GPIO25 |

RC522 la 3.3V. Comutatorul ON-OFF-ON se citește pe 2 GPIO cu pullup: ambele HIGH = centru (PREPARE), unul LOW = poziția respectivă. GPIO12 e pin de strapping: se trage doar la GND, niciodată la 3V3.

### Moduri

- MEASURE: măsori qubiții în bazele alese; bază corectă -> afli valoarea, dar nota se rescrie colapsată. Distruge originalul; nu e necesar pentru soluție.
- PREPARE: scrii pe breloc stările alese (bază + valoare pentru fiecare qubit).
- VERIFY: banca testează tag-ul și afișează 8 rezultate pass/fail. Acesta e oracolul.

### Mecanica oracolului

Banca stochează pentru fiecare qubit `(bază b, valoare v)`. La VERIFY:

- baza ta = b -> rezultat DETERMINIST (pass dacă valoarea coincide);
- baza ta ≠ b -> rezultat ALEATOR 50/50 la fiecare VERIFY.

Soluția:

1. Tot brelocul pe Z0, VERIFY de ~5-10 ori. Qubiții Z sunt stabili (pass = Z0, fail = Z1); qubiții X pâlpâie.
2. Tot pe X+, VERIFY de câteva ori. Qubiții X devin stabili (pass = X+, fail = X-); cei Z pâlpâie.

Total ~15-20 VERIFY. Apoi PREPARE cu stările corecte; banca cere **5** VERIFY all-pass la rând (un qubit cu baza greșită trece de 5 ori la rând doar în 1/32 din cazuri) -> flag pe OLED.

Adevărul stă în **registrul băncii** (NVS): echipa, UID-ul cardului original, seria și cele 8 stări. Nota de pe tag e doar starea verificată. Reguli:

- cardul original pe VERIFY dă „Original: valabila”, dar **niciodată flag-ul** (altfel s-ar rezolva fără atac);
- nota trebuie să aibă seria din registru, deci un breloc de la echipa anterioară dă „Serie expirata”;
- MEASURE rescrie nota colapsată (baza aleasă, rezultatul), ca o măsurare reală; registrul nu se schimbă.

Controale: BAZĂ / VALOARE schimbă qubitul subliniat, NEXT trece la următorul, ENTER execută cu tag-ul pe cititor.

### Anti-abuz

- Conținutul cardului e AES-GCM cu UID-ul cardului ca AAD. O copie bit cu bit pe breloc e respinsă; nota pregătită legitim prin PREPARE e acceptată.
- Nu e nevoie de telefon sau Proxmark: totul trece prin cititorul băncii.

### Mod admin

BAZĂ + VALOARE ținute la pornire -> ID echipă (NEXT +1, ENTER ok) -> cardul original pe cititor -> baze/valori noi aleatoare + serie nouă în registru, nota criptată scrisă pe card, flag legat de ID-ul echipei. Așa se resetează stația între echipe.

### Layout pe card (MIFARE Classic 1K)

Blocurile 4-6 (sectorul 1, trailer 7), cheia A implicită FF...FF. Nota: nonce 12 B | ciphertext 7 B (`'Q'`, serie 4 B, baze 1 B, valori 1 B) | tag GCM 16 B. AES-128-GCM, cheia = primii 16 B din HMAC-SHA256(`STATION_SECRET`, `"bank-note"`), AAD = UID-ul tag-ului.

### Capcane

- Interfață rapidă: atacul cere ~15-20 VERIFY.
- Cititorul e o clonă RC522 (versiune `0x82`): după o sesiune autentificată, `PICC_HaltA` nu oprește tag-ul, care apoi nu mai răspunde nici la WUPA. Firmware-ul taie scurt câmpul RF înainte de fiecare detecție.

## Stația 3 - Eve's Dilemma

Alice și Bob rulează BB84 peste IR. Intercept-resend o prinde pe Eve (QBER ~25% > 11% -> ABORT). Detector blinding (Makarov) reușește: QBER ~0%, cheia e furată. Alice trimite `AES-CTR(cheie, flag)` pe canalul public doar dacă Bob nu abortează.

### Arhitectura canalului

```
            canal cuantic (IR, prin tub opac)
  [Alice] -------------> [ Eve ] -------------> [Bob]
  emițător IR          RX + TX, blinding       receptor IR
     |                     |                      |
  ===+=====================+======================+===
        canal clasic - ESP-NOW broadcast (public)
                           |
                       UART (fir)
                           |
                 [Ecran Plusivo + TFT]
```

### Pinout (ESP32-C3 Super Mini)

| Semnal | Alice | Bob | Eve |
| --- | --- | --- | --- |
| IR TX (DAT modul KY-005) | GPIO4 | - | GPIO1 |
| IR RX (ieșire VS1838B) | - | GPIO4 | GPIO4 |
| UART spre ecran (TX / RX) | - | - | GPIO2 / GPIO3 |
| LED stare (onboard) | GPIO8 | GPIO8 | GPIO8 |

Emițătorul KY-005 are rezistențe pe modul (~2 mA) și merge direct pe GPIO, VCC 3V3.

### Protocolul IR (un puls = un qubit)

1. Alice alege bitul `b` și baza `a ∈ {Z, X}` aleator; cadrul IR = index (9 biți, în clar) + simbolul `(a,b)` (2 biți, mascat) + CRC-8. Implementare: `libraries/BreaqEve/src/ir_phy.*`.
   - Codare pe distanța dintre pulsuri (ca NEC), purtătoare 38 kHz din RMT: header 2.4 ms mark + 1.2 ms spațiu; fiecare bit = mark 600 µs + spațiu 600 µs (0) sau 1700 µs (1); un mark de stop închide ultimul bit. Bitul se citește din perioada dintre începuturile mark-urilor, care nu depinde de scurtarea mark-urilor în receptor.
   - **Între cadre trebuie cel puțin 50 ms de liniște.** Cu 10 ms, AGC-ul VS1838B reduce câștigul și se pierd ~90% din cadre. Cu 50 ms: 0 pierderi.
   - CRC greșit = puls pierdut, nu eroare, ca zgomotul IR să nu urce QBER-ul.
   - **Simbolul `(a,b)` nu circulă în clar**: e XOR cu 2 biți din `HMAC-SHA256(k_link, nonce_bloc || index)`. `k_link` e compilat în cele 3 plăci sigilate, iar `nonce_bloc` îl anunță Alice pe ESP-NOW la începutul fiecărui bloc. Altfel o echipă cu propriul receptor IR ar citi `(a,b)` din tub și ar clona pulsurile fără niciun atac cuantic. O telecomandă poate orbi receptorul lui Bob, dar nu poate falsifica pulsuri valide.
2. Bob alege baza `a'`. `a' = a` -> rezultat `b`; altfel aleator.
3. Eve e sigilată și operată doar prin ecran; firmware-ul nu expune `(a,b)`. Atacul vizat e acțiunea fizică de blinding.

Un bloc are 512 pulsuri. Protocolul complet (mesajele ESP-NOW, sifting, cheia) e descris în `libraries/BreaqEve/src/bb84.h`.

### Intercept-resend (eșuează)

Eve măsoară cu bază ghicită și retransmite. Bază greșită în ~50% din cazuri -> QBER ~25% -> Bob ABORT -> fără cifru.

### Detector blinding (reușește)

Pe ecranul lui Eve, echipa reglează LUMINA (durata purtătoarei: 0, 10, 30, 100, 200, 500, 1000 ms) și PAUZA dintre purtători (0.5, 1, 3, 6 s), împreună cu RETRIMITE. O purtătoare IR continuă mai lungă de ~50 ms îl orbește pe Bob 1.2 s; un LOW de cel puțin 350 ms îl saturează (1.2 s fără niciun click), ca AGC-ul real al VS1838B. Orbit, Bob înregistrează o detecție doar la un puls retrimis de Eve și doar dacă baza lui coincide cu baza lui Eve; altfel nimic (pierdere, nu eroare). Biții lui Bob = biții lui Eve, QBER ~0%, Alice trimite cifrul, Eve îl decriptează. Cât timp luminează, Eve nu poate retrimite, deci prea multă lumină înseamnă prea puține detecții.

Bob publică live ce a detectat (`MSG_PROGRESS`), iar ecranul arată banda de 512 pulsuri. Rezultate măsurate pe hardware (un bloc fiecare, RETRIMITE pornit):

| Lumină / pauză | Rezultat |
| --- | --- |
| 0 ms / 3 s | QBER 29.4%, ABORT (intercept-resend) |
| 30 ms / 1 s | QBER 26.0%, ABORT (nu orbește) |
| 100 ms / 3 s | QBER 16.4%, ABORT (Bob vede normal între lumini) |
| 100 ms / 1 s | OK, 253 detecții, cheie de 78 biți |
| 200 ms / 1 s | OK, 256 detecții, cheie de 87 biți |
| 100 ms / 0.5 s | ABORT, prea puțini biți |
| 200 ms / 0.5 s | ABORT, 177 detecții |
| 500 ms / 1 s | ABORT, 0 detecții (saturat) |

### QBER și livrarea flag-ului

După un bloc, Alice și Bob anunță bazele pe ESP-NOW, păstrează biții potriviți și sacrifică ~1/3 din ei: `QBER = nepotriviri / sacrificați`. Bob decide: ABORT dacă QBER > 11%, eșantionul are sub 20 de biți, sunt sub 128 de detecții sau cheia rămasă are sub 64 de biți. La OK, Alice trimite `AES-128-CTR(cheie, flag)`, cu cheia derivată prin SHA-256 din biții păstrați. Eve decriptează și afișează flag-ul pe ecranul Plusivo, legat prin UART în ambele sensuri (ecranul trimite ID-ul și reglajele, Eve trimite rezultatele și flag-ul). USB-ul lui Eve e sigilat, pentru că Eve conține `K_LINK`; flag-ul nu trece niciodată pe ESP-NOW.

### Capcane

- Izolarea canalului e critică: tub opac cu secțiune detașabilă la mijloc, unde intră Eve.
- O singură placă Eve, deci echipele vin pe rând.
- Anti-tamper: USB-urile plăcilor C3 sigilate; reflash interzis.
- Pe C3, IRremote are suport inconstant; purtătoarea e generată direct cu RMT.
