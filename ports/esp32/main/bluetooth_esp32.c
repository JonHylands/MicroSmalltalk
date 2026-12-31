/* Bluetooth Low Energy with NimBLE, see bluetooth.h. NimBLE has a task on core 0. */
#include "bluetooth.h"
#include "start.h"

#include "esp_bt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include <stdlib.h>
#include <string.h>

static QueueHandle_t queue;
static uint32_t lost;
static BleChanged changed;
static void *changed_ctx;
static uint32_t changed_event;
static bool running;
static volatile bool ready;
static uint8_t own_type;

static struct ble_gatt_svc_def services[BLE_SERVICES + 1];
static struct ble_gatt_chr_def characteristics[BLE_CHARACTERISTICS + BLE_SERVICES]; /* each service ends with an empty one */
static ble_uuid_any_t service_ids[BLE_SERVICES], characteristic_ids[BLE_CHARACTERISTICS];
static uint16_t value_handles[BLE_CHARACTERISTICS];
static uint32_t ncharacteristics;
static struct { uint8_t *bytes; size_t size; } values[BLE_CHARACTERISTICS];
static SemaphoreHandle_t lock; /* for values */

static const char *why(int e)
{
    switch (e) {
    case 0: return NULL;
    case BLE_HS_ENOTCONN: return "there is no such connection";
    case BLE_HS_ENOMEM: return "there is no memory, or no room for another connection";
    case BLE_HS_EALREADY: case BLE_HS_EBUSY: return "Bluetooth is busy with this already";
    case BLE_HS_ENOTSYNCED: return "Bluetooth has not been started";
    case BLE_HS_EMSGSIZE: return "this is too long";
    default: return "Bluetooth does not do this";
    }
}

static void add(BleKind kind, uint32_t connection, uint32_t handle, int32_t value, const void *bytes, size_t n)
{
    BleEvent e = {.kind = kind, .connection = connection, .handle = handle, .value = value, .size = n};
    if (n) {
        e.bytes = malloc(n);
        if (e.bytes) memcpy(e.bytes, bytes, n);
    }
    /* What is found may be found again, so it leaves room for the rest. */
    bool room = kind != BLE_FOUND || uxQueueSpacesAvailable(queue) > 16;
    if ((n && !e.bytes) || !room || xQueueSend(queue, &e, 0) != pdTRUE) {
        free(e.bytes);
        __atomic_fetch_add(&lost, 1, __ATOMIC_RELAXED);
    }
    changed(changed_ctx, changed_event);
}
static void put_address(uint8_t *to, const ble_addr_t *a)
{
    for (int i = 0; i < 6; i++) to[i] = a->val[5 - i]; /* as people write it */
    to[6] = a->type;
}
/* Answer the size, 2 or 16. An id of four bytes, which is rare, gets the rest of it. */
static size_t put_id(uint8_t *to, const ble_uuid_any_t *id)
{
    static const uint8_t base[16] = {0xfb, 0x34, 0x9b, 0x5f, 0x80, 0, 0, 0x80, 0, 0x10};
    if (id->u.type == BLE_UUID_TYPE_128) {
        memcpy(to, id->u128.value, 16);
        return 16;
    }
    if (id->u.type == BLE_UUID_TYPE_16) {
        to[0] = (uint8_t)id->u16.value;
        to[1] = (uint8_t)(id->u16.value >> 8);
        return 2;
    }
    memcpy(to, base, 16);
    for (int i = 0; i < 4; i++) to[12 + i] = (uint8_t)(id->u32.value >> 8 * i);
    return 16;
}
/* The bytes of a packet, in malloc memory or NULL */
static uint8_t *flatten(struct os_mbuf *om, size_t *n)
{
    uint16_t size = OS_MBUF_PKTLEN(om);
    uint8_t *bytes = malloc(size ? size : 1);
    if (bytes && size) ble_hs_mbuf_to_flat(om, bytes, size, &size);
    *n = size;
    return bytes;
}

