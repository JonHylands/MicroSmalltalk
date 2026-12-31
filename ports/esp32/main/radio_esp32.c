/* WiFi and ESP-NOW of the ESP32-S3, see radio.h. The work is done on core 0. */
#include "net.h"
#include "radio.h"
#include "start.h"

#include "esp_event.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "nvs_flash.h"

#include <stdio.h>
#include <string.h>

#define AGAIN 1000000 /* microseconds from one attempt to connect to the next */

static esp_netif_t *station_if, *host_if;
static RadioChanged changed;
static void *changed_ctx;
static uint32_t changed_event;
static uint32_t mode;
static bool shared; /* with Bluetooth */
static wifi_config_t wanted_network;
static volatile bool wanted, connected, looking;
static const char *volatile problem;
static esp_timer_handle_t retry;
static WifiNetwork networks[24];
static volatile int32_t nnetworks;

static const char *why(esp_err_t e)
{
    switch (e) {
    case ESP_OK: return NULL;
    case ESP_ERR_NO_MEM: return "there is no memory for the radio";
    case ESP_ERR_WIFI_NOT_INIT: case ESP_ERR_WIFI_NOT_STARTED: case ESP_ERR_WIFI_MODE: case ESP_ERR_WIFI_IF: return "the WiFi is off";
    case ESP_ERR_WIFI_STATE: case ESP_ERR_WIFI_CONN: return "the WiFi is busy connecting; try again later";
    default: return "the radio does not do this";
    }
}
static void tell(void) { if (changed) changed(changed_ctx, changed_event); }

/* NULL, or what is wrong. The radio keeps its calibration in nvs. */
const char *radio_storage(void)
{
    static bool done;
    if (done) return NULL;
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        e = nvs_flash_init();
    }
    done = e == ESP_OK;
    return done ? NULL : "the flash for the radio cannot be used";
}

const char *net_prepare(void)
{
    static bool done;
    if (done) return NULL;
    esp_err_t e = esp_netif_init();
    if (e == ESP_OK) e = esp_event_loop_create_default();
    if (e == ESP_ERR_INVALID_STATE) e = ESP_OK; /* there is one already */
    done = e == ESP_OK;
    return why(e);
}

/* ---- WiFi --------------------------------------------------------------- */

static void try_again(uint64_t microseconds)
{
    esp_timer_stop(retry);
    esp_timer_start_once(retry, microseconds);
}
static void try_now(void *arg)
{
    (void)arg;
    if (!wanted) return;
    if (looking || esp_wifi_set_config(WIFI_IF_STA, &wanted_network) != ESP_OK || esp_wifi_connect() != ESP_OK) try_again(AGAIN / 5);
}

static const char *reason(uint8_t r)
{
    switch (r) {
    case WIFI_REASON_NO_AP_FOUND: return "there is no network of this name";
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY: case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD: return "this network has other security; does it need a password?";
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD: return "the signal is too weak";
    case WIFI_REASON_AUTH_FAIL: case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT: case WIFI_REASON_HANDSHAKE_TIMEOUT: case WIFI_REASON_MIC_FAILURE: case WIFI_REASON_802_1X_AUTH_FAILED: return "the password is wrong, or the signal is weak";
    case WIFI_REASON_BEACON_TIMEOUT: return "the network is gone";
    case WIFI_REASON_ASSOC_TOOMANY: return "the network has no room for another";
    default: return "the network ended the connection";
    }
}

