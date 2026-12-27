/* The prompt on the USB port. All of TinyUSB runs in PendSV, which can
 * interrupt Smalltalk but is interrupted by everything else. */
#include "board.h"
#include "hal.h"
#include "tusb.h"

#include <stdio.h>

#define CTRL_C 3

/* One side only moves `in`, the other only `out`. */
typedef struct { uint8_t *data; uint32_t size; volatile uint32_t in, out; } Ring; /* size: a power of two */
static uint8_t typed_data[4096], output_data[1024];
static Ring typed = {typed_data, sizeof typed_data, 0, 0}, output = {output_data, sizeof output_data, 0, 0};
static uint32_t used(const Ring *r) { return r->in - r->out; }
static void ring_put(Ring *r, uint8_t c)
{
    r->data[r->in & (r->size - 1)] = c;
    __DMB();
    r->in++;
}
static uint8_t ring_get(Ring *r)
{
    uint8_t c = r->data[r->out & (r->size - 1)];
    __DMB();
    r->out++;
    return c;
}

static VM *volatile attached;
static volatile bool busy;

static void service(void) { SCB->ICSR = SCB_ICSR_PENDSVSET_Msk; }

void OTG_FS_IRQHandler(void)
{
    tud_int_handler(0);
    service();
    __DSB();
}

void PendSV_Handler(void)
{
    tud_task();
    /* What does not fit waits in the PC, unless a Ctrl-C may be behind it. */
    while (tud_cdc_available() && (busy || typed.size - used(&typed) >= 4)) {
        uint8_t text[4];
        uint32_t n = link_feed(&port_packets, (uint8_t)tud_cdc_read_char(), (uint32_t)(hal_microseconds() / 1000), text);
        for (uint32_t i = 0; i < n; i++) {
            if (text[i] == CTRL_C && attached) vm_interrupt(attached);
            if (text[i] == CTRL_C && busy) continue;
            if (used(&typed) < typed.size) ring_put(&typed, text[i]);
            if (attached) vm_input(attached);
        }
    }
    /* Not only when it has just arrived: at boot that is before there is a VM. */
    if (link_ready(&port_packets) && attached) vm_request(attached);

    if (!tud_cdc_connected()) output.out = output.in;
    while (used(&output) && tud_cdc_write_available()) tud_cdc_write_char((char)ring_get(&output));
    tud_cdc_write_flush();
}

void console_put(const char *s, size_t n)
{
    /* With nobody listening, output is dropped instead of waited for. */
    while (n && tud_cdc_connected()) {
        uint64_t end = hal_microseconds() + 100000;
        while (used(&output) == output.size) {
            if (hal_microseconds() > end || !tud_cdc_connected()) return;
        }
        while (n && used(&output) < output.size) {
            ring_put(&output, (uint8_t)*s++);
            n--;
        }
        service();
    }
}

bool console_get(uint8_t *c)
{
    if (!used(&typed)) return false;
    *c = ring_get(&typed);
    service(); /* there is room for more */
    return true;
}

void console_attach(VM *vm)
{
    attached = vm;
    service();
}
void console_busy(bool b)
{
    busy = b;
    service();
}
void console_discard_input(void) { typed.out = typed.in; }

/* ---- From the PC --------------------------------------------------------- */

/* As with an Arduino: setting the port to 1200 baud asks for the bootloader. */
void tud_cdc_line_coding_cb(uint8_t itf, const cdc_line_coding_t *coding)
{
    (void)itf;
    if (coding->bit_rate == 1200) enter_bootloader();
}
void tud_cdc_send_break_cb(uint8_t itf, uint16_t ms)
{
    (void)itf;
    if (ms) restart();
}

/* ---- Who we are ---------------------------------------------------------- */

const uint8_t *tud_descriptor_device_cb(void)
{
    static const tusb_desc_device_t d = {
        .bLength = sizeof d, .bDescriptorType = TUSB_DESC_DEVICE, .bcdUSB = 0x0200,
        .bDeviceClass = TUSB_CLASS_MISC, .bDeviceSubClass = MISC_SUBCLASS_COMMON, .bDeviceProtocol = MISC_PROTOCOL_IAD,
        .bMaxPacketSize0 = 64,
        .idVendor = 0x1209, .idProduct = 0x0001, /* pid.codes' number for experiments */
        .bcdDevice = 0x0100, .iManufacturer = 1, .iProduct = 2, .iSerialNumber = 3, .bNumConfigurations = 1,
    };
    return (const uint8_t *)&d;
}

const uint8_t *tud_descriptor_configuration_cb(uint8_t index)
{
    static const uint8_t d[] = {
        TUD_CONFIG_DESCRIPTOR(1, 2, 0, TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN, 0, 200),
        TUD_CDC_DESCRIPTOR(0, 2, 0x81, 8, 0x02, 0x82, 64),
    };
    (void)index;
    return d;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t language)
{
    static uint16_t d[32];
    char serial[25];
    const char *s;
    (void)language;
    if (index == 0) s = "\x09"; /* followed by 04: English */
    else if (index == 1) s = "MicroSmalltalk";
    else if (index == 2) s = "STM32F405";
    else if (index == 3) {
        const uint32_t *id = (const uint32_t *)UID_BASE;
        snprintf(serial, sizeof serial, "%08lX%08lX%08lX", id[0], id[1], id[2]);
        s = serial;
    } else return NULL;
    uint16_t n = 0;
    for (; s[n] && n < 31; n++) d[1 + n] = (uint8_t)s[n];
    if (index == 0) d[1] = 0x0409;
    d[0] = (uint16_t)(TUSB_DESC_STRING << 8 | (2 * n + 2));
    return d;
}

void console_init(void)
{
    /* A11 and A12 are USB. */
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~0xFF000u) | 0xAA000u;
    GPIOA->OSPEEDR |= 0xFu << 22;
    GPIOA->MODER = (GPIOA->MODER & ~(0xFu << 22)) | 0xAu << 22;
    RCC->AHB2ENR |= RCC_AHB2ENR_OTGFSEN;
    (void)RCC->AHB2ENR;
    USB_OTG_FS->GCCFG = USB_OTG_GCCFG_NOVBUSSENS; /* A9 is an ordinary pin */
    NVIC_SetPriority(OTG_FS_IRQn, 2);
    NVIC_SetPriority(PendSV_IRQn, 15);
    tusb_rhport_init_t init = {.role = TUSB_ROLE_DEVICE, .speed = TUSB_SPEED_FULL};
    tusb_init(0, &init);
}
