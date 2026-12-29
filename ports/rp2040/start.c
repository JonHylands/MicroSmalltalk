/* From reset to main, crashes, and what the SDK's files expect. */
#include "board.h"
#include "hal.h"

#include "hardware/resets.h"
#include "hardware/structs/clocks.h"
#include "hardware/structs/pll.h"
#include "hardware/structs/psm.h"
#include "hardware/structs/vreg_and_chip_reset.h"
#include "hardware/structs/watchdog.h"
#include "hardware/structs/xosc.h"
#include "pico/bootrom.h"

#include <stdio.h>
#include <string.h>

extern uint32_t stack_top[], stack_bottom[], data_start[], data_end[], data_flash[], bss_start[], bss_end[];
int main(void);
void Reset_Handler(void);
void PendSV_Handler(void);
void TIMER0_IRQHandler(void);
void USB_IRQHandler(void);

typedef void (*Handler)(void);
extern const Handler vectors[];

/* ---- Restarting ---------------------------------------------------------- */

/* These registers survive it; the ROM uses the last four. */
#define NOTE_CRASH 0xC4A5C4A5u
#define NOTE (watchdog_hw->scratch[0])
#define NOTE_PC (watchdog_hw->scratch[1])
#define NOTE_LR (watchdog_hw->scratch[2])
#define NOTE_STARTS (watchdog_hw->scratch[3]) /* STARTING + how often it has not come far */
#define STARTING 0x57A47000u

static void watchdog_resets_all(void)
{
    watchdog_hw->scratch[4] = 0; /* an ordinary start */
    psm_hw->wdsel = PSM_WDSEL_BITS & ~(PSM_WDSEL_ROSC_BITS | PSM_WDSEL_XOSC_BITS);
}

/* The watchdog resets more than the processor can by itself. */
void restart(void)
{
    __disable_irq();
    watchdog_resets_all();
    watchdog_hw->ctrl = WATCHDOG_CTRL_TRIGGER_BITS;
    for (;;) {}
}

void enter_bootloader(void)
{
    reset_usb_boot(0, 1); /* without its USB drive, which a desktop would open each time */
    for (;;) {}
}

__attribute__((used)) static _Noreturn void crashed(const uint32_t *frame)
{
    bool good = frame >= stack_bottom && frame + 8 <= stack_top;
    NOTE_PC = good ? frame[6] : 0;
    NOTE_LR = good ? frame[5] : 0;
    NOTE = NOTE_CRASH;
    restart();
}
__attribute__((naked)) static void fault(void)
{
    __asm__("mrs r0, msp\n ldr r1, =stack_top\n mov sp, r1\n ldr r1, =crashed\n bx r1\n .ltorg\n");
}

static char report[100];
const char *crash_report(void) { return report[0] ? report : NULL; }

/* The SDK's files call this if something cannot be. */
void panic(const char *format, ...)
{
    (void)format;
    NOTE_PC = (uint32_t)__builtin_return_address(0);
    NOTE_LR = 0;
    NOTE = NOTE_CRASH;
    restart();
}
void hard_assertion_failure(void) { panic(NULL); }

/* This processor cannot change a word in one step, so nothing may come between.
 * The compiler calls these for the core's atomic operations. */
uint32_t atomic_exchange_word(volatile void *p, uint32_t value, int order) __asm__("__atomic_exchange_4");
uint32_t atomic_exchange_word(volatile void *p, uint32_t value, int order)
{
    (void)order;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    uint32_t old = *(volatile uint32_t *)p;
    *(volatile uint32_t *)p = value;
    __set_PRIMASK(mask);
    return old;
}
uint32_t atomic_or_word(volatile void *p, uint32_t bits, int order) __asm__("__atomic_fetch_or_4");
uint32_t atomic_or_word(volatile void *p, uint32_t bits, int order)
{
    (void)order;
    uint32_t mask = __get_PRIMASK();
    __disable_irq();
    uint32_t old = *(volatile uint32_t *)p;
    *(volatile uint32_t *)p = old | bits;
    __set_PRIMASK(mask);
    return old;
}

