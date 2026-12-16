// Cod comun Eve's Dilemma: pinout ESP32-C3 Super Mini si canalul clasic
// (ESP-NOW broadcast, public: il aud toti, inclusiv Eve).
#pragma once
#include <Arduino.h>

namespace eve {

// Pinout identic pe toate trei placile (docs/breaq-spec.md, Statia 3)
const uint8_t PIN_IR_TX = 1;    // DAT-ul modulului KY-005 pe Eve (Alice il muta pe GPIO4)
const uint8_t PIN_IR_RX = 4;    // iesire receptor, Bob + Eve
const uint8_t PIN_BASIS = 3;    // switch baza Z/X, INPUT_PULLUP
// Eve <-> ecranul Plusivo (UART1, 115200): ID echipa si modul vin de pe touch, rezultatele si flag-ul pleaca
// spre ecran. Flag-ul nu trece niciodata pe ESP-NOW.
const uint8_t PIN_SCREEN_TX = 2;  // spre GPIO22 (RX) pe Plusivo; strapping, dar UART TX sta pe HIGH
const uint8_t PIN_SCREEN_RX = 3;  // de la GPIO23 (TX) pe Plusivo
const uint8_t PIN_LED = 8;      // LED onboard, activ LOW

const uint8_t WIFI_CHANNEL = 1;

enum Role : uint8_t { ROLE_ALICE = 1, ROLE_BOB = 2, ROLE_EVE = 3 };

enum MsgType : uint8_t {
	MSG_HELLO = 1,        // heartbeat
	MSG_BLOCK_START = 2,  // Alice: incepe un bloc BB84 (bb84.h)
	MSG_BLOCK_END = 3,    // Alice: a trimis toate pulsurile
	MSG_BOB_REPORT = 4,   // Bob: ce a detectat si in ce baze
	MSG_SIFT = 5,         // Alice: pozitiile pastrate + esantionul sacrificat
	MSG_VERDICT = 6,      // Bob: QBER si OK / ABORT
	MSG_CIPHER = 7,       // Alice: AES-CTR(cheie, flag)
	MSG_TEAM_ID = 8,      // Eve -> Alice: ID-ul echipei (01-99)
	MSG_PROGRESS = 9,     // Bob: ce a detectat pana acum (public, ca la sifting)
};

const uint8_t MAGIC = 0xB4;

struct __attribute__((packed)) MsgHeader {
	uint8_t magic;
	uint8_t type;
	uint8_t from;    // Role
	uint16_t seq;
};

const size_t MAX_PAYLOAD = 250 - sizeof(MsgHeader);  // limita ESP-NOW v1

typedef void (*RecvHandler)(const MsgHeader &hdr, const uint8_t *payload, size_t len, const uint8_t *mac);

// Mesaj primit, pentru link_poll()
struct Msg {
	MsgHeader hdr;
	uint8_t len;
	uint8_t payload[MAX_PAYLOAD];
};

const char *role_name(Role r);

// Porneste Wi-Fi STA pe WIFI_CHANNEL, ESP-NOW si peer-ul broadcast. Cu handler == nullptr,
// mesajele intra intr-o coada citita cu link_poll() din loop() (callback-ul ruleaza in task-ul WiFi).
bool link_begin(Role self, RecvHandler handler);
bool link_poll(Msg &m);

// Trimite broadcast; payload poate fi nullptr daca len == 0.
bool link_send(MsgType type, const void *payload, size_t len);
// Broadcast-ul nu are ACK: trimite de mai multe ori, receptorul ignora duplicatele.
const uint8_t LINK_COPIES = 3;
bool link_send_n(MsgType type, const void *payload, size_t len, uint8_t copies = LINK_COPIES);

}  // namespace eve

#include "ir_phy.h"
#include "bb84.h"
