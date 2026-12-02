/* SPDX-License-Identifier: MIT */
#ifndef A32_PMGR_H
#define A32_PMGR_H

#include "../utils.h"

/* Ask for a power state in bits 3:0 and wait for bits 7:4 to follow, as XNU does */
static inline int a32_pmgr_gate_on(u64 reg)
{
    u32 v = read32(reg);

    if ((v & 0xff) == 0xff)
        return 0;

    write32(reg, (v & ~0x10f) | 0xf);
    for (int n = 0; n < 1000; n++) {
        v = read32(reg);
        if (!((v ^ (v >> 4)) & 0xf))
            return 0;
        udelay(1);
    }
    printf("PMGR: power state at 0x%lx stuck at 0x%x\n", reg, v);
    return -1;
}

#endif
