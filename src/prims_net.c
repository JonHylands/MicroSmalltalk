/* The primitives for sockets and radio. Boards without a network have none of this
 * but the names, so that all share one image of the base classes. */
#include "prims.h"

#ifdef MST_NETWORK
#include "net.h"
#include "radio.h"
#include "bluetooth.h"

#include <stdlib.h>
#include <string.h>

_Static_assert(EVENT_SOCKETS + 2 * NET_SOCKETS <= EVENT_WIFI && EVENT_LAST < MAX_EVENTS, "an event for each");

static bool int_arg(VM *vm, oop o, int32_t low, int32_t high, const char *why, int32_t *n)
{
    if (!is_int(o) || oop_int(o) < low || oop_int(o) > high) FAIL(why);
    *n = oop_int(o);
    return true;
}
static bool is_bytes(const VM *vm, oop o) { return is_obj(o) && om_format(vm, o) == FMT_BYTES; }
static bool is_array(VM *vm, oop o) { return class_of(vm, o) == vm->cls[C_Array]; }
/* A copy that ends with 0 */
static bool text_arg(VM *vm, oop o, char *text, size_t size, const char *why)
{
    if (!is_bytes(vm, o) || om_size(vm, o) >= size || memchr(om_bytes(vm, o), 0, om_size(vm, o))) FAIL(why);
    memcpy(text, om_bytes(vm, o), om_size(vm, o));
    text[om_size(vm, o)] = 0;
    return true;
}
static bool semaphore_arg(VM *vm, oop o) { if (class_of(vm, o) != vm->cls[C_Semaphore]) FAIL("expected a Semaphore"); return true; }
static oop text_oop(VM *vm, const char *s) { return new_string(vm, C_String, s, (uint32_t)strlen(s)); }
static oop bytes_oop(VM *vm, const void *bytes, size_t n) { return new_string(vm, C_ByteArray, bytes, (uint32_t)n); }

/* An Array on the stack, to be filled one after the other: making each may collect. */
static oop begin_array(VM *vm, uint32_t n)
{
    oop a = om_alloc(vm, vm->cls[C_Array], FMT_POINTERS, n);
    push(vm, a);
    return a;
}
static void fill(VM *vm, uint32_t i, oop value) { om_store(vm, vm->stack[vm->sp - 1], i, value); }
static oop end_array(VM *vm) { return vm->stack[--vm->sp]; }

/* ---- Sockets --------------------------------------------------------------- */

static void socket_ready(void *vm, uint32_t event) { vm_event(vm, EVENT_SOCKETS + event); }
static bool socket_arg(VM *vm, oop o, uint32_t *n)
{
    int32_t i;
    if (!int_arg(vm, o, 0, NET_SOCKETS - 1, "this socket is not open", &i)) return false;
    *n = (uint32_t)i;
    return true;
}
static void set_signals(VM *vm, uint32_t n, oop readable, oop writable)
{
    vm->event_semaphores[EVENT_SOCKETS + 2 * n] = readable;
    vm->event_semaphores[EVENT_SOCKETS + 2 * n + 1] = writable;
}

