/* SPDX-License-Identifier: MIT */

#include "dapf.h"
#include "adt.h"
#include "assert.h"
#include "malloc.h"
#include "memory.h"
#include "pmgr.h"
#include "soc.h"
#include "string.h"
#include "utils.h"

struct dapf_t8020_config {
    u64 start;
    u64 end;
    u8 unk1;
    u8 r0_hi;
    u8 r0_lo;
    u8 unk2;
    u32 r4;
} PACKED;

static int dapf_init_t8020(const char *path, u64 base, int node)
{
    u32 length;
    const char *prop = "filter-data-instance-0";
    const struct dapf_t8020_config *config = adt_getprop(adt, node, prop, &length);

    if (!config || !length || (length % sizeof(*config)) != 0) {
        printf("dapf: Error getting ADT node %s property %s.\n", path, prop);
        return -1;
    }

    int count = length / sizeof(*config);

    for (int i = 0; i < count; i++) {
        write32(base + 0x04, config[i].r4);
        write64(base + 0x08, config[i].start);
        write64(base + 0x10, config[i].end);
        write32(base + 0x00, (config[i].r0_hi << 4) | config[i].r0_lo);
        base += 0x40;
    }
    return 0;
}

struct dapf_t8110_config {
    u64 start;
    u64 end;
    u32 r20;
    u32 unk1;
    u32 r4;
    u32 unk2[5];
    u8 unk3;
    u8 r0_hi;
    u8 r0_lo;
    u8 unk4;
} PACKED;

struct dapf_t8110b_config {
    u64 start;
    u64 end;
    u32 r20;
    u32 unk1;
    u32 r4;
    u32 unk2[5];
    u8 unk3;
    u8 r0_hi;
    u8 r0_lo;
    u8 unk4;
    u32 pad;
} PACKED;

static int dapf_init_t8110a(u64 base, struct dapf_t8110_config *config, u32 length)
{
    int count = length / sizeof(*config);

    for (int i = 0; i < count; i++) {
        write32(base + 0x04, config[i].r4);
        write64(base + 0x08, config[i].start);
        write64(base + 0x10, config[i].end);
        write32(base + 0x00, (config[i].r0_hi << 4) | config[i].r0_lo);
        write32(base + 0x20, config[i].r20);
        base += 0x40;
    }
    return 0;
}

static int dapf_init_t8110b(u64 base, struct dapf_t8110b_config *config, u32 length)
{
    int count = length / sizeof(*config);

    for (int i = 0; i < count; i++) {
        write32(base + 0x04, config[i].r4);
        write64(base + 0x08, config[i].start);
        write64(base + 0x10, config[i].end);
        write32(base + 0x00, (config[i].r0_hi << 4) | config[i].r0_lo);
        write32(base + 0x20, config[i].r20);
        base += 0x40;
    }
    return 0;
}

static int dapf_init_t8110(const char *path, u64 base, int node)
{
    u32 length;
    const char *prop = "dapf-instance-0";
    const void *config = adt_getprop(adt, node, prop, &length);

    if (!config || !length) {
        printf("dapf: Error getting ADT node %s property %s.\n", path, prop);
        return -1;
    }

    // The least common multiple of 52 and 56 is 728 which is in the range of
    // the observed lengthe for "dapf-instance-0". The 52 byte variant is more
    // common and prefering that works so far.
    if (length % sizeof(struct dapf_t8110_config) == 0) {
        return dapf_init_t8110a(base, (struct dapf_t8110_config *)config, length);
    } else if (length % sizeof(struct dapf_t8110b_config) == 0) {
        return dapf_init_t8110b(base, (struct dapf_t8110b_config *)config, length);
    } else {
        printf("dapf: Invalid length for %s property %s\n", path, prop);
        return -1;
    }
}

/*
 * The A12's DAPFs are nodes of their own ("dapf,t8020") whose "filter" lists
 * up to 16 (start, length) slices. As iOS's AppleDAPF programs them: each
 * slice with bit 63 set on its start at 0x100 + 0x18 * n, the range they
 * span at 0x4, then enable and lock. iBoot does this before iOS starts.
 */
#define DAPF_A12_SLICES   16
#define DAPF_A12_CTRL     0x00
#define DAPF_A12_START    0x04
#define DAPF_A12_SIZE     0x0c
#define DAPF_A12_SLICE(n) (0x100 + 0x18 * (n))
#define DAPF_A12_VALID    BIT(63)
#define DAPF_A12_LOCK     BIT(31)
#define DAPF_A12_ENABLE   0x80000001

static void dapf_write64(u64 addr, u64 val)
{
    write32(addr, val);
    write32(addr + 4, val >> 32);
}