/* Firmware that does not get as far as USB cannot be replaced over USB. So after three
 * attempts the board goes to its bootloader. Nothing in RAM may be used here. */
static void count_starts(void)
{
    uint32_t n = (NOTE_STARTS & ~0xFu) == STARTING ? NOTE_STARTS & 0xF : 0;
    if (n >= 3) {
        NOTE_STARTS = 0;
        enter_bootloader();
    }
    NOTE_STARTS = STARTING + n + 1;
    watchdog_resets_all();
    watchdog_hw->tick = 12 | WATCHDOG_TICK_ENABLE_BITS;
    watchdog_hw->load = 0xFFFFFF; /* 8 seconds, later; for now the clock is slower */
    hw_set_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
}
void start_goes_on(void) { watchdog_hw->load = 0xFFFFFF; }
void start_succeeded(void)
{
    hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
    NOTE_STARTS = 0;
}

/* ---- Start ---------------------------------------------------------------- */

static void pll_start(pll_hw_t *pll, uint32_t reset, uint32_t times, uint32_t divide1, uint32_t divide2)
{
    reset_block_mask(reset);
    unreset_block_mask_wait_blocking(reset);
    pll->cs = 1;
    pll->fbdiv_int = times;
    hw_clear_bits(&pll->pwr, PLL_PWR_PD_BITS | PLL_PWR_VCOPD_BITS);
    while (!(pll->cs & PLL_CS_LOCK_BITS)) {}
    pll->prim = divide1 << PLL_PRIM_POSTDIV1_LSB | divide2 << PLL_PRIM_POSTDIV2_LSB;
    hw_clear_bits(&pll->pwr, PLL_PWR_POSTDIVPD_BITS);
}

/* Every RP2040 board has a crystal of 12 MHz: the ROM needs that for USB. */
static void clock_init(void)
{
    clocks_hw->resus.ctrl = 0;
    xosc_hw->ctrl = XOSC_CTRL_FREQ_RANGE_VALUE_1_15MHZ;
    xosc_hw->startup = 47 * 64; /* 1 ms, and patience: on some boards it starts slowly */
    hw_set_bits(&xosc_hw->ctrl, XOSC_CTRL_ENABLE_VALUE_ENABLE << XOSC_CTRL_ENABLE_LSB);
    while (!(xosc_hw->status & XOSC_STATUS_STABLE_BITS)) {}

    hw_clear_bits(&clocks_hw->clk[clk_sys].ctrl, CLOCKS_CLK_SYS_CTRL_SRC_BITS);
    while (clocks_hw->clk[clk_sys].selected != 1) {}
    hw_clear_bits(&clocks_hw->clk[clk_ref].ctrl, CLOCKS_CLK_REF_CTRL_SRC_BITS);
    while (clocks_hw->clk[clk_ref].selected != 1) {}

#if SYS_MHZ == 125
    pll_start(pll_sys_hw, RESETS_RESET_PLL_SYS_BITS, 125, 6, 2); /* 1500 MHz / 12 */
#elif SYS_MHZ == 200
    vreg_and_chip_reset_hw->vreg = 12 << VREG_AND_CHIP_RESET_VREG_VSEL_LSB | VREG_AND_CHIP_RESET_VREG_EN_BITS; /* 1.15 V */
    for (volatile int i = 0; i < 2000; i++) {}
    pll_start(pll_sys_hw, RESETS_RESET_PLL_SYS_BITS, 100, 6, 1); /* 1200 MHz / 6 */
#else
#error "SYS_MHZ can be 125 or 200"
#endif
    pll_start(pll_usb_hw, RESETS_RESET_PLL_USB_BITS, 100, 5, 5); /* 1200 MHz / 25 = 48 MHz */

    clocks_hw->clk[clk_ref].ctrl = CLOCKS_CLK_REF_CTRL_SRC_VALUE_XOSC_CLKSRC;
    while (!(clocks_hw->clk[clk_ref].selected & 1u << CLOCKS_CLK_REF_CTRL_SRC_VALUE_XOSC_CLKSRC)) {}
    clocks_hw->clk[clk_sys].ctrl = CLOCKS_CLK_SYS_CTRL_AUXSRC_VALUE_CLKSRC_PLL_SYS << CLOCKS_CLK_SYS_CTRL_AUXSRC_LSB;
    hw_set_bits(&clocks_hw->clk[clk_sys].ctrl, CLOCKS_CLK_SYS_CTRL_SRC_VALUE_CLKSRC_CLK_SYS_AUX);
    while (!(clocks_hw->clk[clk_sys].selected & 1u << CLOCKS_CLK_SYS_CTRL_SRC_VALUE_CLKSRC_CLK_SYS_AUX)) {}
    clocks_hw->clk[clk_usb].ctrl = CLOCKS_CLK_USB_CTRL_ENABLE_BITS; /* both from the PLL for USB */
    clocks_hw->clk[clk_adc].ctrl = CLOCKS_CLK_ADC_CTRL_ENABLE_BITS;
    clocks_hw->clk[clk_peri].ctrl = CLOCKS_CLK_PERI_CTRL_ENABLE_BITS; /* the same as the processor */
    watchdog_hw->tick = 12 | WATCHDOG_TICK_ENABLE_BITS; /* the timer counts microseconds */
}

