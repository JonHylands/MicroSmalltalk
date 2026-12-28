/* From reset to main, and what little the C library needs. */
#include "board.h"
#include "hal.h"
#include "vm.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#ifndef HSE_MHZ
#define HSE_MHZ 8 /* the crystal: WeAct 8, Feather and pyboard 1.1 12 */
#endif

extern uint32_t stack_top[], stack_bottom[], data_start[], data_end[], data_flash[], bss_start[], bss_end[];
int main(void);
void Reset_Handler(void);
void OTG_FS_IRQHandler(void);
void TIM2_IRQHandler(void);
void PendSV_Handler(void);
void TIM1_CC_IRQHandler(void);
void TIM1_UP_TIM10_IRQHandler(void);
void TIM3_IRQHandler(void);
void TIM4_IRQHandler(void);
void TIM5_IRQHandler(void);
void TIM8_CC_IRQHandler(void);
void TIM8_UP_TIM13_IRQHandler(void);
void TIM8_BRK_TIM12_IRQHandler(void);
void USART1_IRQHandler(void);
void USART2_IRQHandler(void);
void USART3_IRQHandler(void);
void UART4_IRQHandler(void);
void USART6_IRQHandler(void);

typedef void (*Handler)(void);
extern const Handler vectors[];

uint32_t SystemCoreClock = 168000000;

/* These survive a restart. */
#define NOTE_BOOTLOADER 0xB0071DF0u
#define NOTE_CRASH 0xC4A5C4A5u
#define NOTE_WATCHDOG 0xD06D06D0u
static struct { uint32_t note, pc, lr, cfsr, bfar; } note __attribute__((section(".noinit")));

void restart(void) { NVIC_SystemReset(); }
void enter_bootloader(void)
{
    note.note = NOTE_BOOTLOADER;
    NVIC_SystemReset();
}

/* ---- Crashes ------------------------------------------------------------ */

/* Each takes the next free place in the log, which is never erased here: there
 * is room for a thousand. */
typedef struct {
    uint32_t kind; /* 0xFFFFFFFF: free */
    uint32_t pc, lr, cfsr, bfar;
    uint32_t seconds; /* since the start; for LOG_WATCHDOG, */
    uint32_t timeout; /* its time in ms */
    char where[36];   /* the method, perhaps cut off */
} LogEntry;
enum { LOG_CRASH = 1, LOG_WATCHDOG, LOG_HANG };
#define LOG ((const LogEntry *)CRASH_LOG)
#define LOG_ENTRIES (CRASH_LOG_SIZE / sizeof(LogEntry))

static const VM *watched;
void crash_watch(const VM *vm) { watched = vm; }

static void write_flash(const void *to, const void *from, size_t bytes)
{
    volatile uint32_t *t = (volatile uint32_t *)(uintptr_t)to;
    const uint32_t *f = from;
    while (FLASH->SR & FLASH_SR_BSY) {}
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = 0x45670123;
        FLASH->KEYR = 0xCDEF89AB;
    }
    FLASH->SR = 0xF2; /* errors of before would stop it */
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_PG; /* 32 bits at a time */
    for (size_t i = 0; i < bytes / 4; i++) {
        t[i] = f[i];
        __DSB();
        while (FLASH->SR & FLASH_SR_BSY) {}
    }
    FLASH->CR = FLASH_CR_LOCK;
}

/* What the processor has read before may be old now. */
static void forget_reads(void)
{
    FLASH->ACR &= ~FLASH_ACR_DCEN;
    FLASH->ACR |= FLASH_ACR_DCRST;
    FLASH->ACR &= ~FLASH_ACR_DCRST;
    FLASH->ACR |= FLASH_ACR_DCEN;
}

const uint8_t *hal_saved(int area, size_t *size)
{
    *size = SAVED_SIZE;
    return (const uint8_t *)SAVED + area * SAVED_SIZE;
}
bool hal_saved_write(int area, uint32_t offset, const void *words, size_t bytes)
{
    size_t size;
    const uint8_t *to = hal_saved(area, &size) + offset;
    if (offset % 4 || bytes % 4 || offset > size || bytes > size - offset) return false;
    write_flash(to, words, bytes);
    forget_reads();
    return !memcmp(to, words, bytes);
}
bool hal_saved_erase(int area)
{
    while (FLASH->SR & FLASH_SR_BSY) {}
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = 0x45670123;
        FLASH->KEYR = 0xCDEF89AB;
    }
    FLASH->SR = 0xF2;
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_SER | (uint32_t)(10 + area) << FLASH_CR_SNB_Pos;
    FLASH->CR |= FLASH_CR_STRT;
    __DSB();
    while (FLASH->SR & FLASH_SR_BSY) {}
    bool good = !(FLASH->SR & 0xF2);
    FLASH->CR = FLASH_CR_LOCK;
    forget_reads();
    return good;
}

