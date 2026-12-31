/* A pretend radio for Linux. There are two networks, "home" with the password
 * "password1", and "cafe" with none, and what ESP-NOW sends to everybody, or to
 * the board itself, comes back. Sockets are real, see sockets.c; there is no encryption. */
#include "net.h"
#include "radio.h"

#include <string.h>

static RadioChanged wifi_changed, espnow_changed;
static void *wifi_ctx, *espnow_ctx;
static uint32_t wifi_event, espnow_arrived, espnow_was_sent, mode;
static const char *trouble;
static bool joined, looking;
static const uint8_t own_mac[6] = {2, 0, 0, 0, 0, 1}, everybody[6] = {255, 255, 255, 255, 255, 255};
static const WifiNetwork networks[] = {{"home", {2, 0, 0, 0, 0, 9}, 6, -50, false}, {"cafe", {2, 0, 0, 0, 0, 10}, 11, -70, true}};

const char *net_prepare(void) { return NULL; }
void *tls_open(int fd, const char *host, const char **error) { (void)fd; (void)host; *error = "there is no encryption on this computer"; return NULL; }
int32_t tls_read(void *tls, void *bytes, size_t n, const char **error) { (void)tls; (void)bytes; (void)n; *error = ""; return NET_ERROR; }
int32_t tls_write(void *tls, const void *bytes, size_t n, const char **error) { (void)tls; (void)bytes; (void)n; *error = ""; return NET_ERROR; }
void tls_close(void *tls) { (void)tls; }

const char *wifi_mode(uint32_t m, RadioChanged changed, void *ctx, uint32_t event)
{
    mode = m;
    wifi_changed = changed;
    wifi_ctx = ctx;
    wifi_event = event;
    joined = joined && (m & WIFI_STATION);
    trouble = NULL;
    return NULL;
}
const char *wifi_join(const char *name, const char *password)
{
    if (!(mode & WIFI_STATION)) return "the WiFi is off";
    joined = !strcmp(name, "cafe") || (!strcmp(name, "home") && !strcmp(password, "password1"));
    trouble = joined ? NULL : !strcmp(name, "home") ? "the password is wrong" : "there is no network of this name";
    wifi_changed(wifi_ctx, wifi_event);
    return NULL;
}
const char *wifi_host(const char *name, const char *password, uint32_t channel) { (void)name; (void)password; (void)channel; return mode & WIFI_HOST ? NULL : "the WiFi is off"; }
const char *wifi_fix_address(const char *address, const char *mask, const char *gateway, const char *dns) { (void)address; (void)mask; (void)gateway; (void)dns; return mode & WIFI_STATION ? NULL : "the WiFi is off"; }
const char *wifi_leave(void) { joined = false; trouble = NULL; return NULL; }
const char *wifi_channel(uint32_t channel) { (void)channel; return mode ? NULL : "the WiFi is off"; }
WifiState wifi_state(const char **problem) { *problem = trouble; return !mode ? WIFI_IS_OFF : joined ? WIFI_IS_CONNECTED : trouble ? WIFI_IS_CONNECTING : WIFI_IS_IDLE; }
bool wifi_addresses(bool host, WifiAddresses *a)
{
    if (!(mode & (host ? WIFI_HOST : WIFI_STATION))) return false;
    *a = (WifiAddresses){.address = "127.0.0.1", .mask = "255.0.0.0", .gateway = "127.0.0.1", .dns = "127.0.0.1", .channel = 6, .strength = host ? 0 : -50};
    if (!host && !joined) memset(a, 0, sizeof *a);
    memcpy(a->mac, own_mac, 6);
    return true;
}
const char *wifi_scan(void)
{
    if (!(mode & WIFI_STATION)) return "the WiFi is off";
    looking = true;
    wifi_changed(wifi_ctx, wifi_event);
    return NULL;
}
int32_t wifi_found(void) { if (looking) { looking = false; return -1; } return 2; } /* so that somebody has to wait */
bool wifi_network(uint32_t index, WifiNetwork *n) { if (index > 1) return false; *n = networks[index]; return true; }

/* ---- */

static EspNowMessage waiting[4];
static uint32_t nwaiting, missed;
static uint8_t peers[4][6];
static uint32_t npeers;
static int taken;

const char *espnow_start(RadioChanged changed, void *ctx, uint32_t arrived, uint32_t sent)
{
    if (changed && !mode) return "the WiFi is off";
    espnow_changed = changed;
    espnow_ctx = ctx;
    espnow_arrived = arrived;
    espnow_was_sent = sent;
    nwaiting = npeers = missed = 0;
    return NULL;
}
static int peer_at(const uint8_t *mac)
{
    for (uint32_t i = 0; i < npeers; i++) if (!memcmp(peers[i], mac, 6)) return (int)i;
    return -1;
}
const char *espnow_peer(const uint8_t *mac, const uint8_t *key, bool add)
{
    (void)key;
    int i = peer_at(mac);
    if (!espnow_changed) return "ESP-NOW has not been started";
    if (!add && i >= 0) memmove(peers[i], peers[i + 1], (--npeers - (uint32_t)i) * 6);
    if (!add || i >= 0) return NULL;
    if (npeers == 4) return "there is no room for another board";
    memcpy(peers[npeers++], mac, 6);
    return NULL;
}
const char *espnow_send(const uint8_t *mac, const void *bytes, size_t n)
{
    if (!espnow_changed) return "ESP-NOW has not been started";
    if (peer_at(mac) < 0) return "this board has to be added first";
    bool all = !memcmp(mac, everybody, 6);
    taken = all || !memcmp(mac, own_mac, 6);
    if (taken && nwaiting == 4) missed++;
    else if (taken) {
        EspNowMessage *m = &waiting[nwaiting++];
        *m = (EspNowMessage){.strength = -40, .to_all = all, .size = (uint8_t)n};
        memcpy(m->from, own_mac, 6);
        memcpy(m->bytes, bytes, n);
        espnow_changed(espnow_ctx, espnow_arrived);
    }
    espnow_changed(espnow_ctx, espnow_was_sent);
    return NULL;
}
int espnow_sent(void) { return taken; }
bool espnow_receive(EspNowMessage *m, uint32_t *lost)
{
    if (!nwaiting) return false;
    *m = waiting[0];
    memmove(waiting, waiting + 1, --nwaiting * sizeof waiting[0]);
    *lost = missed;
    missed = 0;
    return true;
}