/* Not with memcpy and memset: they may be in what is copied here, and the compiler
 * would use them for a loop like this. */
__attribute__((optimize("no-tree-loop-distribute-patterns"), noinline)) static void fill_ram(void)
{
    const uint32_t *from = data_flash;
    for (uint32_t *to = data_start; to < data_end;) *to++ = *from++;
    for (uint32_t *to = bss_start; to < bss_end;) *to++ = 0;
}

__attribute__((noreturn, used)) static void start_up(void)
{
    __disable_irq();
    SysTick->CTRL = 0;
    NVIC->ICER[0] = 0xFFFFFFFF;
    NVIC->ICPR[0] = 0xFFFFFFFF;
    SCB->VTOR = (uint32_t)vectors;
    hw_clear_bits(&watchdog_hw->ctrl, WATCHDOG_CTRL_ENABLE_BITS);
    /* All but what flash and the clock that runs now need. */
    reset_block_mask(RESETS_RESET_BITS & ~(RESETS_RESET_IO_QSPI_BITS | RESETS_RESET_PADS_QSPI_BITS | RESETS_RESET_PLL_SYS_BITS |
                                           RESETS_RESET_PLL_USB_BITS | RESETS_RESET_SYSCFG_BITS));
    count_starts();
    fill_ram();
    clock_init();
    unreset_block_mask_wait_blocking(RESETS_RESET_BITS);
    if (NOTE == NOTE_CRASH) {
        if (!NOTE_PC) snprintf(report, sizeof report, "the last run crashed: the C stack was full");
        else snprintf(report, sizeof report, "the last run crashed at %08x, from %08x", (unsigned)NOTE_PC, (unsigned)NOTE_LR);
    }
    NOTE = 0;
    __enable_irq();
    main();
    restart();
}

__attribute__((naked, noreturn)) void Reset_Handler(void)
{
    __asm__("ldr r0, =stack_top\n mov sp, r0\n ldr r0, =start_up\n bx r0\n .ltorg\n");
}

__attribute__((section(".vectors"), used, aligned(256))) const Handler vectors[16 + 32] = {
    [0] = (Handler)(uintptr_t)stack_top,
    [1] = Reset_Handler,
    [2 ... 13] = fault,
    [14] = PendSV_Handler,
    [15 ... 47] = fault,
    [16 + TIMER_IRQ_0] = TIMER0_IRQHandler,
    [16 + PIO1_IRQ_0] = PIO1_IRQHandler,
    [16 + TIMER_IRQ_1] = TIMER1_IRQHandler,
    [16 + I2C0_IRQ] = I2C0_IRQHandler,
    [16 + I2C1_IRQ] = I2C1_IRQHandler,
    [16 + USBCTRL_IRQ] = USB_IRQHandler,
};
