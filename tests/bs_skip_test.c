/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Patrick F. Kellogg
 * Row skipping (fm1bs_mirror.c) on the host: random rectangles and fills, many of them drawn again unchanged, a slow and
 * a stalling link, new viewers; the viewer's picture must be the LCD's, dot for dot, in both protocol versions.
 *   cc -DV2=1 -Ifirmware/src tests/bs_skip_test.c -o t && ./t     (-DFM1BS_SKIP=0: the bytes without it) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t fm1_ms; static unsigned tick;
static uint16_t lcd[240][240], view[240][240];
static long bytes, budget; static int stall;
#define SM_BUFFER 6144u
#include "screen_mirror.c"
static uint16_t fm1bs_row[240]; static uint8_t fm1bs_lost; static uint32_t fm1bs_full_at;
static void hello(int nw);
static int fm1bs_wire_send(const uint8_t *m, unsigned n)
{
    static uint32_t said;
    if (fm1_ms - said >= 1000u) { said = fm1_ms; hello(0); }   /* a real viewer asks once a second */
    if (++tick % 8u == 0) { fm1_ms++; if (!stall) budget = budget + 90 > 4000 ? 4000 : budget + 90; }
    if (budget < (long)n) return -2;
    budget -= n; bytes += n;
    if (m[2] == 'F' && m[4] == 1) {
        unsigned y = m[5] | m[6] << 7, x = m[7] | m[8] << 7, k, r;
        for (k = 9; k + 4 <= n - 1; k += 4) for (r = 0; r < m[k]; r++) view[y][x++] = (uint16_t)(m[k + 1] | m[k + 2] << 7 | m[k + 3] << 14);
    }
    if (m[2] == 'B' && m[4] == 2) {
        unsigned x = m[5] | m[6] << 7, y = m[7] | m[8] << 7, w = m[9] | m[10] << 7, k = 13, last = 0, i = 0; uint16_t cache[64] = {0};
        while (i < w) {
            unsigned c = m[k++], run = 0;
            if (c < 0x40) { last = cache[c]; view[y][x + i++] = (uint16_t)last; }
            else if (c >= 0x70) { last = (c & 3u) << 14 | m[k] << 7 | m[k + 1]; k += 2; cache[sm_hash(last)] = (uint16_t)last; view[y][x + i++] = (uint16_t)last; }
            else if (c >= 0x60) { run = ((c & 15u) << 7 | m[k++]) + 33u; } else run = (c & 31u) + 1u;
            while (run--) view[y][x + i++] = (uint16_t)last;
        }
    }
    return 0;
}
static void fm1bs_redraw(void);
static void hello(int nw);
#include "bs_cut.h"
static uint16_t sw(uint16_t c) { return (uint16_t)(c >> 8 | c << 8); }
static void rect(unsigned x, unsigned y, unsigned w, unsigned h, int fill, uint16_t c)
{
    static uint16_t px[240 * 240]; unsigned r, i;
    for (r = 0; r < h; r++) for (i = 0; i < w; i++) { if (fill) lcd[y + r][x + i] = c; px[r * 240 + i] = sw(lcd[y + r][x + i]); }
    fm1bs_lcd(x, y, w, h, fill ? 0 : px, 240, c);
}
static void fm1bs_redraw(void) { unsigned y; for (y = 0; y < 240; y += 24) rect(0, y, 240, 24, 0, 0); }
static void hello(int nw) { if (V2) { uint8_t m[8] = {0xf0, 0x7d, 'B', 'S', 0, 2, (uint8_t)nw, 0xf7}; sm_sysex(m, 8); } else { uint8_t m[6] = {0xf0, 0x7d, 'F', 'S', (uint8_t)nw, 0xf7}; sm_sysex(m, 6); } }
int main(void)
{
    unsigned n, j; long checks = 0;
    srand(7);
    for (n = 0; n < 60000; n++) {
        unsigned x, y, w, h;
        if (++tick % 8u == 0) fm1_ms++;
        if (n % 100 == 0) hello(0);
        if (n % 9000 == 0) { memset(view, 0x55, sizeof view); hello(1); fm1bs_service(); }   /* a new viewer: nothing yet */
        stall = n % 4000 > 3700;
        w = 1 + rand() % (rand() % 4 ? 60 : 240); h = 1 + rand() % 30; x = rand() % (241 - w); y = rand() % (241 - h);
        if (rand() % 6 == 0) { x = 8 * (x / 60); w = 32; }
        if (rand() % 5 == 0) for (j = 0; j < 40; j++) lcd[y + rand() % h][x + rand() % w] = (uint16_t)rand();
        rect(x, y, w, h, rand() % 12 == 0, (uint16_t)rand());                       /* mostly the same picture again */
        {   /* a blink: a small piece turns on, then off, by itself or with the wide band round it (back to an old picture) */
            unsigned bx = 20 + 40 * (rand() % 5), by = 100 + 8 * (rand() % 3), on = rand() & 1u;
            unsigned r, i;
            for (r = 0; r < 4; r++) for (i = 0; i < 10; i++) lcd[by + r][bx + i] = on ? 0xffff : 0;
            switch (rand() % 3) {                   /* drawn by any of three pieces that overlap */
            case 0: rect(bx, by, 10, 4, 0, 0); break;
            case 1: rect(0, by, 240, 4, 0, 0); break;
            default: rect(bx - 8, by, 60, 4, 0, 0);
            }
        }
        fm1bs_service();
        if (n % 1000 == 999 && n % 4000 < 3700) {
            for (j = 0; j < 400000 && (fm1bs_lost || sm_length || !sm_live || sm_full); j++) { if (j % 2000 == 0) hello(0); if (++tick % 8u == 0) { fm1_ms++; budget = budget + 90 > 4000 ? 4000 : budget + 90; } fm1bs_service(); }
            if (memcmp(lcd, view, sizeof lcd)) { unsigned bad = 0; for (j = 0; j < 57600; j++) bad += ((uint16_t *)lcd)[j] != ((uint16_t *)view)[j]; printf("WRONG at %u: %u dots differ\n", n, bad); return 1; }
            checks++;
        }
    }
    printf("version %d, skip %d: %ld pictures checked, all the same dot for dot, %ld KB sent\n", V2 ? 2 : 1, FM1BS_SKIP, checks, bytes / 1024);
    return 0;
}
