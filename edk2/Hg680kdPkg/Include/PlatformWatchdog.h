// SPDX-License-Identifier: BSD-2-Clause-Patent

#ifndef HG680KD_PLATFORM_WATCHDOG_H
#define HG680KD_PLATFORM_WATCHDOG_H

#define WDOG_LOAD       0x000
#define WDOG_VALUE      0x004
#define WDOG_CONTROL    0x008
#define WDOG_INTCLR     0x00c
#define WDOG_LOCK       0xc00
#define WDOG_UNLOCK_KEY 0x1acce551
#define WDOG_ENABLE     (BIT0 | BIT1) // INTEN starts the counter, RESEN enables reset.

#define WDOG_REG(Offset) (FixedPcdGet32 (PcdSP805WatchdogBase) + (Offset))

#endif
