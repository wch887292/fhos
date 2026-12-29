#include "kernel.h"

#define PIT_FREQ 1193182u

static volatile u32 ticks = 0;
static u32 tick_hz = 100;

void pit_init(u32 hz)
{
    u32 divisor;
    if (hz == 0) hz = 100;
    tick_hz = hz;
    divisor = PIT_FREQ / hz;
    if (divisor == 0) divisor = 1;
    if (divisor > 0xFFFF) divisor = 0xFFFF;

    outb(0x43, 0x36);                       /* 通道0，先低后高，方波 */
    outb(0x40, (u8)(divisor & 0xFF));
    outb(0x40, (u8)((divisor >> 8) & 0xFF));
}

void pit_tick(void)
{
    ticks++;
}

u32 pit_ticks(void)
{
    return ticks;
}

void pit_sleep_ms(u32 ms)
{
    u32 target = ticks + (ms * tick_hz) / 1000u;
    if (target == ticks) target = ticks + 1;
    while (ticks < target) hlt();
}