static int dapf_init_t8020_filter(const char *path, u64 base, int node)
{
    u32 length;
    const u32 *filter = adt_getprop(adt, node, "filter", &length);

    if (!filter || !length || length % 16 || length / 16 > DAPF_A12_SLICES) {
        printf("dapf: Error getting ADT node %s property filter.\n", path);
        return -1;
    }

    /* Locked by an earlier stage: iOS takes it as it is if enabled */
    u32 ctrl = read32(base + DAPF_A12_CTRL);
    if (ctrl & DAPF_A12_LOCK)
        return (ctrl & BIT(0)) ? 0 : -1;

    int count = length / 16;
    u64 start[DAPF_A12_SLICES], size[DAPF_A12_SLICES];
    u64 lo = ~0ULL, hi = 0;

    for (int i = 0; i < count; i++) {
        start[i] = filter[4 * i] | ((u64)filter[4 * i + 1] << 32);
        size[i] = filter[4 * i + 2] | ((u64)filter[4 * i + 3] << 32);
    }

    for (int i = 0; i < count; i++) {
        if ((start[i] | size[i]) & 0xf || (start[i] + size[i]) >> 36) {
            printf("dapf: %s slice %d is invalid\n", path, i);
            return -1;
        }
        lo = min(lo, start[i]);
        hi = max(hi, start[i] + size[i]);
    }

    for (int i = 0; i < count; i++) {
        dapf_write64(base + DAPF_A12_SLICE(i), start[i] | DAPF_A12_VALID);
        dapf_write64(base + DAPF_A12_SLICE(i) + 8, size[i]);
    }

    lo &= ~0xfffULL;
    hi = ALIGN_UP(hi, 0x1000);
    dapf_write64(base + DAPF_A12_SIZE, hi - lo);
    dapf_write64(base + DAPF_A12_START, lo);
    write32(base + DAPF_A12_CTRL, DAPF_A12_ENABLE);

    if (read32(base + DAPF_A12_CTRL) != DAPF_A12_ENABLE) {
        printf("dapf: %s did not enable\n", path);
        return -1;
    }
    return 0;
}

int dapf_init(const char *path, int index)
{
    int ret;
    int dart_path[8];
    int node = adt_path_offset_trace(adt, path, dart_path);
    if (node < 0) {
        printf("dapf: Error getting DAPF %s node.\n", path);
        return -1;
    }

    // The A7 ISP DART has no supported DAPF, and its gate powers up the ISP.
    if (chip_id == S5L8960X && (node == adt_path_offset(adt, "/arm-io/dart-isp") ||
                                node == adt_path_offset(adt, "/arm-io/dart-isp0"))) {
        printf("dapf: Skipping unsupported ISP DART %s on A7\n", path);
        return -1;
    }

    u32 pwr;
    if (!adt_getprop(adt, node, "clock-gates", &pwr))
        pwr = 0;
    if (pwr && (pmgr_adt_power_enable(path) < 0))
        return -1;

    u64 base;
    if (adt_get_reg(adt, dart_path, "reg", index, &base, NULL) < 0) {
        printf("dapf: Error getting DAPF %s base address.\n", path);
        return -1;
    }

    if (adt_is_compatible(adt, node, "dapf,t8020")) {
        ret = dapf_init_t8020_filter(path, base, node);
    } else if (adt_is_compatible(adt, node, "dart,t8020")) {
        ret = dapf_init_t8020(path, base, node);
    } else if (adt_is_compatible(adt, node, "dart,t6000")) {
        ret = dapf_init_t8020(path, base, node);
    } else if (adt_is_compatible(adt, node, "dart,t8110")) {
        ret = dapf_init_t8110(path, base, node);
    } else {
        printf("dapf: DAPF %s at 0x%lx is of an unknown type\n", path, base);
        return -1;
    }

    if (pwr)
        pmgr_adt_power_disable(path);

    if (!ret)
        printf("dapf: Initialized %s\n", path);

    return ret;
}

struct entry {
    const char *path;
    int index;
};

struct entry dapf_entries[] = {
    {"/arm-io/dart-aop", 1},
    {"/arm-io/dart-mtp", 1},
    {"/arm-io/dart-pmp", 1},
    {"/arm-io/dart-isp", 5},
    {"/arm-io/dart-isp0", 5},
    {"/arm-io/dapf-aop", 0},
    {NULL, -1},
};

int dapf_init_all(void)
{
    int ret = 0;
    int count = 0;
    struct entry *entry = dapf_entries;

    while (entry->path != NULL) {
        if (adt_path_offset(adt, entry->path) < 0) {
            entry++;
            continue;
        }
        if (dapf_init(entry->path, entry->index) < 0) {
            ret = -1;
        }
        entry++;
        count += 1;
    }
    return ret ? ret : count;
}