NET_PRIM(p_socketOpen) /* {kind. host or nil. port}, readable, writable -> number */
{
    char host[NET_HOST + 1];
    int32_t kind, port;
    uint32_t n = 0;
    if (class_of(vm, args[1]) != vm->cls[C_Array] || om_size(vm, args[1]) != 3) FAIL("this does not describe a connection");
    oop name = om_get(vm, args[1], 1);
    if (!int_arg(vm, om_get(vm, args[1], 0), 0, NET_KINDS - 1, "there is no such kind of socket", &kind)) return false;
    if (!int_arg(vm, om_get(vm, args[1], 2), 0, 65535, "a port is 0 to 65535", &port)) return false;
    if (name != OOP_NIL && !text_arg(vm, name, host, sizeof host, "the host must be a String of at most 127 characters")) return false;
    if (!semaphore_arg(vm, args[2]) || !semaphore_arg(vm, args[3])) return false;
    const char *error;
    if (name != OOP_NIL && kind == NET_UDP && !strncmp(host, "group ", 6)) error = net_udp((uint16_t)port, host + 6, socket_ready, vm, &n);
    else if (name != OOP_NIL) error = net_connect((NetKind)kind, host, (uint16_t)port, socket_ready, vm, &n);
    else if (kind == NET_UDP) error = net_udp((uint16_t)port, NULL, socket_ready, vm, &n);
    else if (kind == NET_TCP) error = net_listen((uint16_t)port, socket_ready, vm, &n);
    else error = "this kind of socket needs a host";
    if (error) RAISE(C_DeviceError, error);
    set_signals(vm, n, args[2], args[3]);
    ANSWER(int_oop((int32_t)n));
}
NET_PRIM(p_socketAccept) /* listener, readable, writable -> number, or nil if nobody is there */
{
    uint32_t listener, n;
    const char *error;
    if (!socket_arg(vm, args[1], &listener) || !semaphore_arg(vm, args[2]) || !semaphore_arg(vm, args[3])) return false;
    if (!net_accept(listener, &n, &error)) {
        if (error) RAISE(C_DeviceError, error);
        ANSWER(OOP_NIL);
    }
    set_signals(vm, n, args[2], args[3]);
    ANSWER(int_oop((int32_t)n));
}
NET_PRIM(p_socketState) /* whether it is open, or nil while it is connecting */
{
    uint32_t n;
    const char *error;
    if (!socket_arg(vm, args[1], &n)) return false;
    NetState state = net_state(n, &error);
    if (state == NET_FAILED) RAISE(C_DeviceError, error);
    ANSWER(state == NET_BUSY ? OOP_NIL : bool_oop(state == NET_OPEN));
}

static uint8_t packet[2048]; /* on its way from or to the heap */

NET_PRIM(p_socketRead) /* number, count -> bytes, none at the end, or nil if there is nothing yet */
{
    uint32_t n;
    int32_t count;
    const char *error;
    if (!socket_arg(vm, args[1], &n) || !int_arg(vm, args[2], 1, INT_MAX_ST, "count must be positive", &count)) return false;
    int32_t got = net_read(n, packet, (size_t)count < sizeof packet ? (size_t)count : sizeof packet, &error);
    if (got == NET_ERROR) RAISE(C_DeviceError, error);
    ANSWER(got == NET_WAIT ? OOP_NIL : bytes_oop(vm, packet, (size_t)got));
}
NET_PRIM(p_socketWrite) /* number, bytes, index of the first -> how many there was room for */
{
    uint32_t n;
    int32_t from;
    const char *error;
    if (!socket_arg(vm, args[1], &n)) return false;
    if (!is_bytes(vm, args[2])) FAIL("expected a ByteArray or String");
    int32_t size = (int32_t)om_size(vm, args[2]);
    if (!int_arg(vm, args[3], 1, size + 1, "index out of bounds", &from)) return false;
    if (from > size) ANSWER(int_oop(0));
    int32_t sent = net_write(n, om_bytes(vm, args[2]) + from - 1, (size_t)(size - from + 1), &error);
    if (sent == NET_ERROR) RAISE(C_DeviceError, error);
    ANSWER(int_oop(sent == NET_WAIT ? 0 : sent));
}
NET_PRIM(p_socketReceive) /* number -> {bytes. address. port}, or nil if there is nothing yet */
{
    uint32_t n;
    uint16_t port = 0;
    char from[NET_ADDRESS];
    const char *error;
    if (!socket_arg(vm, args[1], &n)) return false;
    int32_t got = net_receive(n, packet, sizeof packet, from, &port, &error);
    if (got == NET_ERROR) RAISE(C_DeviceError, error);
    if (got == NET_WAIT) ANSWER(OOP_NIL);
    begin_array(vm, 3);
    fill(vm, 0, bytes_oop(vm, packet, (size_t)got));
    fill(vm, 1, text_oop(vm, from));
    fill(vm, 2, int_oop(port));
    ANSWER(end_array(vm));
}
NET_PRIM(p_socketSend) /* number, bytes, address, port -> false if there is no room yet */
{
    uint32_t n;
    int32_t port;
    char to[NET_ADDRESS];
    const char *error;
    if (!socket_arg(vm, args[1], &n)) return false;
    if (!is_bytes(vm, args[2])) FAIL("expected a ByteArray or String");
    if (!text_arg(vm, args[3], to, sizeof to, "expected an address, such as '192.168.1.20'")) return false;
    if (!int_arg(vm, args[4], 1, 65535, "a port is 1 to 65535", &port)) return false;
    int32_t sent = net_send(n, om_bytes(vm, args[2]), om_size(vm, args[2]), to, (uint16_t)port, &error);
    if (sent == NET_ERROR) RAISE(C_DeviceError, error);
    ANSWER(bool_oop(sent != NET_WAIT));
}
NET_PRIM(p_socketEnds) /* number -> {own port. address of the other end. its port} */
{
    uint32_t n;
    uint16_t port, other_port;
    char other[NET_ADDRESS];
    if (!socket_arg(vm, args[1], &n)) return false;
    if (!net_ends(n, &port, other, &other_port)) RAISE(C_DeviceError, "this socket is not open");
    begin_array(vm, 3);
    fill(vm, 0, int_oop(port));
    fill(vm, 1, text_oop(vm, other));
    fill(vm, 2, int_oop(other_port));
    ANSWER(end_array(vm));
}
NET_PRIM(p_socketClose)
{
    uint32_t n;
    if (!socket_arg(vm, args[1], &n)) return false;
    net_close(n);
    set_signals(vm, n, OOP_NONE, OOP_NONE);
    ANSWER(args[0]);
}

