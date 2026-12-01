/* SPDX-License-Identifier: MIT */

#ifndef __WDT_H__
#define __WDT_H__

void wdt_disable(void);
void wdt_reboot(void);
#ifdef __arm__
void wdt_proxy_connected(void);
void wdt_handover(void);
#endif

#endif