/* ---- This board as others see it -------------------------------------------- */

static bool set_value(uint32_t i, const void *bytes, size_t n)
{
    uint8_t *new = malloc(n ? n : 1);
    if (!new) return false;
    memcpy(new, bytes, n);
    xSemaphoreTake(lock, portMAX_DELAY);
    free(values[i].bytes);
    values[i].bytes = new;
    values[i].size = n;
    xSemaphoreGive(lock);
    return true;
}

static int on_access(uint16_t connection, uint16_t handle, struct ble_gatt_access_ctxt *c, void *arg)
{
    uint32_t i = (uint32_t)(uintptr_t)arg;
    (void)handle;
    if (c->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        xSemaphoreTake(lock, portMAX_DELAY);
        int e = os_mbuf_append(c->om, values[i].bytes, (uint16_t)values[i].size);
        xSemaphoreGive(lock);
        return e ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
    }
    if (c->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    size_t n;
    if (OS_MBUF_PKTLEN(c->om) > BLE_VALUE) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    uint8_t *bytes = flatten(c->om, &n);
    bool good = bytes && set_value(i, bytes, n);
    if (good) add(BLE_WRITTEN, connection, i, 0, bytes, n);
    free(bytes);
    return good ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int number_of(uint16_t handle)
{
    for (uint32_t i = 0; i < ncharacteristics; i++) if (value_handles[i] == handle) return (int)i;
    return -1;
}

static void on_found(const struct ble_gap_disc_desc *d)
{
    uint8_t bytes[7 + BLE_HS_ADV_MAX_SZ];
    size_t n = d->length_data <= BLE_HS_ADV_MAX_SZ ? d->length_data : BLE_HS_ADV_MAX_SZ;
    put_address(bytes, &d->addr);
    memcpy(bytes + 7, d->data, n);
    bool connectable = d->event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND || d->event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND;
    add(BLE_FOUND, 0, connectable, d->rssi, bytes, 7 + n);
}

static int on_mtu(uint16_t connection, const struct ble_gatt_error *error, uint16_t mtu, void *arg) { (void)connection; (void)error; (void)mtu; (void)arg; return 0; }

static int on_gap(struct ble_gap_event *e, void *arg)
{
    (void)arg;
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT: {
        struct ble_gap_conn_desc d;
        uint8_t address[7];
        if (e->connect.status || ble_gap_conn_find(e->connect.conn_handle, &d)) {
            add(BLE_NOT_CONNECTED, 0, 0, e->connect.status, NULL, 0);
            break;
        }
        put_address(address, &d.peer_id_addr);
        if (d.role == BLE_GAP_ROLE_MASTER) ble_gattc_exchange_mtu(e->connect.conn_handle, on_mtu, NULL); /* larger packets */
        add(BLE_CONNECTED, e->connect.conn_handle, d.role == BLE_GAP_ROLE_MASTER, 0, address, 7);
        break;
    }
    case BLE_GAP_EVENT_DISCONNECT: add(BLE_DISCONNECTED, e->disconnect.conn.conn_handle, 0, e->disconnect.reason, NULL, 0); break;
    case BLE_GAP_EVENT_DISC: on_found(&e->disc); break;
    case BLE_GAP_EVENT_DISC_COMPLETE: add(BLE_SCANNED, 0, 0, 0, NULL, 0); break;
    case BLE_GAP_EVENT_SUBSCRIBE: {
        int i = number_of(e->subscribe.attr_handle);
        if (i >= 0) add(BLE_SUBSCRIBED, e->subscribe.conn_handle, (uint32_t)i, e->subscribe.cur_notify || e->subscribe.cur_indicate, NULL, 0);
        break;
    }
    case BLE_GAP_EVENT_NOTIFY_RX: {
        size_t n;
        uint8_t *bytes = flatten(e->notify_rx.om, &n);
        if (bytes) add(BLE_NOTIFIED, e->notify_rx.conn_handle, e->notify_rx.attr_handle, 0, bytes, n);
        free(bytes);
        break;
    }
    }
    return 0;
}

/* ---- Starting ------------------------------------------------------------------ */

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &own_type);
    ready = true;
    add(BLE_IS_READY, 0, 0, 0, NULL, 0);
}
static void on_reset(int reason) { (void)reason; ready = false; }
static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void make_services(const BleTable *t)
{
    uint32_t next = 0;
    memset(services, 0, sizeof services);
    memset(characteristics, 0, sizeof characteristics);
    for (uint32_t s = 0; s < t->nservices; s++) {
        ble_uuid_init_from_buf(&service_ids[s], t->services[s].bytes, t->services[s].size);
        services[s] = (struct ble_gatt_svc_def){.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &service_ids[s].u, .characteristics = &characteristics[next]};
        for (uint32_t i = 0; i < t->ncharacteristics; i++) {
            const BleCharacteristic *c = &t->characteristics[i];
            if (c->service != s) continue;
            ble_uuid_init_from_buf(&characteristic_ids[i], c->id.bytes, c->id.size);
            characteristics[next++] = (struct ble_gatt_chr_def){.uuid = &characteristic_ids[i].u, .access_cb = on_access, .arg = (void *)(uintptr_t)i,
                .flags = c->flags, .val_handle = &value_handles[i]}; /* NimBLE has the bits of the standard too */
        }
        next++;
    }
}