static void take_networks(void)
{
    uint16_t n = sizeof networks / sizeof networks[0];
    wifi_ap_record_t *found = calloc(n, sizeof *found);
    if (!found || esp_wifi_scan_get_ap_records(&n, found) != ESP_OK) n = 0;
    for (int i = 0; i < n; i++) {
        WifiNetwork *w = &networks[i];
        memcpy(w->name, found[i].ssid, sizeof w->name);
        w->name[sizeof w->name - 1] = 0;
        memcpy(w->mac, found[i].bssid, 6);
        w->channel = found[i].primary;
        w->strength = found[i].rssi;
        w->open = found[i].authmode == WIFI_AUTH_OPEN;
    }
    free(found);
    esp_wifi_clear_ap_list();
    nnetworks = n;
    looking = false;
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == IP_EVENT) {
        connected = id == IP_EVENT_STA_GOT_IP;
        if (connected) problem = NULL;
        else if (id != IP_EVENT_STA_LOST_IP) return;
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
        uint8_t r = ((wifi_event_sta_disconnected_t *)data)->reason;
        connected = false;
        if (wanted && r != WIFI_REASON_ASSOC_LEAVE) problem = reason(r);
        if (wanted && r != WIFI_REASON_ASSOC_LEAVE) try_again(AGAIN);
    } else if (id == WIFI_EVENT_SCAN_DONE) {
        if (!looking) return;
        take_networks();
    } else if (id != WIFI_EVENT_AP_STACONNECTED && id != WIFI_EVENT_AP_STADISCONNECTED) return;
    tell();
}

static const char *prepare(void)
{
    static bool done;
    if (done) return NULL;
    const char *error = net_prepare();
    if (!error) error = radio_storage();
    if (error) return error;
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    cfg.nvs_enable = false; /* passwords stay where the program keeps them */
    esp_err_t e = esp_wifi_init(&cfg);
    if (e != ESP_OK) return why(e);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    const esp_timer_create_args_t timer = {.callback = try_now, .name = "wifi"};
    if (!station_if) station_if = esp_netif_create_default_wifi_sta();
    if (!host_if) host_if = esp_netif_create_default_wifi_ap();
    if (!retry) esp_timer_create(&timer, &retry);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
    done = true;
    return NULL;
}

/* Not sleeping between beacons answers much faster, but Bluetooth needs those gaps. */
static void set_sleep(void) { esp_wifi_set_ps(shared ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE); }
void radio_share(bool with_bluetooth)
{
    shared = with_bluetooth;
    if (mode) set_sleep();
}

const char *wifi_mode(uint32_t m, RadioChanged c, void *ctx, uint32_t event)
{
    static const wifi_mode_t modes[] = {WIFI_MODE_NULL, WIFI_MODE_STA, WIFI_MODE_AP, WIFI_MODE_APSTA};
    if (!m && !mode) return NULL;
    const char *error = prepare();
    if (error) return error;
    changed_event = event;
    changed_ctx = ctx;
    changed = c;
    if (!(m & WIFI_STATION)) {
        wifi_leave();
        looking = false;
    }
    if (!m) {
        espnow_start(NULL, NULL, 0, 0);
        mode = 0;
        return why(esp_wifi_stop());
    }
    esp_err_t e = esp_wifi_set_mode(modes[m]);
    if (e == ESP_OK && !mode) e = esp_wifi_start();
    if (e != ESP_OK) return why(e);
    mode = m;
    set_sleep();
    return NULL;
}

const char *wifi_join(const char *name, const char *password)
{
    if (!(mode & WIFI_STATION)) return "the WiFi is off";
    wanted = false;
    esp_timer_stop(retry);
    wanted_network = (wifi_config_t){0};
    memcpy(wanted_network.sta.ssid, name, strlen(name)); /* 32 bytes, and no 0 is needed */
    memcpy(wanted_network.sta.password, password, strlen(password));
    wanted_network.sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA_PSK : WIFI_AUTH_OPEN;
    wanted_network.sta.pmf_cfg.capable = true;
    wanted_network.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    problem = NULL;
    connected = false;
    esp_wifi_disconnect();
    wanted = true;
    try_again(50000); /* it takes a moment to leave the one before */
    return NULL;
}
const char *wifi_fix_address(const char *address, const char *mask, const char *gateway, const char *dns)
{
    esp_netif_ip_info_t ip = {0};
    esp_netif_dns_info_t server = {.ip.type = ESP_IPADDR_TYPE_V4};
    if (!(mode & WIFI_STATION)) return "the WiFi is off";
    esp_netif_dhcpc_stop(station_if);
    if (!address) return why(esp_netif_dhcpc_start(station_if));
    if (esp_netif_str_to_ip4(address, &ip.ip) != ESP_OK || esp_netif_str_to_ip4(mask, &ip.netmask) != ESP_OK ||
        esp_netif_str_to_ip4(gateway, &ip.gw) != ESP_OK || esp_netif_str_to_ip4(dns, &server.ip.u_addr.ip4) != ESP_OK) return "this is not an address, such as 192.168.1.20";
    esp_err_t e = esp_netif_set_ip_info(station_if, &ip);
    if (e == ESP_OK) e = esp_netif_set_dns_info(station_if, ESP_NETIF_DNS_MAIN, &server);
    return why(e);
}
const char *wifi_leave(void)
{
    wanted = false;
    if (retry) esp_timer_stop(retry);
    if (mode & WIFI_STATION) esp_wifi_disconnect();
    connected = false;
    problem = NULL;
    return NULL;
}