static bool readable(const void *p, size_t n)
{
    static const struct { uint32_t start, size; } memory[] = {{0x08000000, 1024 * 1024}, {0x10000000, 64 * 1024}, {0x20000000, 128 * 1024}};
    for (size_t i = 0; i < sizeof memory / sizeof memory[0]; i++)
        if ((uint32_t)p - memory[i].start < memory[i].size && n <= memory[i].size - ((uint32_t)p - memory[i].start)) return true;
    return false;
}

/* The method comes last and separately, in case looking for it goes wrong. */
static void log_crash(LogEntry *e)
{
    size_t i = 0;
    while (i < LOG_ENTRIES && LOG[i].kind != 0xFFFFFFFF) i++;
    if (i == LOG_ENTRIES) return;
    write_flash(&LOG[i], e, offsetof(LogEntry, where));
    vm_where(watched, e->where, sizeof e->where, readable);
    write_flash(LOG[i].where, e->where, sizeof e->where);
}

/* The hardware's watchdog runs at about 32 kHz, on some chips 17 and on others
 * 47. Nothing but a reset stops it. */
static void hardware_watchdog(void)
{
    IWDG->KR = 0xCCCC; /* start, which starts its clock too */
    IWDG->KR = 0x5555;
    IWDG->PR = 3; /* / 32: counts milliseconds */
    IWDG->RLR = 1000;
    IWDG->KR = 0xAAAA;
}

static _Noreturn void give_up(uint32_t kind, const uint32_t *frame, uint32_t timeout)
{
    static LogEntry e;
    bool good = frame >= stack_bottom && frame + 8 <= stack_top;
    hardware_watchdog(); /* in case this gets stuck too */
    e.kind = kind;
    e.pc = note.pc = good ? frame[6] : 0; /* 0: the stack was full */
    e.lr = note.lr = good ? frame[5] : 0;
    e.cfsr = note.cfsr = SCB->CFSR;
    e.bfar = note.bfar = e.cfsr & SCB_CFSR_BFARVALID_Msk ? SCB->BFAR : 0;
    e.timeout = timeout;
    note.note = kind == LOG_WATCHDOG ? NOTE_WATCHDOG : NOTE_CRASH;
    e.seconds = (uint32_t)(hal_microseconds() / 1000000);
    log_crash(&e);
    NVIC_SystemReset();
}
__attribute__((used)) static void crashed(const uint32_t *frame) { give_up(LOG_CRASH, frame, 0); }

/* ---- Watchdog -------------------------------------------------------------
 * SysTick, above all other interrupts, looks whether the program has fed it.
 * So it can tell what was running. It feeds the hardware's, which is for when
 * even SysTick does not run. */
static volatile uint32_t watch_ms, watch_left; /* watch_ms 0: not watching */
static volatile bool watch_paused;

__attribute__((used)) static void tick(const uint32_t *frame)
{
    IWDG->KR = 0xAAAA;
    if (!watch_ms || watch_paused) return;
    if (watch_left <= 10) give_up(LOG_WATCHDOG, frame, watch_ms);
    watch_left -= 10;
}
__attribute__((naked)) static void SysTick_Handler(void)
{
    __asm__("mrs r0, msp\n b tick\n");
}

const char *hal_watchdog(uint32_t milliseconds)
{
    watch_ms = 0;
    watch_left = milliseconds + 10; /* the first tick may come at once */
    watch_ms = milliseconds;
    if (!milliseconds || SysTick->CTRL & SysTick_CTRL_ENABLE_Msk) return NULL;
    SysTick->LOAD = SystemCoreClock / 100 - 1;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;
    hardware_watchdog();
    return NULL;
}
void hal_watchdog_feed(void) { watch_left = watch_ms + 10; }
void hal_watchdog_pause(bool paused)
{
    if (watch_paused && !paused) hal_watchdog_feed();
    watch_paused = paused;
}

