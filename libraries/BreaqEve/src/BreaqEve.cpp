#include "BreaqEve.h"

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <string.h>

namespace eve {

static const uint8_t BROADCAST[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
static Role g_self;
static RecvHandler g_handler;
static uint16_t g_seq;
static QueueHandle_t g_queue;

const char *role_name(Role r) {
	switch (r) {
	case ROLE_ALICE: return "Alice";
	case ROLE_BOB: return "Bob";
	case ROLE_EVE: return "Eve";
	}
	return "?";
}

// Semnatura din core 3.3.x (IDF 5.5): esp_now_recv_info_t
static void on_recv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
	if (len < (int)sizeof(MsgHeader)) return;
	MsgHeader hdr;
	memcpy(&hdr, data, sizeof(hdr));
	if (hdr.magic != MAGIC || hdr.from == g_self) return;
	if (g_handler) {
		g_handler(hdr, data + sizeof(hdr), len - sizeof(hdr), info->src_addr);
		return;
	}
	if (!g_queue) return;
	Msg m;
	m.hdr = hdr;
	m.len = (uint8_t)min((size_t)(len - sizeof(hdr)), MAX_PAYLOAD);
	memcpy(m.payload, data + sizeof(hdr), m.len);
	xQueueSend(g_queue, &m, 0);  // coada plina: mesajul se pierde, ca pe aer
}

bool link_poll(Msg &m) { return g_queue && xQueueReceive(g_queue, &m, 0) == pdTRUE; }

bool link_begin(Role self, RecvHandler handler) {
	g_self = self;
	g_handler = handler;
	if (!handler && !g_queue) g_queue = xQueueCreate(16, sizeof(Msg));
	WiFi.mode(WIFI_STA);
	WiFi.disconnect();
	esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);
	if (esp_now_init() != ESP_OK) return false;
	esp_now_register_recv_cb(on_recv);
	esp_now_peer_info_t peer = {};
	memcpy(peer.peer_addr, BROADCAST, 6);
	peer.channel = WIFI_CHANNEL;
	peer.ifidx = WIFI_IF_STA;
	peer.encrypt = false;
	return esp_now_add_peer(&peer) == ESP_OK;
}

bool link_send(MsgType type, const void *payload, size_t len) {
	if (len > MAX_PAYLOAD) return false;
	uint8_t buf[sizeof(MsgHeader) + MAX_PAYLOAD];
	MsgHeader hdr = {MAGIC, type, g_self, g_seq++};
	memcpy(buf, &hdr, sizeof(hdr));
	if (len) memcpy(buf + sizeof(hdr), payload, len);
	return esp_now_send(BROADCAST, buf, sizeof(hdr) + len) == ESP_OK;
}

bool link_send_n(MsgType type, const void *payload, size_t len, uint8_t copies) {
	bool ok = false;
	for (uint8_t i = 0; i < copies; i++) {
		if (i) delay(5);
		ok |= link_send(type, payload, len);
	}
	return ok;
}

}  // namespace eve
