# Cablaj BreaQ 2026 - ghid de montaj

Pinii de aici sunt cei din firmware (`*.ino`, `libraries/BreaqEve`). Dacă schimbi un pin, schimbă-l în ambele locuri.

## 0. Reguli ca să nu arzi nimic

1. **Cablezi doar cu USB-ul scos.** Bagi USB-ul abia după ce ai verificat totul o dată, cu ochii pe tabel.
2. **ESP32 și ESP32-C3 sunt pe 3.3 V.** Nu pui niciodată 5 V pe un GPIO de ESP. Senzorii a căror ieșire intră într-un GPIO de ESP (RC522, receptoarele IR) se alimentează de la **3V3**, nu de la 5V.
3. **UNO e pe 5 V.** Acolo 5 V pe pini e normal.
4. **GND comun.** Toate GND-urile dintr-o stație se leagă împreună.
5. **Nimic cu curent mare direct din GPIO.** Modulul IR KY-005 trage doar ~2 mA (are rezistențe pe el); un LED IR gol ar trece printr-un tranzistor. Matricea WS2812 se alimentează din 5V, nu din pin.
6. **Condensatorul electrolitic are polaritate.** Banda de pe carcasă (cu „-”) merge la GND. Invers poate să se umfle sau să pocnească. Tensiunea nominală trebuie să fie cel puțin 10 V.
7. **Butoanele tactile cu 4 picioare** au picioarele legate intern două câte două. Folosește **picioarele de pe diagonală**, ca să fii sigur că butonul chiar comută.
8. La prima pornire a fiecărei stații: dacă ceva se încălzește, miroase sau LED-ul de power al plăcii nu se aprinde, scoți USB-ul imediat.
9. Un multimetru ajută enorm. Cu el verifici continuitatea și, înainte să legi ceva, că pe linia de 3V3 chiar sunt ~3.3 V.

### Coduri de culori pentru rezistențe (4 benzi)

| Valoare | Benzi |
| --- | --- |
| 100 Ω | maro - negru - maro |
| 220 Ω | roșu - roșu - maro |
| 330 Ω | portocaliu - portocaliu - maro |
| 1 kΩ | maro - negru - roșu |
| 2.2 kΩ | roșu - roșu - roșu |
| 10 kΩ | maro - negru - portocaliu |

## 1. Piese

| Piesă | Cantitate | Unde intră |
| --- | --- | --- |
| Fire Dupont M-M, M-F | 40-60 din fiecare | peste tot |
| Breadboard full-size (830 puncte) | 3-4 | câte unul per stație. Placa ESP32 Ideaspark e lată, deci pune două breadboard-uri lipite sau leag-o cu fire M-F. |
| Rezistență 330 Ω | 1 (+ rezerve) | DIN WS2812 |
| Rezistență 220 Ω | 1 | backlight LCD |
| Potențiometru 10 kΩ (sau rezistențe 1 kΩ / 2.2 kΩ) | 1 | contrast LCD |
| Condensator electrolitic 1000 µF, ≥10 V | 1 | alimentarea matricei. Recomandat, nu obligatoriu la luminozitatea mică din cod. |
| Rezistență 1 kΩ | 2 (+ rezerve) | baza tranzistoarelor IR (doar varianta de rezervă, 4.1) |
| Rezistență 100 Ω | 2 (+ rezerve) | serie LED IR (doar varianta de rezervă, 4.1) |
| Tranzistor NPN 2N2222 / PN2222A / BC337 | 2 (+ 2 rezerve) | driver LED IR (doar varianta de rezervă, 4.1) |
| Plusivo ESP32 + TFT 2.8" ILI9341 cu touch | 1 | ecranul lui Eve (4.3) |
| Butoane tactile | 7-8 | 2 la Photon, 4 la Bank, + rezerve |
| Pereche IR de rezervă | 1-2 | cea mai fragilă piesă |
| Tub opac (PVC 20-32 mm sau carton negru), 40-60 cm | 1 | canalul IR, vezi secțiunea 4.5 |
| Bandă izolieră neagră | 1 rolă | căptușeală tub, izolare |
| Cabluri USB: 3× USB-C (C3), 1 pentru UNO, 1 pentru Ideaspark | 5 + rezerve | |
| Încărcătoare USB 5 V / hub alimentat | 5 | ziua concursului |
| Multimetru | 1 | verificări |

## 2. Stația 1 - Photon Splitter (Arduino UNO)

Alimentare: doar USB-ul UNO-ului. Firmware-ul limitează luminozitatea la 20/255 și aprinde 1-2 pixeli odată, deci curentul rămâne sub 100 mA.

### 2.1 Matricea WS2812 8×8

Matricea are două capete: **DIN / IN** (intrare) și DOUT / OUT. Se leagă doar capătul **DIN**.