bool hal_crash(uint32_t index, char *text, size_t size)
{
    if (index >= LOG_ENTRIES || LOG[index].kind == 0xFFFFFFFF) return false;
    const LogEntry *e = &LOG[index];
    char what[60], where[50] = "";
    if (e->kind == LOG_HANG) {
        snprintf(text, size, "the firmware hung");
        return true;
    }
    if (e->kind == LOG_WATCHDOG) snprintf(what, sizeof what, "the watchdog was not fed for %u ms", (unsigned)e->timeout);
    else snprintf(what, sizeof what, "the firmware crashed (%x, %x)", (unsigned)e->cfsr, (unsigned)e->bfar);
    if (e->where[0] && e->where[0] != (char)0xFF) snprintf(where, sizeof where, " in %.36s", e->where);
    if (e->pc) snprintf(text, size, "%s%s, at %08x from %08x, after %u s", what, where, (unsigned)e->pc, (unsigned)e->lr, (unsigned)e->seconds);
    else snprintf(text, size, "%s%s, the C stack being full, after %u s", what, where, (unsigned)e->seconds);
    return true;
}

__attribute__((naked)) static void fault(void)
{
    __asm__("mrs r0, msp\n ldr r1, =stack_top\n mov sp, r1\n b crashed\n");
}

static char report[100];
const char *crash_report(void) { return report[0] ? report : NULL; }

/* ---- Start -------------------------------------------------------------- */

static void clock_init(void)
{
    /* The bootloader leaves the PLL running, for its own purposes. */
    RCC->CR |= RCC_CR_HSION;
    while (!(RCC->CR & RCC_CR_HSIRDY)) {}
    RCC->CFGR = 0;
    while (RCC->CFGR & RCC_CFGR_SWS) {}
    RCC->CR &= ~(RCC_CR_PLLON | RCC_CR_HSEON | RCC_CR_HSEBYP);
    while (RCC->CR & RCC_CR_PLLRDY) {}

    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
    PWR->CR |= PWR_CR_VOS;
    RCC->CR |= RCC_CR_HSEON;
    while (!(RCC->CR & RCC_CR_HSERDY)) {}
    /* crystal / HSE_MHZ * 336 / 2 = 168 MHz; / 7 = 48 MHz for USB */
    RCC->PLLCFGR = HSE_MHZ | 336 << RCC_PLLCFGR_PLLN_Pos | 7 << RCC_PLLCFGR_PLLQ_Pos | RCC_PLLCFGR_PLLSRC_HSE;
    RCC->CR |= RCC_CR_PLLON;
    while (!(RCC->CR & RCC_CR_PLLRDY)) {}
    FLASH->ACR = FLASH_ACR_LATENCY_5WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;
    RCC->CFGR = RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2 | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {}
}

__attribute__((noreturn, used)) static void start(void)
{
    __disable_irq();
    SysTick->CTRL = 0;
    for (int i = 0; i < 3; i++) {
        NVIC->ICER[i] = 0xFFFFFFFF;
        NVIC->ICPR[i] = 0xFFFFFFFF;
    }
    RCC->AHB2RSTR = RCC_AHB2RSTR_OTGFSRST; /* as the bootloader left it */
    RCC->AHB2RSTR = 0;
    SCB->VTOR = (uint32_t)vectors;
    RCC->AHB1ENR |= RCC_AHB1ENR_CCMDATARAMEN;
    memcpy(data_start, data_flash, (size_t)((uint8_t *)data_end - (uint8_t *)data_start));
    memset(bss_start, 0, (size_t)((uint8_t *)bss_end - (uint8_t *)bss_start));
    clock_init();
    if (note.note == NOTE_CRASH && !(RCC->CSR & RCC_CSR_PORRSTF)) {
        if (!note.pc) snprintf(report, sizeof report, "the last run crashed: the C stack was full");
        else snprintf(report, sizeof report, "the last run crashed at %08lx, from %08lx (%lx, %lx)", note.pc, note.lr, note.cfsr, note.bfar);
    }
    if (note.note == NOTE_WATCHDOG && !(RCC->CSR & RCC_CSR_PORRSTF)) snprintf(report, sizeof report, "the watchdog restarted the board");
    if (!report[0] && RCC->CSR & RCC_CSR_IWDGRSTF && !(RCC->CSR & RCC_CSR_PORRSTF)) {
        static const LogEntry hang = {.kind = LOG_HANG};
        snprintf(report, sizeof report, "the last run hung");
        size_t i = 0;
        while (i < LOG_ENTRIES && LOG[i].kind != 0xFFFFFFFF) i++;
        if (i < LOG_ENTRIES) write_flash(&LOG[i], &hang, sizeof hang);
    }
    note.note = 0;
    RCC->CSR |= RCC_CSR_RMVF;
    __enable_irq();
    main();
    restart();
}

