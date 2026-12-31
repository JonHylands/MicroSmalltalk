/* WiFi and ESP-NOW: what a port with a radio provides. Answers that are const char *
 * are NULL, or what is wrong. */
#ifndef MST_RADIO_H
#define MST_RADIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- WiFi. changed(ctx, event) is called, from anywhere, when something of this is new. */
enum { WIFI_STATION = 1, WIFI_HOST = 2 }; /* or both, or 0 */
typedef void (*RadioChanged)(void *ctx, uint32_t event);
const char *wifi_mode(uint32_t mode, RadioChanged changed, void *ctx, uint32_t event);
const char *wifi_join(const char *name, const char *password); /* and join again whenever it is lost */
const char *wifi_host(const char *name, const char *password, uint32_t channel);
const char *wifi_leave(void);
/* As a station, for the next time it joins: use these addresses. address NULL: ask the network */
const char *wifi_fix_address(const char *address, const char *mask, const char *gateway, const char *dns);
const char *wifi_channel(uint32_t channel);
typedef enum { WIFI_IS_OFF, WIFI_IS_IDLE, WIFI_IS_CONNECTING, WIFI_IS_CONNECTED } WifiState;
WifiState wifi_state(const char **problem); /* why it is not connected, or NULL */
typedef struct {
    char address[16], mask[16], gateway[16], dns[16];
    uint8_t mac[6];
    uint32_t channel, clients;
    int32_t strength; /* dBm, or 0 */
} WifiAddresses;
bool wifi_addresses(bool host, WifiAddresses *a);
typedef struct { char name[33]; uint8_t mac[6]; uint8_t channel; int8_t strength; bool open; } WifiNetwork;
const char *wifi_scan(void);
int32_t wifi_found(void); /* how many, or -1: still looking */
bool wifi_network(uint32_t index, WifiNetwork *n);

/* ---- ESP-NOW: short messages between boards, without a network */
#define ESPNOW_MAX 250
typedef struct { uint8_t from[6]; int8_t strength; bool to_all; uint8_t size, bytes[ESPNOW_MAX]; } EspNowMessage;
/* arrived: a message; sent: the last one is on its way, or was not taken */
const char *espnow_start(RadioChanged changed, void *ctx, uint32_t arrived, uint32_t sent); /* NULL: stop */
const char *espnow_peer(const uint8_t *mac, const uint8_t *key, bool add); /* key: 16 bytes, or NULL */
const char *espnow_send(const uint8_t *mac, const void *bytes, size_t n);
int espnow_sent(void); /* -1: not yet; 0: nobody took it; 1 */
bool espnow_receive(EspNowMessage *m, uint32_t *lost); /* lost: how many there was no room for, since the last time */

#endif