```
 UNO 5V  --------------+------------ 5V  matrice
                       |+
                    [1000µF]   (banda "-" spre GND)
                       |-
 UNO GND --------------+------------ GND matrice
 UNO D6  ---[330Ω]------------------ DIN matrice   (rezistența cât mai aproape de matrice)
```

### 2.2 LCD 1602 (fără I2C), 16 pini numerotați de la stânga

| Pin LCD | Nume | Se leagă la |
| --- | --- | --- |
| 1 | VSS | GND |
| 2 | VDD | 5V |
| 3 | V0 (contrast) | cursorul potențiometrului 10 kΩ (capetele lui la 5V și GND). Fără potențiometru: V0 -> 1 kΩ -> GND, iar dacă nu vezi text, încearcă 2.2 kΩ. |
| 4 | RS | A0 |
| 5 | RW | GND |
| 6 | E | A1 |
| 7-10 | D0-D3 | **neconectați** |
| 11 | D4 | A2 |
| 12 | D5 | A3 |
| 13 | D6 | A4 |
| 14 | D7 | A5 |
| 15 | A (backlight +) | 220 Ω -> 5V |
| 16 | K (backlight -) | GND |

Dacă la pornire vezi un rând de pătrățele pline, LCD-ul are curent, dar contrastul e prea mare sau firmware-ul încă nu a scris pe el. Reglează V0.

### 2.3 Butoane

```
 D7 --[NEXT]-- GND        D8 --[SLOW]-- GND       (fără rezistențe: pull-up intern)
```

## 3. Stația 2 - Quantum Bank (ESP32 Ideaspark)

OLED-ul e integrat pe placă, deci nu-l cablezi. Pinii lui I2C sunt SDA = GPIO21, SCL = GPIO22.

### 3.1 RC522 - ATENȚIE: doar 3.3 V

| Pin RC522 | ESP32 |
| --- | --- |
| SDA (SS) | GPIO17 |
| SCK | GPIO19 (D19) |
| MOSI | GPIO18 (D18) |
| MISO | GPIO5 (D5) |
| IRQ | neconectat |
| GND | GND |
| RST | GPIO16 |
| 3.3V | **3V3** (niciodată 5V) |

### 3.2 Butoane (fiecare între pin și GND, fără rezistențe)

| Buton | GPIO |
| --- | --- |
| BAZĂ (Z/X) | 14 |
| VALOARE (0/1) | 27 |
| NEXT qubit | 26 |
| ENTER | 25 |

### 3.3 Comutator DPDT ON-OFF-ON (mod)

Ai nevoie de **un singur rând** de 3 pini, adică un singur pol:

```
   pin capăt 1 -- GPIO13
   pin MIJLOC  -- GND
   pin capăt 2 -- GPIO12
```

GPIO12 la LOW -> MEASURE, ambele HIGH (centru) -> PREPARE, GPIO13 la LOW -> VERIFY. Pe comutatorul folosit: maneta stânga = MEASURE, mijloc = PREPARE, dreapta = VERIFY. GPIO12 e pin de strapping: merge doar pentru că comutatorul îl trage la GND, nu lega niciodată 3V3 pe el (placa nu mai pornește). Dacă modurile ies inversate, schimbi între ele firele de la 12 și 13 (sau `PIN_MODE_A`/`PIN_MODE_B` în cod). Celălalt rând de pini rămâne liber.

## 4. Stația 3 - Eve's Dilemma (3 × ESP32-C3 Super Mini)

Fiecare C3 se alimentează din USB-C-ul lui. Pinul **3V3** alimentează modulele IR. Toate conexiunile stației sunt pe rândul de pini **5V / GND / 3V3 / 4 / 3 / 2 / 1 / 0**, deci ajunge o singură baretă lipită pe fiecare placă.

Pini de evitat la C3: GPIO2, 8 și 9 (strapping; 8 e LED-ul albastru de pe placă, 9 e butonul BOOT).

### 4.1 Emițător IR (Alice și Eve) - modul KY-005, direct pe GPIO

Modulul (pini `DAT / VCC / GND`) are LED-ul IR și un LED de stare, fiecare cu rezistența lui (1 kΩ și 1.2 kΩ), și **niciun tranzistor**. E activ pe HIGH: DAT alimentează direct ambele LED-uri, deci curentul din GPIO e ~2 mA, sigur pentru pin.

```
KY-005    C3
DAT ----- GPIO4 la Alice, GPIO1 la Eve
VCC ----- 3V3
GND ----- GND
```

Testat: zero pierderi la 10, 30 și 50 cm în aer liber, fără tranzistor.

**Variantă de rezervă, doar dacă prin tub semnalul e prea slab:** LED IR gol (sau dezlipit de pe modul) comandat prin NPN, ~35 mA:

```
   C3 5V ---[100Ω]---> anod LED IR (piciorul LUNG)
                        catod LED IR (piciorul scurt, partea teșită)
                              |
                              C  (colector)
   C3 GPIO1 ---[1kΩ]---- B   NPN
                              E  (emitor)
                              |
   C3 GND --------------------+
```