/* The compiler must not touch the stack before CCM has a clock, which it has
 * after reset, but the bootloader may think otherwise. */
__attribute__((naked, noreturn)) void Reset_Handler(void)
{
    __asm__(
        "ldr r0, =0x40023830\n ldr r1, [r0]\n orr r1, #0x100000\n str r1, [r0]\n ldr r1, [r0]\n" /* RCC->AHB1ENR */
        "ldr r0, =%c0\n ldr r1, [r0]\n ldr r2, =%c1\n cmp r1, r2\n bne 1f\n"
        "movs r1, #0\n str r1, [r0]\n"
        "ldr r0, =0x40023844\n ldr r1, [r0]\n orr r1, #0x4000\n str r1, [r0]\n ldr r1, [r0]\n" /* RCC->APB2ENR: SYSCFG */
        "ldr r0, =0x40013800\n movs r1, #1\n str r1, [r0]\n dsb\n isb\n"                      /* its MEMRMP: the ROM at 0 */
        "ldr r0, =0x1FFF0000\n ldr r1, [r0]\n mov sp, r1\n ldr r1, [r0, #4]\n bx r1\n"
        "1: ldr r0, =stack_top\n mov sp, r0\n"
        "ldr r0, =0xE000ED88\n ldr r1, [r0]\n orr r1, #0xF00000\n str r1, [r0]\n dsb\n isb\n b start\n" /* SCB->CPACR: floating point */
        ".ltorg\n" :: "i"(&note.note), "i"(NOTE_BOOTLOADER));
}

__attribute__((section(".vectors"), used)) const Handler vectors[16 + 82] = {
    [0] = (Handler)(uintptr_t)stack_top,
    [1] = Reset_Handler,
    [2 ... 13] = fault,
    [14] = PendSV_Handler,
    [15] = SysTick_Handler,
    [16 ... 97] = fault,
    [16 + TIM2_IRQn] = TIM2_IRQHandler,
    [16 + TIM1_CC_IRQn] = TIM1_CC_IRQHandler,
    [16 + TIM1_UP_TIM10_IRQn] = TIM1_UP_TIM10_IRQHandler,
    [16 + TIM3_IRQn] = TIM3_IRQHandler,
    [16 + TIM4_IRQn] = TIM4_IRQHandler,
    [16 + TIM5_IRQn] = TIM5_IRQHandler,
    [16 + TIM8_CC_IRQn] = TIM8_CC_IRQHandler,
    [16 + TIM8_UP_TIM13_IRQn] = TIM8_UP_TIM13_IRQHandler,
    [16 + TIM8_BRK_TIM12_IRQn] = TIM8_BRK_TIM12_IRQHandler,
    [16 + OTG_FS_IRQn] = OTG_FS_IRQHandler,
    [16 + USART1_IRQn] = USART1_IRQHandler,
    [16 + USART2_IRQn] = USART2_IRQHandler,
    [16 + USART3_IRQn] = USART3_IRQHandler,
    [16 + UART4_IRQn] = UART4_IRQHandler,
    [16 + USART6_IRQn] = USART6_IRQHandler,
};

/* ---- C library ---------------------------------------------------------- */

/* Answers for mstlink and unfinished input; objects are not in here. */
#define C_HEAP (16 * 1024)
void *_sbrk(ptrdiff_t n);
void *_sbrk(ptrdiff_t n)
{
    static uint8_t heap[C_HEAP] __attribute__((aligned(8)));
    static ptrdiff_t used;
    if (used + n > C_HEAP || used + n < 0) {
        errno = ENOMEM;
        return (void *)-1;
    }
    used += n;
    return heap + used - n;
}
int _write(int f, const char *s, int n);
int _write(int f, const char *s, int n) { (void)f; (void)s; return n; }
int _read(int f, char *s, int n);
int _read(int f, char *s, int n) { (void)f; (void)s; (void)n; return 0; }
int _close(int f);
int _close(int f) { (void)f; return -1; }
int _lseek(int f, int p, int w);
int _lseek(int f, int p, int w) { (void)f; (void)p; (void)w; return 0; }
int _fstat(int f, struct stat *s);
int _fstat(int f, struct stat *s) { (void)f; s->st_mode = S_IFCHR; return 0; }
int _isatty(int f);
int _isatty(int f) { (void)f; return 1; }
int _getpid(void);
int _getpid(void) { return 1; }
int _kill(int p, int s);
int _kill(int p, int s) { (void)p; (void)s; return -1; }
void _exit(int code);
void _exit(int code) { (void)code; restart(); }