/* ---- WiFi --------------------------------------------------------------------- */

static bool done(VM *vm, const oop *args, oop *result, const char *error)
{
    if (error) RAISE(C_DeviceError, error);
    ANSWER(args[0]);
}
#define WIFI_NAME "the name of a network has 1 to 32 characters"
#define WIFI_PASSWORD "the password of a network has 8 to 63 characters, or is nil"
static bool password_arg(VM *vm, oop o, char *password)
{
    password[0] = 0;
    if (o == OOP_NIL) return true;
    if (!text_arg(vm, o, password, 64, WIFI_PASSWORD)) return false;
    if (strlen(password) < 8) FAIL(WIFI_PASSWORD);
    return true;
}
NET_PRIM(p_wifiMode) /* 0 off, 1 station, 2 host, 3 both; semaphore for changes */
{
    int32_t mode;
    if (!int_arg(vm, args[1], 0, 3, "there is no such mode", &mode) || !semaphore_arg(vm, args[2])) return false;
    vm->event_semaphores[EVENT_WIFI] = args[2];
    return done(vm, args, result, wifi_mode((uint32_t)mode, vm_event, vm, EVENT_WIFI));
}
NET_PRIM(p_wifiJoin)
{
    char name[33], password[64];
    if (!text_arg(vm, args[1], name, sizeof name, WIFI_NAME) || !password_arg(vm, args[2], password)) return false;
    if (!name[0]) FAIL(WIFI_NAME);
    return done(vm, args, result, wifi_join(name, password));
}
NET_PRIM(p_wifiHost)
{
    char name[33], password[64];
    int32_t channel;
    if (!text_arg(vm, args[1], name, sizeof name, WIFI_NAME) || !password_arg(vm, args[2], password)) return false;
    if (!name[0]) FAIL(WIFI_NAME);
    if (!int_arg(vm, args[3], 1, 13, "a channel is 1 to 13", &channel)) return false;
    return done(vm, args, result, wifi_host(name, password, (uint32_t)channel));
}
NET_PRIM(p_wifiFixAddress) /* {address. mask. gateway. dns}, or nil */
{
    char text[4][16];
    if (args[1] == OOP_NIL) return done(vm, args, result, wifi_fix_address(NULL, NULL, NULL, NULL));
    if (!is_array(vm, args[1]) || om_size(vm, args[1]) != 4) FAIL("expected an Array with four addresses");
    for (uint32_t i = 0; i < 4; i++)
        if (!text_arg(vm, om_get(vm, args[1], i), text[i], sizeof text[i], "expected an address, such as '192.168.1.20'")) return false;
    return done(vm, args, result, wifi_fix_address(text[0], text[1], text[2], text[3]));
}
NET_PRIM(p_wifiLeave) { return done(vm, args, result, wifi_leave()); }
NET_PRIM(p_wifiChannel)
{
    int32_t channel;
    if (!int_arg(vm, args[1], 1, 13, "a channel is 1 to 13", &channel)) return false;
    return done(vm, args, result, wifi_channel((uint32_t)channel));
}
NET_PRIM(p_wifiState)
{
    static const char *const names[] = {"off", "idle", "connecting", "connected"};
    const char *problem;
    (void)args;
    ANSWER(intern_z(vm, names[wifi_state(&problem)]));
}
NET_PRIM(p_wifiProblem) /* a String, or nil */
{
    const char *problem = NULL;
    (void)args;
    wifi_state(&problem);
    ANSWER(problem ? text_oop(vm, problem) : OOP_NIL);
}
NET_PRIM(p_wifiAddresses) /* whether as host -> {address. mask. gateway. dns. mac. channel. clients. strength}, or nil */
{
    WifiAddresses a;
    if (!wifi_addresses(args[1] == OOP_TRUE, &a)) ANSWER(OOP_NIL);
    begin_array(vm, 8);
    fill(vm, 0, text_oop(vm, a.address));
    fill(vm, 1, text_oop(vm, a.mask));
    fill(vm, 2, text_oop(vm, a.gateway));
    fill(vm, 3, text_oop(vm, a.dns));
    fill(vm, 4, bytes_oop(vm, a.mac, 6));
    fill(vm, 5, int_oop((int32_t)a.channel));
    fill(vm, 6, int_oop((int32_t)a.clients));
    fill(vm, 7, int_oop(a.strength));
    ANSWER(end_array(vm));
}
NET_PRIM(p_wifiScan) { return done(vm, args, result, wifi_scan()); }
NET_PRIM(p_wifiFound) /* an Array of {name. strength. channel. is it open. mac}, or nil while it is looking */
{
    (void)args;
    int32_t n = wifi_found();
    if (n < 0) ANSWER(OOP_NIL);
    begin_array(vm, (uint32_t)n);
    for (int32_t i = 0; i < n; i++) {
        WifiNetwork w = {0};
        wifi_network((uint32_t)i, &w);
        begin_array(vm, 5);
        fill(vm, 0, text_oop(vm, w.name));
        fill(vm, 1, int_oop(w.strength));
        fill(vm, 2, int_oop(w.channel));
        fill(vm, 3, bool_oop(w.open));
        fill(vm, 4, bytes_oop(vm, w.mac, 6));
        oop one = end_array(vm);
        fill(vm, (uint32_t)i, one);
    }
    ANSWER(end_array(vm));
}

