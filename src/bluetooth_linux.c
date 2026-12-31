/* Pretend Bluetooth for Linux: the only other board is this one itself. While it
 * advertises it finds itself, and it can connect to itself. That makes two connections: 1 is
 * the one who asks, and 2 is the one who is asked. */
#include "bluetooth.h"

#include <stdlib.h>
#include <string.h>

static BleTable table;
static struct { size_t size; uint8_t bytes[BLE_VALUE]; } values[BLE_CHARACTERISTICS];
static bool subscribed[BLE_CHARACTERISTICS];
static BleEvent queue[64];
static uint32_t nqueue, missed;
static BleChanged changed;
static void *changed_ctx;
static uint32_t changed_event;
static bool running, connected, advertising, connectable;
static uint8_t said[62];
static size_t nsaid;
static const uint8_t own[7] = {2, 0, 0, 0, 0, 1, 0};

static void add(BleKind kind, uint32_t connection, uint32_t handle, int32_t value, const void *bytes, size_t n)
{
    BleEvent e = {kind, connection, handle, value, n, NULL};
    if (nqueue == 64) { missed++; return; }
    if (n) memcpy(e.bytes = malloc(n), bytes, n);
    queue[nqueue++] = e;
    changed(changed_ctx, changed_event);
}
bool ble_next(BleEvent *e)
{
    if (!nqueue) return false;
    *e = queue[0];
    memmove(queue, queue + 1, --nqueue * sizeof queue[0]);
    return true;
}
uint32_t ble_lost(void) { uint32_t n = missed; missed = 0; return n; }

const char *ble_start(const char *name, const BleTable *t, BleChanged c, void *ctx, uint32_t event)
{
    (void)name;
    if (running) return "Bluetooth is running already";
    running = true;
    table = *t;
    changed = c;
    changed_ctx = ctx;
    changed_event = event;
    connected = advertising = false;
    memset(values, 0, sizeof values);
    memset(subscribed, 0, sizeof subscribed);
    add(BLE_IS_READY, 0, 0, 0, NULL, 0);
    return NULL;
}
void ble_stop(void)
{
    BleEvent e;
    running = false;
    while (ble_next(&e)) free(e.bytes);
}
bool ble_address(uint8_t *address) { memcpy(address, own, 7); return running; }

const char *ble_advertise(const uint8_t *data, size_t n, const uint8_t *more, size_t nmore, bool can_connect, uint32_t milliseconds)
{
    (void)milliseconds;
    if (!running) return "Bluetooth has not been started";
    advertising = data != NULL;
    connectable = can_connect;
    nsaid = n + nmore;
    if (data) memcpy(said, data, n);
    if (data) memcpy(said + n, more, nmore);
    return NULL;
}
const char *ble_scan(uint32_t milliseconds, bool active)
{
    uint8_t bytes[7 + sizeof said];
    (void)active;
    if (!running) return "Bluetooth has not been started";
    memcpy(bytes, own, 7);
    memcpy(bytes + 7, said, nsaid);
    if (milliseconds && advertising) add(BLE_FOUND, 0, connectable, -45, bytes, 7 + nsaid);
    add(BLE_SCANNED, 0, 0, 0, NULL, 0);
    return NULL;
}
const char *ble_connect(const uint8_t *address, uint32_t milliseconds)
{
    (void)milliseconds;
    if (!running) return "Bluetooth has not been started";
    if (connected) return "Bluetooth is busy with this already";
    if (!advertising || !connectable || memcmp(address, own, 6)) {
        add(BLE_NOT_CONNECTED, 0, 0, 13, NULL, 0);
        return NULL;
    }
    connected = true;
    advertising = false;
    add(BLE_CONNECTED, 2, 0, 0, own, 7);
    add(BLE_CONNECTED, 1, 1, 0, own, 7);
    return NULL;
}
const char *ble_disconnect(uint32_t connection)
{
    (void)connection;
    if (!connected) return NULL;
    connected = false;
    memset(subscribed, 0, sizeof subscribed);
    add(BLE_DISCONNECTED, 1, 0, 0, NULL, 0);
    add(BLE_DISCONNECTED, 2, 0, 0, NULL, 0);
    return NULL;
}
uint32_t ble_room(uint32_t connection) { return connected && (connection == 1 || connection == 2) ? 20 : 0; }

const char *ble_set(uint32_t i, const void *bytes, size_t n)
{
    if (!running || i >= table.ncharacteristics) return "there is no such characteristic";
    memcpy(values[i].bytes, bytes, n);
    values[i].size = n;
    return NULL;
}
/* Service s has handle 100 (s + 1), its characteristic i has 100 (s + 1) + 2 i + 1, and the descriptor is the next. */
static uint32_t handle_of(uint32_t i) { return 100u * (table.characteristics[i].service + 1u) + 2 * i + 1; }
static int number_of(uint32_t handle)
{
    for (uint32_t i = 0; i < table.ncharacteristics; i++) if (handle_of(i) == handle) return (int)i;
    return -1;
}
const char *ble_notify(uint32_t connection, uint32_t i, const void *bytes, size_t n, bool *full)
{
    static int turns;
    *full = false;
    if (!connected || connection != 2) return "there is no such connection";
    if (n > 20) return "this is longer than a packet";
    if (++turns % 5 == 0) { *full = true; return NULL; } /* so that somebody has to wait */
    add(BLE_NOTIFIED, 1, handle_of(i), 0, bytes, n);
    return NULL;
}
const char *ble_ask(BleAsk what, uint32_t connection, uint32_t handle, uint32_t last, const void *bytes, size_t n)
{
    static const uint8_t descriptor[2] = {0x02, 0x29};
    if (!connected || connection != 1) return "there is no such connection";
    int i = number_of(handle), d = number_of(handle - 1);
    switch (what) {
    case BLE_ASK_SERVICES:
        for (uint32_t s = 0; s < table.nservices; s++) add(BLE_ITEM, 1, 100 * (s + 1), (int32_t)(100 * (s + 1) + 99), table.services[s].bytes, table.services[s].size);
        break;
    case BLE_ASK_CHARACTERISTICS:
        for (uint32_t c = 0; c < table.ncharacteristics; c++)
            if (handle_of(c) >= handle && handle_of(c) <= last) add(BLE_ITEM, 1, handle_of(c), table.characteristics[c].flags, table.characteristics[c].id.bytes, table.characteristics[c].id.size);
        break;
    case BLE_ASK_DESCRIPTORS:
        if (i >= 0) add(BLE_ITEM, 1, handle + 1, 0, descriptor, 2);
        break;
    case BLE_ASK_VALUE:
        if (i < 0) add(BLE_ANSWERED, 1, 0, 257, NULL, 0);
        else add(BLE_ANSWERED, 1, 0, 0, values[i].bytes, values[i].size);
        return NULL;
    default:
        if (i >= 0) {
            ble_set((uint32_t)i, bytes, n);
            add(BLE_WRITTEN, 2, (uint32_t)i, 0, bytes, n);
        } else if (d >= 0) add(BLE_SUBSCRIBED, 2, (uint32_t)d, ((const uint8_t *)bytes)[0] != 0, NULL, 0);
        if (what == BLE_SEND) return NULL;
        add(BLE_ANSWERED, 1, 0, i < 0 && d < 0 ? 257 : 0, NULL, 0);
        return NULL;
    }
    add(BLE_ANSWERED, 1, 0, 0, NULL, 0);
    return NULL;
}