const char *ble_start(const char *name, const BleTable *t, BleChanged c, void *ctx, uint32_t event)
{
    if (running) return "Bluetooth is running already";
    const char *error = radio_storage();
    if (error) return error;
    if (!queue) queue = xQueueCreate(64, sizeof(BleEvent));
    if (!lock) lock = xSemaphoreCreateMutex();
    if (!queue || !lock) return "there is no memory for Bluetooth";
    changed_event = event;
    changed_ctx = ctx;
    changed = c;
    ncharacteristics = t->ncharacteristics;
    ready = false;
    radio_share(true); /* first */
    if (nimble_port_init() != ESP_OK) {
        radio_share(false);
        return "there is no memory for Bluetooth";
    }
#ifdef MST_TEST_HOOKS /* for a computer without a proper antenna */
    for (int i = 0; i < ESP_BLE_PWR_TYPE_NUM; i++) esp_ble_tx_power_set((esp_ble_power_type_t)i, ESP_PWR_LVL_P20);
#endif
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_att_set_preferred_mtu(BLE_ATT_MTU_MAX < 517 ? BLE_ATT_MTU_MAX : 517);
    ble_svc_gap_init();
    ble_svc_gatt_init();
    make_services(t);
    int e = t->nservices ? ble_gatts_count_cfg(services) : 0;
    if (!e && t->nservices) e = ble_gatts_add_svcs(services);
    if (!e) e = ble_svc_gap_device_name_set(name);
    if (e) {
        nimble_port_deinit();
        radio_share(false);
        return "Bluetooth does not take these services, or this name";
    }
    running = true;
    nimble_port_freertos_init(host_task);
    return NULL;
}

void ble_stop(void)
{
    BleEvent e;
    if (!running) return;
    running = ready = false;
    if (nimble_port_stop() == 0) nimble_port_deinit();
    radio_share(false);
    while (ble_next(&e)) free(e.bytes);
    for (uint32_t i = 0; i < BLE_CHARACTERISTICS; i++) {
        free(values[i].bytes);
        values[i].bytes = NULL;
        values[i].size = 0;
    }
}

bool ble_next(BleEvent *e) { return queue && xQueueReceive(queue, e, 0) == pdTRUE; }
uint32_t ble_lost(void) { return __atomic_exchange_n(&lost, 0, __ATOMIC_RELAXED); }
bool ble_address(uint8_t *address)
{
    ble_addr_t a = {.type = own_type};
    if (!ready || ble_hs_id_copy_addr(own_type, a.val, NULL)) return false;
    put_address(address, &a);
    return true;
}