/* ---- ESP-NOW -------------------------------------------------------------------- */

static bool mac_arg(VM *vm, oop o, uint8_t *mac)
{
    if (!is_bytes(vm, o) || om_size(vm, o) != 6) FAIL("the address of a board is a ByteArray with 6 bytes");
    memcpy(mac, om_bytes(vm, o), 6);
    return true;
}
NET_PRIM(p_espNowStart) /* semaphore for what arrives, semaphore for what is sent; or nil, nil to stop */
{
    if (args[1] == OOP_NIL) {
        const char *error = espnow_start(NULL, NULL, 0, 0);
        vm->event_semaphores[EVENT_ESPNOW] = vm->event_semaphores[EVENT_ESPNOW + 1] = OOP_NONE;
        return done(vm, args, result, error);
    }
    if (!semaphore_arg(vm, args[1]) || !semaphore_arg(vm, args[2])) return false;
    vm->event_semaphores[EVENT_ESPNOW] = args[1];
    vm->event_semaphores[EVENT_ESPNOW + 1] = args[2];
    return done(vm, args, result, espnow_start(vm_event, vm, EVENT_ESPNOW, EVENT_ESPNOW + 1));
}
NET_PRIM(p_espNowPeer) /* mac, key or nil, whether to add it */
{
    uint8_t mac[6], key[16];
    if (!mac_arg(vm, args[1], mac)) return false;
    if (args[2] != OOP_NIL) {
        if (!is_bytes(vm, args[2]) || om_size(vm, args[2]) != sizeof key) FAIL("a key has 16 bytes");
        memcpy(key, om_bytes(vm, args[2]), sizeof key);
    }
    return done(vm, args, result, espnow_peer(mac, args[2] == OOP_NIL ? NULL : key, args[3] == OOP_TRUE));
}
NET_PRIM(p_espNowSend) /* bytes, mac */
{
    uint8_t mac[6];
    if (!is_bytes(vm, args[1])) FAIL("expected a ByteArray or String");
    if (!om_size(vm, args[1]) || om_size(vm, args[1]) > ESPNOW_MAX) FAIL("a message has 1 to 250 bytes");
    if (!mac_arg(vm, args[2], mac)) return false;
    return done(vm, args, result, espnow_send(mac, om_bytes(vm, args[1]), om_size(vm, args[1])));
}
NET_PRIM(p_espNowSent) /* whether the last one was taken, or nil if that is not known yet */
{
    (void)vm;
    (void)args;
    int sent = espnow_sent();
    ANSWER(sent < 0 ? OOP_NIL : bool_oop(sent));
}
NET_PRIM(p_espNowReceive) /* {bytes. mac. strength. whether it was for all. how many were lost before it}, or nil */
{
    static EspNowMessage m;
    uint32_t lost = 0;
    (void)args;
    if (!espnow_receive(&m, &lost)) ANSWER(OOP_NIL);
    begin_array(vm, 5);
    fill(vm, 0, bytes_oop(vm, m.bytes, m.size));
    fill(vm, 1, bytes_oop(vm, m.from, 6));
    fill(vm, 2, int_oop(m.strength));
    fill(vm, 3, bool_oop(m.to_all));
    fill(vm, 4, int_oop((int32_t)lost));
    ANSWER(end_array(vm));
}