const char *wifi_host(const char *name, const char *password, uint32_t channel)
{
    if (!(mode & WIFI_HOST)) return "the WiFi is off";
    wifi_config_t c = {0};
    memcpy(c.ap.ssid, name, strlen(name));
    c.ap.ssid_len = (uint8_t)strlen(name);
    memcpy(c.ap.password, password, strlen(password));
    c.ap.authmode = password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    c.ap.channel = (uint8_t)channel;
    c.ap.max_connection = 8;
    c.ap.beacon_interval = 100;
    return why(esp_wifi_set_config(WIFI_IF_AP, &c));
}

const char *wifi_channel(uint32_t channel)
{
    if (!mode) return "the WiFi is off";
    if (wanted) return "a network that is joined has its own channel";
    return why(esp_wifi_set_channel((uint8_t)channel, WIFI_SECOND_CHAN_NONE));
}

WifiState wifi_state(const char **p)
{
    *p = problem;
    return !mode ? WIFI_IS_OFF : connected ? WIFI_IS_CONNECTED : wanted ? WIFI_IS_CONNECTING : WIFI_IS_IDLE;
}

bool wifi_addresses(bool host, WifiAddresses *a)
{
    esp_netif_ip_info_t ip = {0};
    esp_netif_dns_info_t dns = {0};
    wifi_sta_list_t clients = {0};
    wifi_second_chan_t second;
    uint8_t channel = 0;
    int rssi = 0;
    *a = (WifiAddresses){0};
    if (!(mode & (host ? WIFI_HOST : WIFI_STATION))) return false;
    esp_netif_t *netif = host ? host_if : station_if;
    esp_netif_get_ip_info(netif, &ip);
    esp_netif_get_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns);
    esp_wifi_get_mac(host ? WIFI_IF_AP : WIFI_IF_STA, a->mac);
    esp_wifi_get_channel(&channel, &second);
    if (host) esp_wifi_ap_get_sta_list(&clients);
    else if (connected) esp_wifi_sta_get_rssi(&rssi);
    if (host || connected) {
        snprintf(a->address, sizeof a->address, IPSTR, IP2STR(&ip.ip));
        snprintf(a->mask, sizeof a->mask, IPSTR, IP2STR(&ip.netmask));
        snprintf(a->gateway, sizeof a->gateway, IPSTR, IP2STR(&ip.gw));
        snprintf(a->dns, sizeof a->dns, IPSTR, IP2STR(&dns.ip.u_addr.ip4));
    }
    a->channel = channel;
    a->clients = (uint32_t)clients.num;
    a->strength = rssi;
    return true;
}

const char *wifi_scan(void)
{
    if (!(mode & WIFI_STATION)) return "the WiFi is off";
    if (looking) return NULL;
    looking = true;
    nnetworks = 0;
    esp_err_t e = esp_wifi_scan_start(NULL, false);
    if (e != ESP_OK) looking = false;
    return why(e);
}
int32_t wifi_found(void) { return looking ? -1 : nnetworks; }
bool wifi_network(uint32_t index, WifiNetwork *n)
{
    if ((int32_t)index >= nnetworks) return false;
    *n = networks[index];
    return true;
}

/* ---- ESP-NOW ------------------------------------------------------------- */