/* ---- Being found, finding, connecting ---------------------------------------- */

const char *ble_advertise(const uint8_t *data, size_t n, const uint8_t *more, size_t nmore, bool connectable, uint32_t milliseconds)
{
    if (!ready) return why(BLE_HS_ENOTSYNCED);
    if (ble_gap_adv_active()) ble_gap_adv_stop();
    if (!data) return NULL;
    struct ble_gap_adv_params p = {
        .conn_mode = connectable ? BLE_GAP_CONN_MODE_UND : BLE_GAP_CONN_MODE_NON, .disc_mode = BLE_GAP_DISC_MODE_GEN,
        .itvl_min = (uint16_t)BLE_GAP_ADV_ITVL_MS(milliseconds), .itvl_max = (uint16_t)BLE_GAP_ADV_ITVL_MS(milliseconds + 10)};
    int e = ble_gap_adv_set_data(data, (int)n);
    if (!e) e = ble_gap_adv_rsp_set_data(more, (int)nmore);
    if (!e) e = ble_gap_adv_start(own_type, NULL, BLE_HS_FOREVER, &p, on_gap, NULL);
    return why(e);
}

const char *ble_scan(uint32_t milliseconds, bool active)
{
    if (!ready) return why(BLE_HS_ENOTSYNCED);
    if (!milliseconds) {
        if (!ble_gap_disc_active()) return NULL;
        ble_gap_disc_cancel();
        add(BLE_SCANNED, 0, 0, 0, NULL, 0); /* NimBLE does not say so in this case */
        return NULL;
    }
    struct ble_gap_disc_params p = {.passive = !active, .filter_duplicates = 0};
    return why(ble_gap_disc(own_type, (int32_t)milliseconds, &p, on_gap, NULL));
}

const char *ble_connect(const uint8_t *address, uint32_t milliseconds)
{
    ble_addr_t a = {.type = address[6]};
    if (!ready) return why(BLE_HS_ENOTSYNCED);
    for (int i = 0; i < 6; i++) a.val[i] = address[5 - i];
    return why(ble_gap_connect(own_type, &a, (int32_t)milliseconds, NULL, on_gap, NULL));
}
const char *ble_disconnect(uint32_t connection)
{
    int e = ble_gap_terminate((uint16_t)connection, BLE_ERR_REM_USER_CONN_TERM);
    return e == BLE_HS_ENOTCONN || e == BLE_HS_EALREADY ? NULL : why(e);
}
uint32_t ble_room(uint32_t connection)
{
    uint16_t mtu = ready ? ble_att_mtu((uint16_t)connection) : 0;
    return mtu > 3 ? mtu - 3u : 0;
}

/* ---- Values ---------------------------------------------------------------------- */

const char *ble_set(uint32_t i, const void *bytes, size_t n)
{
    if (!running || i >= ncharacteristics) return "there is no such characteristic";
    return set_value(i, bytes, n) ? NULL : "there is no memory for this value";
}

const char *ble_notify(uint32_t connection, uint32_t i, const void *bytes, size_t n, bool *full)
{
    *full = false;
    if (!ready || i >= ncharacteristics) return "there is no such characteristic";
    if (n > ble_room(connection)) return ble_room(connection) ? "this is longer than a packet" : why(BLE_HS_ENOTCONN);
    struct os_mbuf *om = ble_hs_mbuf_from_flat(bytes, (uint16_t)n);
    int e = om ? ble_gatts_notify_custom((uint16_t)connection, value_handles[i], om) : BLE_HS_ENOMEM;
    if (e == BLE_HS_ENOMEM) {
        *full = true;
        return NULL;
    }
    return why(e);
}