/* ---- Bluetooth ------------------------------------------------------------------- */

static bool id_arg(VM *vm, oop o, BleId *id)
{
    if (!is_bytes(vm, o) || (om_size(vm, o) != 2 && om_size(vm, o) != 16)) FAIL("a Bluetooth id has 2 or 16 bytes");
    id->size = (uint8_t)om_size(vm, o);
    memcpy(id->bytes, om_bytes(vm, o), id->size);
    return true;
}

NET_PRIM(p_bleStart) /* name, {{service id. {{id. flags}. ...}}. ...}, semaphore */
{
    static BleTable t;
    char name[32];
    int32_t flags;
    t = (BleTable){0};
    if (!text_arg(vm, args[1], name, sizeof name, "the name must be a String of at most 31 characters")) return false;
    if (!is_array(vm, args[2]) || !semaphore_arg(vm, args[3])) FAIL("this does not describe services");
    if (om_size(vm, args[2]) > BLE_SERVICES) FAIL("no more than 8 services are possible");
    for (uint32_t s = 0; s < om_size(vm, args[2]); s++) {
        oop service = om_get(vm, args[2], s);
        if (!is_array(vm, service) || om_size(vm, service) != 2 || !is_array(vm, om_get(vm, service, 1))) FAIL("this does not describe services");
        if (!id_arg(vm, om_get(vm, service, 0), &t.services[t.nservices++])) return false;
        oop all = om_get(vm, service, 1);
        for (uint32_t i = 0; i < om_size(vm, all); i++) {
            oop one = om_get(vm, all, i);
            if (t.ncharacteristics == BLE_CHARACTERISTICS) FAIL("no more than 32 characteristics are possible");
            BleCharacteristic *c = &t.characteristics[t.ncharacteristics++];
            if (!is_array(vm, one) || om_size(vm, one) != 2 || !id_arg(vm, om_get(vm, one, 0), &c->id)) FAIL("this does not describe services");
            if (!int_arg(vm, om_get(vm, one, 1), 1, 62, "a characteristic has to do something", &flags)) return false;
            c->flags = (uint8_t)flags;
            c->service = (uint8_t)s;
        }
    }
    vm->event_semaphores[EVENT_BLUETOOTH] = args[3];
    return done(vm, args, result, ble_start(name, &t, vm_event, vm, EVENT_BLUETOOTH));
}
NET_PRIM(p_bleStop) { ble_stop(); vm->event_semaphores[EVENT_BLUETOOTH] = OOP_NONE; ANSWER(args[0]); }
NET_PRIM(p_bleNext) /* {what. connection. handle. value. bytes. how many were lost before it}, or nil */
{
    static const char *const names[BLE_KINDS] = {"ready", "connected", "notConnected", "disconnected", "written", "subscribed", "found", "scanned", "notified", "item", "answered"};
    static uint8_t bytes[BLE_VALUE + 8]; /* so that running out of memory cannot lose the ones of the event */
    BleEvent e;
    (void)args;
    if (!ble_next(&e)) ANSWER(OOP_NIL);
    if (e.size > sizeof bytes) e.size = sizeof bytes;
    if (e.size) memcpy(bytes, e.bytes, e.size);
    free(e.bytes);
    begin_array(vm, 6);
    fill(vm, 0, intern_z(vm, names[e.kind]));
    fill(vm, 1, int_oop((int32_t)e.connection));
    fill(vm, 2, int_oop((int32_t)e.handle));
    fill(vm, 3, int_oop(e.value));
    fill(vm, 4, bytes_oop(vm, bytes, e.size));
    fill(vm, 5, int_oop((int32_t)ble_lost()));
    ANSWER(end_array(vm));
}
NET_PRIM(p_bleAddress) /* 7 bytes, or nil */
{
    uint8_t a[7];
    (void)args;
    ANSWER(ble_address(a) ? bytes_oop(vm, a, 7) : OOP_NIL);
}
NET_PRIM(p_bleAdvertise) /* {bytes. more bytes. can it be connected to. milliseconds}, or nil to stop */
{
    int32_t interval;
    if (args[1] == OOP_NIL) return done(vm, args, result, ble_advertise(NULL, 0, NULL, 0, false, 0));
    if (!is_array(vm, args[1]) || om_size(vm, args[1]) != 4) FAIL("this does not describe what to send");
    oop data = om_get(vm, args[1], 0), more = om_get(vm, args[1], 1);
    if (!is_bytes(vm, data) || !is_bytes(vm, more)) FAIL("expected a ByteArray");
    if (om_size(vm, data) > 31 || om_size(vm, more) > 31) FAIL("there is no room for so much: use a shorter name, or less data");
    if (!int_arg(vm, om_get(vm, args[1], 3), 20, 10000, "the interval is 20 to 10000 ms", &interval)) return false;
    return done(vm, args, result, ble_advertise(om_bytes(vm, data), om_size(vm, data), om_bytes(vm, more), om_size(vm, more), om_get(vm, args[1], 2) == OOP_TRUE, (uint32_t)interval));
}
NET_PRIM(p_bleScan)
{
    int32_t time;
    if (!int_arg(vm, args[1], 0, INT_MAX_ST, "the time must be positive", &time)) return false;
    return done(vm, args, result, ble_scan((uint32_t)time, args[2] == OOP_TRUE));
}
NET_PRIM(p_bleConnect)
{
    int32_t time;
    if (!is_bytes(vm, args[1]) || om_size(vm, args[1]) != 7) FAIL("a Bluetooth address has 7 bytes, the last for its kind");
    if (!int_arg(vm, args[2], 1, INT_MAX_ST, "the time must be positive", &time)) return false;
    return done(vm, args, result, ble_connect(om_bytes(vm, args[1]), (uint32_t)time));
}
static bool handle_arg(VM *vm, oop o, uint32_t *n)
{
    int32_t i;
    if (!int_arg(vm, o, 0, 65535, "there is no such number", &i)) return false;
    *n = (uint32_t)i;
    return true;
}
NET_PRIM(p_bleDisconnect)
{
    uint32_t connection;
    if (!handle_arg(vm, args[1], &connection)) return false;
    return done(vm, args, result, ble_disconnect(connection));
}
static bool value_arg(VM *vm, oop o) { if (!is_bytes(vm, o) || om_size(vm, o) > BLE_VALUE) FAIL("a value is a String or ByteArray of at most 512 bytes"); return true; }
NET_PRIM(p_bleSet) /* number of a characteristic from 0, bytes */
{
    uint32_t i;
    if (!handle_arg(vm, args[1], &i) || !value_arg(vm, args[2])) return false;
    return done(vm, args, result, ble_set(i, om_bytes(vm, args[2]), om_size(vm, args[2])));
}
NET_PRIM(p_bleNotify) /* connection, number of a characteristic, bytes -> false if there is no room yet */
{
    uint32_t connection, i;
    bool full;
    if (!handle_arg(vm, args[1], &connection) || !handle_arg(vm, args[2], &i) || !value_arg(vm, args[3])) return false;
    const char *error = ble_notify(connection, i, om_bytes(vm, args[3]), om_size(vm, args[3]), &full);
    if (error) RAISE(C_DeviceError, error);
    ANSWER(bool_oop(!full));
}
NET_PRIM(p_bleAsk) /* {what. connection. handle. last handle. bytes} */
{
    int32_t what;
    uint32_t connection, handle, last;
    if (!is_array(vm, args[1]) || om_size(vm, args[1]) != 5) FAIL("this is no question");
    if (!int_arg(vm, om_get(vm, args[1], 0), 0, BLE_ASK_KINDS - 1, "this is no question", &what)) return false;
    if (!handle_arg(vm, om_get(vm, args[1], 1), &connection) || !handle_arg(vm, om_get(vm, args[1], 2), &handle) || !handle_arg(vm, om_get(vm, args[1], 3), &last)) return false;
    oop bytes = om_get(vm, args[1], 4);
    if (!value_arg(vm, bytes)) return false;
    return done(vm, args, result, ble_ask((BleAsk)what, connection, handle, last, om_bytes(vm, bytes), om_size(vm, bytes)));
}
NET_PRIM(p_bleRoom)
{
    uint32_t connection;
    if (!handle_arg(vm, args[1], &connection)) return false;
    ANSWER(int_oop((int32_t)ble_room(connection)));
}