Picioarele tranzistorului diferă de la model la model. Ține-l cu fața plată spre tine și picioarele în jos și citește de la stânga la dreapta: PN2222A / 2N2222A (TO-92) = **E B C**, BC337 = **C B E**.

### 4.2 Receptor IR (Bob și Eve) - la 3V3

Stația folosește modulul KY-022 (VS1838B demodulat, 38 kHz). Oricare variantă din tabel, **VCC-ul receptorului merge la 3V3**. Altfel ieșirea lui ar pune 5 V pe GPIO-ul C3.

| Variantă | VCC | GND | OUT / S / DO |
| --- | --- | --- | --- |
| VS1838B gol (dom negru, 3 pini; privit dinspre dom, picioarele în jos: OUT, GND, VCC) | 3V3 | GND | GPIO4 |
| Modul KY-022 (pini S, -, +) | + la 3V3 | - la GND | S la GPIO4 |
| FC-51 / TCRT5000 (PCB cu potențiometru albastru, VCC/GND/OUT) | 3V3 | GND | OUT la GPIO4 |

Opțional, pentru stabilitate: un condensator de 100 nF (sau 4.7 µF) între VCC și GND, lipit lângă receptor.

### 4.3 Ecranul lui Eve (Plusivo ESP32 + TFT 2.8" ILI9341 cu touch)

Eve nu are butoane: ID-ul echipei și reglajele (RETRIMITE, LUMINĂ, PAUZĂ) se aleg pe touch, iar ecranul arată fiecare bloc și flag-ul. Plusivo îl alimentează pe Eve, ca USB-ul lui Eve să rămână sigilat. Firmware: `make upload-screen PORT=...`.

**Ecran -> Plusivo** (14 pini pe ecran, slotul SD nu se leagă):

| Pin ecran | Pin Plusivo | Notă |
| --- | --- | --- |
| VCC | 3V3 | J1 deschis: 3V3 merge; dacă ecranul pâlpâie sau rămâne alb, mută pe 5V (doar cu J1 deschis) |
| GND | GND | |
| CS | P26 | |
| RESET | P25 | |
| DC | P33 | |
| SDI (MOSI) | P27 | Y cu T_DIN |
| SCK | P14 | Y cu T_CLK |
| LED | 3V3 | Y cu VCC; lumina de fundal mereu aprinsă |
| SDO (MISO) | **nelegat** | unele ILI9341 țin linia ocupată și strică touch-ul |
| T_CLK | P14 | |
| T_CS | P32 | |
| T_DIN | P27 | |
| T_DO | P35 | MISO-ul touch-ului (P35 e doar intrare, suficient) |
| T_IRQ | P34 | |

**Eve (C3) <-> Plusivo** (cu ambele USB-uri scoase):

| Eve | Plusivo | Notă |
| --- | --- | --- |
| 2 | P22 | Eve trimite rezultatele și flag-ul (RX pe Plusivo) |
| 3 | P23 | ecranul trimite ID-ul și reglajele (TX pe Plusivo) |
| GND | GND | obligatoriu, altfel UART-ul nu merge |
| 5V | 5V | Plusivo îl alimentează pe Eve. **Scoate firul ăsta înainte să bagi USB-ul în Eve** (reprogramare). |

**Atenție la GND pe Plusivo:** pinul **CMD** (chip-select-ul flash-ului) e lângă GND. Un fir de masă pus din greșeală pe CMD ține flash-ul selectat: Plusivo intră în buclă de reset (`csum err`, `invalid magic number 0x0`, `invalid header 0xffffffff`) doar cât timp Eve e alimentat. Verifică eticheta pinului, nu poziția.

### 4.4 Cine are ce

| Placă | IR TX (4.1) | IR RX (4.2) | Controale |
| --- | --- | --- | --- |
| Alice | da, spre tub | - | - |
| Bob | - | da, spre tub | - |
| Eve | da, orientat spre Bob | da, orientat spre Alice | ecranul (4.3) |

Cele 2 perechi IR ajung exact. Ia una de rezervă.

### 4.5 Tubul

```
  [Alice TX] =========== jumătatea A ===========+   +=========== jumătatea B =========== [Bob RX]
                                                |   |
                         fără Eve: manșon opac care unește A și B
                         cu Eve:   modulul Eve:  RX (spre A) | perete opac | TX (spre B)
```

- Tub PVC de 20-32 mm sau tub de carton căptușit cu bandă neagră. Fiecare jumătate are 20-30 cm.
- Capetele se închid opac în jurul LED-ului și al receptorului (bandă, dop de carton cu gaură).
- Modulul Eve are un **perete opac între RX și TX**. Altfel Eve se aude pe ea însăși.
- Primul test se face fără tub, cu LED-ul la ~10 cm de receptor. Tubul vine după ce merge.

