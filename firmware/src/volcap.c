/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 Patrick F. Kellogg
 *
 * Volume Clamping (was MAX VOL), the kid-safe volume cap. A parent holds ENV + LFO (1 s) and turns MASTER to the loudest the FM-1 may
 * ever play; from then on MASTER's whole travel is scaled onto 0 .. that level (not clipped: the knob still works
 * all the way, only quieter). MASTER right up while setting = OFF (no cap, the default). Kept in the settings' side
 * record (ui.c side_rec_t, storage.c st_side): an older SLOOP never reads it; a record an older SLOOP wrote has
 * these bytes erased (0xFF), and so reads as OFF.
 *
 * The cap is a percentage of MASTER's travel, 10 .. 100 (100 = OFF). The knob's gain is quadratic
 * (main.c: master_q12 = k10^2 >> 8), so a cap of p % is the gain MASTER had at p % of its travel:
 * vcap_gain(p) = 4096 p^2 / 10000, applied at the one place the master gain meets the mix (fx.c). With MASTER all
 * the way up the output is then exactly what the parent heard while setting it. Pure helpers here (no hardware):
 * tests/vol_cap_test.c builds them on the host. */
#ifndef SLOOP_VOLCAP_C
#define SLOOP_VOLCAP_C
#include <stdint.h>

#define VCAP_MIN 10u                     /* never below 10 %: a cap of 0 would look like a broken FM-1 */
#define VCAP_OFF 100u
#define VCAP_SNAP 97u                    /* MASTER at 97 % or more while setting: OFF (a pot rarely reads 1023) */
#define VCAP_MAGIC 0x50414356u           /* "VCAP" */

typedef struct {                         /* 8 bytes after the side record's favourites (ui.c side_rec_t) */
    uint32_t magic;
    uint8_t pct, inv, spare[2];          /* inv = ~pct: a check */
} vcap_rec_t;
_Static_assert(sizeof(vcap_rec_t) == 8u, "the Volume Clamping record");

/* MASTER's reading (0..1023) as a cap while setting: 10..100, 97 and over = 100 (OFF) */
static uint32_t vcap_pct_of_k10(uint32_t k10)
{
    uint32_t p = (k10 * 100u + 511u) / 1023u;
    if (p >= VCAP_SNAP)
        return VCAP_OFF;
    return p < VCAP_MIN ? VCAP_MIN : p;
}

/* the gain (Q12, 4096 = unchanged) the master level is multiplied by; anything out of range: OFF */
static uint32_t vcap_gain(uint32_t pct)
{
    if (pct < VCAP_MIN || pct >= VCAP_OFF)
        return 4096u;
    return (pct * pct * 4096u + 5000u) / 10000u;
}

/* the master level (main.c / the editor's LIVE page, Q12) after the cap; g 4096: exactly m */
static int32_t vcap_apply(int32_t m, uint32_t g)
{
    return (int32_t)(((uint32_t)m * g) >> 12);
}

static void vcap_fill(vcap_rec_t *r, uint32_t pct)
{
    r->magic = VCAP_MAGIC;
    r->pct = (uint8_t)pct;
    r->inv = (uint8_t)~pct;
    r->spare[0] = r->spare[1] = 0;
}

/* a record read back: its cap, or OFF for anything else (erased by an older SLOOP, a 2.7 beta's theme-only
 * record, damage) */
static uint32_t vcap_take(const vcap_rec_t *r)
{
    if (r->magic != VCAP_MAGIC || (uint8_t)~r->pct != r->inv || r->pct < VCAP_MIN || r->pct > VCAP_OFF)
        return VCAP_OFF;
    return r->pct;
}

/* "VOL CLAMP 45%" / "VOL CLAMP OFF" into b (at least 14 bytes) */
static void vcap_text(char *b, uint32_t pct)
{
    static const char head[] = "VOL CLAMP ";
    uint32_t i = 0;
    while (head[i])
        b[i] = head[i], i++;
    if (pct >= VCAP_OFF || pct < VCAP_MIN) {
        b[i++] = 'O', b[i++] = 'F', b[i++] = 'F';
    } else {
        if (pct >= 10u)
            b[i++] = (char)('0' + pct / 10u);
        b[i++] = (char)('0' + pct % 10u);
        b[i++] = '%';
    }
    b[i] = 0;
}

/* FM-1 Big Screen's Volume Clamping message (fm1bs_panel.c, FS 0F): the value v it sends (7 bits) as a cap: 10..99 as
 * it is, 1..9 the lowest (10), 0 and 100..127 OFF */
static uint32_t vcap_of_app(uint32_t v)
{
    v &= 127u;
    if (v == 0u || v >= VCAP_OFF)
        return VCAP_OFF;
    return v < VCAP_MIN ? VCAP_MIN : v;
}

/* and the cap as the FM-1 reports it: 0 OFF, 10..99 clamping on */
static uint32_t vcap_report(uint32_t pct)
{
    return pct < VCAP_MIN || pct >= VCAP_OFF ? 0u : pct;
}
#endif