static QueueHandle_t messages;
static uint32_t lost;
static volatile int sent;
static volatile bool espnow_on;
static RadioChanged arrived;
static void *arrived_ctx;
static uint32_t arrived_event, sent_event;

static void on_message(const esp_now_recv_info_t *info, const uint8_t *data, int n)
{
    static EspNowMessage m; /* only the task of the WiFi comes here */
    static const uint8_t everybody[6] = {255, 255, 255, 255, 255, 255};
    if (n < 1 || n > ESPNOW_MAX) return;
    memcpy(m.from, info->src_addr, 6);
    m.to_all = !memcmp(info->des_addr, everybody, 6);
    m.strength = (int8_t)info->rx_ctrl->rssi;
    m.size = (uint8_t)n;
    memcpy(m.bytes, data, (size_t)n);
    if (xQueueSend(messages, &m, 0) != pdTRUE) __atomic_fetch_add(&lost, 1, __ATOMIC_RELAXED);
    arrived(arrived_ctx, arrived_event);
}
static void on_sent(const esp_now_send_info_t *info, esp_now_send_status_t status)
{
    (void)info;
    sent = status == ESP_NOW_SEND_SUCCESS;
    arrived(arrived_ctx, sent_event);
}

static const char *why_not(esp_err_t e)
{
    switch (e) {
    case ESP_ERR_ESPNOW_NOT_INIT: return "ESP-NOW has not been started";
    case ESP_ERR_ESPNOW_NOT_FOUND: return "this board has to be added first";
    case ESP_ERR_ESPNOW_FULL: return "there is no room for another board";
    case ESP_ERR_ESPNOW_NO_MEM: return "too many messages are waiting to be sent";
    case ESP_ERR_ESPNOW_CHAN: return "this board is on another channel";
    default: return why(e);
    }
}

const char *espnow_start(RadioChanged c, void *ctx, uint32_t arrived_e, uint32_t sent_e)
{
    if (espnow_on) {
        espnow_on = false;
        esp_now_deinit();
    }
    if (!c) return NULL;
    if (!mode) return "the WiFi is off";
    if (!messages) messages = xQueueCreate(16, sizeof(EspNowMessage));
    if (!messages) return why(ESP_ERR_NO_MEM);
    xQueueReset(messages);
    lost = 0;
    sent = -1;
    arrived = c;
    arrived_ctx = ctx;
    arrived_event = arrived_e;
    sent_event = sent_e;
    esp_err_t e = esp_now_init();
    if (e == ESP_OK) e = esp_now_register_recv_cb(on_message);
    if (e == ESP_OK) e = esp_now_register_send_cb(on_sent);
    espnow_on = e == ESP_OK;
    return why_not(e);
}
const char *espnow_peer(const uint8_t *mac, const uint8_t *key, bool add)
{
    if (!espnow_on) return why_not(ESP_ERR_ESPNOW_NOT_INIT);
    if (!add) {
        esp_err_t e = esp_now_del_peer(mac);
        return e == ESP_ERR_ESPNOW_NOT_FOUND ? NULL : why_not(e);
    }
    esp_now_peer_info_t p = {.ifidx = mode & WIFI_STATION ? WIFI_IF_STA : WIFI_IF_AP, .encrypt = key != NULL};
    memcpy(p.peer_addr, mac, 6);
    if (key) memcpy(p.lmk, key, 16);
    return why_not(esp_now_is_peer_exist(mac) ? esp_now_mod_peer(&p) : esp_now_add_peer(&p));
}
const char *espnow_send(const uint8_t *mac, const void *bytes, size_t n)
{
    if (!espnow_on) return why_not(ESP_ERR_ESPNOW_NOT_INIT);
    sent = -1;
    return why_not(esp_now_send(mac, bytes, n));
}
int espnow_sent(void) { return sent; }
bool espnow_receive(EspNowMessage *m, uint32_t *missed)
{
    if (!messages || xQueueReceive(messages, m, 0) != pdTRUE) return false;
    *missed = __atomic_exchange_n(&lost, 0, __ATOMIC_RELAXED);
    return true;
}
