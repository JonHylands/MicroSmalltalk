/* Bluetooth Low Energy: what a port with it provides. Everything that happens goes
 * into one queue; changed(ctx, event) is called, from anywhere, when there is something in it.
 * The firmware keeps the values of the characteristics of this board, so that others
 * can read them at any time. Answers that are const char * are NULL, or what is wrong. */
#ifndef MST_BLUETOOTH_H
#define MST_BLUETOOTH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BLE_SERVICES 8
#define BLE_CHARACTERISTICS 32 /* in all services together */
#define BLE_VALUE 512          /* the longest value */
#define BLE_CONNECTIONS 3

/* Two bytes or 16, the last one first, as they are sent */
typedef struct { uint8_t size, bytes[16]; } BleId;
/* The bits are those of the standard. */
enum { BLE_READ = 2, BLE_WRITE_ONLY = 4, BLE_WRITE = 8, BLE_NOTIFY = 16, BLE_INDICATE = 32 };
typedef struct { BleId id; uint8_t service, flags; } BleCharacteristic;
typedef struct {
    uint32_t nservices, ncharacteristics;
    BleId services[BLE_SERVICES];
    BleCharacteristic characteristics[BLE_CHARACTERISTICS]; /* those of a service together, in its order */
} BleTable;

typedef enum {
    BLE_IS_READY,     /* after ble_start */
    BLE_CONNECTED,    /* handle: 1 if this board asked for it; bytes: address */
    BLE_NOT_CONNECTED,/* it did not work */
    BLE_DISCONNECTED,
    BLE_WRITTEN,      /* handle: number of the characteristic, from 0; bytes: what somebody wrote */
    BLE_SUBSCRIBED,   /* the same; value: whether they want to be notified */
    BLE_FOUND,        /* value: strength; handle: 1 if it can be connected to; bytes: address, then what it says */
    BLE_SCANNED,      /* the search is over */
    BLE_NOTIFIED,     /* handle: of the other board; bytes: the new value */
    BLE_ITEM,         /* one of what was asked for; handle; value: the last handle, or the flags; bytes: id */
    BLE_ANSWERED,     /* value: 0, or an error; bytes: what was read */
    BLE_KINDS
} BleKind;
typedef struct { BleKind kind; uint32_t connection, handle; int32_t value; size_t size; uint8_t *bytes; } BleEvent;

typedef void (*BleChanged)(void *ctx, uint32_t event);
const char *ble_start(const char *name, const BleTable *table, BleChanged changed, void *ctx, uint32_t event);
void ble_stop(void);
bool ble_next(BleEvent *e); /* its bytes have to be given to free */
uint32_t ble_lost(void);    /* how many events there was no room for, since the last time */
bool ble_address(uint8_t *address); /* 7 bytes, the last is its kind */

/* data and more: at most 31 bytes; data NULL: stop */
const char *ble_advertise(const uint8_t *data, size_t n, const uint8_t *more, size_t nmore, bool connectable, uint32_t milliseconds);
const char *ble_scan(uint32_t milliseconds, bool active); /* 0: stop */
const char *ble_connect(const uint8_t *address, uint32_t milliseconds);
const char *ble_disconnect(uint32_t connection);
/* For characteristics of this board */
const char *ble_set(uint32_t characteristic, const void *bytes, size_t n);
const char *ble_notify(uint32_t connection, uint32_t characteristic, const void *bytes, size_t n, bool *full);
/* What to do with the other board. Items and one answer follow, except for BLE_SEND. */
typedef enum { BLE_ASK_SERVICES, BLE_ASK_CHARACTERISTICS, BLE_ASK_DESCRIPTORS, BLE_ASK_VALUE, BLE_ASK_TO_WRITE, BLE_SEND, BLE_ASK_KINDS } BleAsk;
const char *ble_ask(BleAsk what, uint32_t connection, uint32_t handle, uint32_t last, const void *bytes, size_t n);
uint32_t ble_room(uint32_t connection); /* bytes in a single packet, 0: there is no such connection */

#endif