#else
#define NONE(name) NET_PRIM(name) { (void)args; (void)result; RAISE(C_DeviceError, "this board has no network"); }
NONE(p_socketOpen) NONE(p_socketAccept) NONE(p_socketState) NONE(p_socketRead) NONE(p_socketWrite) NONE(p_socketReceive)
NONE(p_socketSend) NONE(p_socketEnds) NONE(p_socketClose)
NONE(p_wifiMode) NONE(p_wifiJoin) NONE(p_wifiHost) NONE(p_wifiFixAddress) NONE(p_wifiLeave) NONE(p_wifiChannel) NONE(p_wifiState) NONE(p_wifiProblem)
NONE(p_wifiAddresses) NONE(p_wifiScan) NONE(p_wifiFound)
NONE(p_espNowStart) NONE(p_espNowPeer) NONE(p_espNowSend) NONE(p_espNowSent) NONE(p_espNowReceive)
NONE(p_bleStart) NONE(p_bleStop) NONE(p_bleNext) NONE(p_bleAddress) NONE(p_bleAdvertise) NONE(p_bleScan) NONE(p_bleConnect) NONE(p_bleDisconnect) NONE(p_bleSet) NONE(p_bleNotify) NONE(p_bleAsk) NONE(p_bleRoom)
#endif