static int on_service(uint16_t connection, const struct ble_gatt_error *error, const struct ble_gatt_svc *s, void *arg)
{
    (void)arg;
    if (!error->status) {
        uint8_t id[16];
        size_t n = put_id(id, &s->uuid);
        add(BLE_ITEM, connection, s->start_handle, s->end_handle, id, n);
    } else add(BLE_ANSWERED, connection, 0, error->status == BLE_HS_EDONE ? 0 : error->status, NULL, 0);
    return 0;
}
static int on_characteristic(uint16_t connection, const struct ble_gatt_error *error, const struct ble_gatt_chr *c, void *arg)
{
    (void)arg;
    if (!error->status) {
        uint8_t id[16];
        size_t n = put_id(id, &c->uuid);
        add(BLE_ITEM, connection, c->val_handle, c->properties, id, n);
    } else add(BLE_ANSWERED, connection, 0, error->status == BLE_HS_EDONE ? 0 : error->status, NULL, 0);
    return 0;
}
static int on_descriptor(uint16_t connection, const struct ble_gatt_error *error, uint16_t of, const struct ble_gatt_dsc *d, void *arg)
{
    (void)arg;
    (void)of;
    if (!error->status) {
        uint8_t id[16];
        size_t n = put_id(id, &d->uuid);
        add(BLE_ITEM, connection, d->handle, 0, id, n);
    } else add(BLE_ANSWERED, connection, 0, error->status == BLE_HS_EDONE ? 0 : error->status, NULL, 0);
    return 0;
}
static uint8_t part[BLE_VALUE];
static size_t have; /* of what is being read, in parts; only one at a time */
static int on_value(uint16_t connection, const struct ble_gatt_error *error, struct ble_gatt_attr *a, void *arg)
{
    (void)arg;
    if (!error->status && a) {
        uint16_t n = OS_MBUF_PKTLEN(a->om);
        if (n > sizeof part - have) n = (uint16_t)(sizeof part - have);
        os_mbuf_copydata(a->om, 0, n, part + have);
        have += n;
        return 0;
    }
    bool good = error->status == BLE_HS_EDONE;
    add(BLE_ANSWERED, connection, 0, good ? 0 : error->status, part, good ? have : 0);
    return 0;
}
static int on_written(uint16_t connection, const struct ble_gatt_error *error, struct ble_gatt_attr *a, void *arg)
{
    (void)a;
    (void)arg;
    add(BLE_ANSWERED, connection, 0, error->status, NULL, 0);
    return 0;
}

const char *ble_ask(BleAsk what, uint32_t connection, uint32_t handle, uint32_t last, const void *bytes, size_t n)
{
    uint16_t c = (uint16_t)connection, h = (uint16_t)handle;
    if (!ready) return why(BLE_HS_ENOTSYNCED);
    switch (what) {
    case BLE_ASK_SERVICES: return why(ble_gattc_disc_all_svcs(c, on_service, NULL));
    case BLE_ASK_CHARACTERISTICS: return why(ble_gattc_disc_all_chrs(c, h, (uint16_t)last, on_characteristic, NULL));
    case BLE_ASK_DESCRIPTORS: return why(ble_gattc_disc_all_dscs(c, h, (uint16_t)last, on_descriptor, NULL));
    case BLE_ASK_VALUE: have = 0; return why(ble_gattc_read_long(c, h, 0, on_value, NULL));
    case BLE_ASK_TO_WRITE: {
        if (n <= ble_room(connection)) return why(ble_gattc_write_flat(c, h, bytes, (uint16_t)n, on_written, NULL));
        struct os_mbuf *om = ble_hs_mbuf_from_flat(bytes, (uint16_t)n);
        return why(om ? ble_gattc_write_long(c, h, 0, om, on_written, NULL) : BLE_HS_ENOMEM);
    }
    case BLE_SEND:
        if (n > ble_room(connection)) return "this is longer than a packet";
        return why(ble_gattc_write_no_rsp_flat(c, h, bytes, (uint16_t)n));
    default: return "Bluetooth does not do this";
    }
}
