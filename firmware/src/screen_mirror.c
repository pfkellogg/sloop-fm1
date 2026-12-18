/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Patrick F. Kellogg
 *
 * FM-1 screen mirror, firmware-neutral version of the "Screen mirror" section
 * in app/screen.c of the screen-out branch. Messages (see README.md):
 *   in:  F0 7D 'F' 'S' 00 F7  (01: and send the whole screen again; 02: only the sound's name, no screen)
 *   out: F0 7D 'F' 'S' 01 row_lo row_hi col_lo col_hi {count c0-6 c7-13 c14-15}... F7
 *        F0 7D 'F' 'S' 02 name... F7  (the sound playing, in ASCII: sm_name; after each hello and when it changes)
 * Each message is at most SM_MESSAGE bytes, so it shares a small USB queue with notes.
 *
 * Big Screen version 2 (konsumer's bigscreen.h protocol, MIT), sent straight from what's drawn (no copy of the screen:
 * there's no RAM for one): a viewer's hello F0 7D 'B' 'S' 00 <version> <flags> F7 gets INFO
 * F0 7D 'B' 'S' 01 02 <w> <h> 00 <caps> F7, then each drawn row goes out as RECT (h 1, the colour-cache code) and a
 * SYNC F0 7D 'B' 'S' 03 F7 when all that was drawn has gone. caps (SM_CAPS): the proposed v2 panel (bit 0 takes
 * presses, bit 1 sends lights, bit 2 knob names); flags bit 1 (sm_panel): the viewer has a panel.
 */
#include "screen_mirror.h"

#ifndef SM_BUFFER
#define SM_BUFFER 16384u /* queued messages, each with a length byte in front */
#endif
#define SM_MESSAGE 70u
#define SM_MESSAGE2 120u /* a version 2 RECT (the FM-1 keeps them short, so a note waits less) */
#ifndef SM_CAPS
#define SM_CAPS 0u
#endif
#define SM_TIMEOUT 3000u

/* (sm_ prefixed: a firmware built as one compilation unit, like ChoralRoot, may have its own "buffer", "length"...) */
#ifndef SM_SECTION
#define SM_SECTION /* a firmware short of RAM can place the buffer elsewhere (its .pool: Melodee's, as its first Big Screen) */
#endif
static uint8_t sm_buffer[SM_BUFFER] SM_SECTION;
static unsigned sm_length, sm_sent, sm_live, sm_hello, sm_full;
static uint32_t sm_heard;
static unsigned sm_name_hello, sm_name_live, sm_name_due;
static uint32_t sm_name_heard;
static char sm_name_last[48];
static unsigned sm_v2, sm_info_due, sm_dirty, sm_panel;   /* version 2 viewer; INFO owed; drawn, no SYNC yet; panel */
static uint32_t sm_now, sm_panel_at;                     /* the last poll; the last hello from a viewer with a panel */

int sm_sysex(const uint8_t *m, unsigned n)
{
    if (n >= 7 && n <= 8 && m[0] == 0xf0 && m[1] == 0x7d && m[2] == 'B' && m[3] == 'S' && m[4] == 0 && m[n - 1] == 0xf7) {
        unsigned flags = n == 8 ? m[6] : 0;           /* version 2 hello */
        if (!sm_v2) flags |= 1;                       /* (new to version 2: all of the screen) */
        sm_v2 = 1;
        sm_info_due = 1;
        if (flags & 2u) sm_panel = 1;                 /* (stamped in sm_poll; another viewer's hello doesn't clear it) */
        sm_name_hello = 1;
        sm_hello = 1u + (flags & 1u);
        return 1;
    }
    if (n != 6 || m[0] != 0xf0 || m[1] != 0x7d || m[2] != 'F' || m[3] != 'S' || m[5] != 0xf7)
        return 0;
    sm_name_hello = 1;                 /* every hello also asks for the sound's name */
    if (m[4] != 2 && !sm_v2)           /* (a version 2 viewer is looking: the screen stays version 2) */
        sm_hello = 1u + (m[4] == 1);
    return 1;
}

int sm_on(void) { return sm_live || sm_hello; }
int sm_v2_panel(void) { return sm_live && sm_v2 && sm_now - sm_panel_at < SM_TIMEOUT; }   /* a viewer with a panel is looking */

int sm_take_full_request(void)
{
    unsigned f = sm_full;
    sm_full = 0;
    return (int)f;
}

static unsigned sm_hash(unsigned c) { return ((c >> 11) * 3u + ((c >> 5) & 63u) * 5u + (c & 31u) * 7u) & 63u; }

/* rows as version 2 RECTs (h 1): each message stands alone (its own cache, "the last colour" black) */
static int sm_rows2(const uint16_t *px, unsigned left, unsigned top, unsigned width, unsigned rows)
{
    unsigned before = sm_length;
    for (unsigned row = 0; row < rows; ++row, px += width)
        for (unsigned i = 0; i < width;) {
            uint16_t cache[64];
            unsigned last = 0, k = 14, x = left + i, y = top + row, start = i, j;
            uint8_t *out;
            if (sm_length + 1u + SM_MESSAGE2 > SM_BUFFER) {
                if (!before) return 1;
                sm_length = before;
                return 0;
            }
            out = sm_buffer + sm_length;
            for (j = 0; j < 64u; j++) cache[j] = 0;
            while (i < width && k + 6u <= SM_MESSAGE2) {      /* room for a colour (3) and a long repeat (2), and F7 */
                unsigned c = px[i], run = 1, h = sm_hash(c);
                while (i + run < width && px[i + run] == c) ++run;
                if (c != last) {                              /* one pixel of the new colour */
                    if (cache[h] == c) {
                        out[k++] = (uint8_t)h;
                    } else {
                        out[k++] = (uint8_t)(0x70u | c >> 14);
                        out[k++] = (uint8_t)(c >> 7 & 127u);
                        out[k++] = (uint8_t)(c & 127u);
                        cache[h] = (uint16_t)c;
                    }
                    last = c;
                    --run, ++i;
                }
                if (run > 2080u) run = 2080u;
                if (run >= 33u) {
                    out[k++] = (uint8_t)(0x60u | (run - 33u) >> 7);
                    out[k++] = (uint8_t)((run - 33u) & 127u);
                } else if (run) {
                    out[k++] = (uint8_t)(0x40u | (run - 1u));
                }
                i += run;
            }
            out[1] = 0xf0; out[2] = 0x7d; out[3] = 'B'; out[4] = 'S'; out[5] = 2;
            out[6] = (uint8_t)(x & 127u); out[7] = (uint8_t)(x >> 7);
            out[8] = (uint8_t)(y & 127u); out[9] = (uint8_t)(y >> 7);
            out[10] = (uint8_t)((i - start) & 127u); out[11] = (uint8_t)((i - start) >> 7);
            out[12] = 1; out[13] = 0;
            out[k] = 0xf7;
            out[0] = (uint8_t)k;
            sm_length += 1u + k;
        }
    sm_dirty = 1;
    return 1;
}

int sm_rows(const uint16_t *px, unsigned left, unsigned top, unsigned width, unsigned rows)
{
    unsigned before = sm_length;
    if (sm_v2)
        return sm_rows2(px, left, top, width, rows);
    for (unsigned row = 0; row < rows; ++row, px += width)
        for (unsigned i = 0; i < width;) {
            if (sm_length + 1u + SM_MESSAGE > SM_BUFFER) { /* room for a whole message, or wait */
                if (!before) return 1; /* bigger than the whole buffer: sent as far as it fits */
                sm_length = before;
                return 0;
            }
            uint8_t *out = sm_buffer + sm_length;
            unsigned y = top + row, x = left + i, k = 10;
            out[1] = 0xf0; out[2] = 0x7d; out[3] = 'F'; out[4] = 'S'; out[5] = 1;
            out[6] = (uint8_t)(y & 127u); out[7] = (uint8_t)(y >> 7);
            out[8] = (uint8_t)(x & 127u); out[9] = (uint8_t)(x >> 7);
            for (; i < width && k + 5u <= SM_MESSAGE; k += 4) {
                unsigned run = 1, c = px[i];
                while (i + run < width && run < 127 && px[i + run] == c) ++run;
                out[k] = (uint8_t)run;
                out[k + 1] = (uint8_t)(c & 127u);
                out[k + 2] = (uint8_t)((c >> 7) & 127u);
                out[k + 3] = (uint8_t)(c >> 14);
                i += run;
            }
            out[k] = 0xf7;
            out[0] = (uint8_t)k;
            sm_length += 1u + k;
        }
    return 1;
}

void sm_poll(uint32_t now, sm_send_fn send)
{
    sm_now = now;
    if (sm_panel) {
        sm_panel = 0;
        sm_panel_at = now;
    }
    if (sm_hello) {
        sm_heard = now;
        if (!sm_live || sm_hello > 1) sm_full = 1;
        sm_hello = 0;
        sm_live = 1;
    }
    if (now - sm_heard >= SM_TIMEOUT) sm_live = 0;
    if (!sm_live) sm_v2 = sm_dirty = sm_info_due = 0;   /* nobody looking: the next hello decides */
    if (sm_live && sm_v2 && sm_info_due) {           /* each version 2 hello gets INFO (before any RECT) */
        uint8_t m[13] = {0xf0, 0x7d, 'B', 'S', 1, 2, 240u & 127u, 240u >> 7, 240u & 127u, 240u >> 7, 0, SM_CAPS, 0xf7};
        int r = send(m, 13);
        if (r == 0) sm_info_due = 0;
        else if (r != -2) sm_live = 0;
        if (sm_info_due) return;                      /* (busy: INFO first, next time) */
    }
    while (sm_live && sm_sent < sm_length) {
        int r = send(sm_buffer + sm_sent + 1, sm_buffer[sm_sent]);
        if (r == -2) break; /* busy: the rest next time */
        if (r) sm_live = 0;
        sm_sent += 1u + sm_buffer[sm_sent];
    }
    if (sm_live && sm_v2 && sm_dirty && sm_sent >= sm_length) {   /* all drawn has gone: the frame is whole */
        static const uint8_t sync[6] = {0xf0, 0x7d, 'B', 'S', 3, 0xf7};
        if (send(sync, 6) == 0) sm_dirty = 0;
    }
    if (!sm_live || sm_sent >= sm_length) {
        sm_length = sm_sent = 0;
    } else if (sm_sent) {
        /* Move what's left to the front, so the room it freed takes new rows now (with a small buffer, waiting for
         * all of it to go first held the screen up too long). Forward copy: the data only moves down. */
        unsigned i, n = sm_length - sm_sent;
        for (i = 0; i < n; i++)
            sm_buffer[i] = sm_buffer[sm_sent + i];
        sm_length = n;
        sm_sent = 0;
    }
}

void sm_name(const char *name, uint32_t now, sm_send_fn send)
{
    uint8_t m[6 + 48];
    unsigned i, n = 5, same = 1;
    if (sm_name_hello) {               /* a hello (of either kind): send the name now, and keep it fresh 3 s */
        sm_name_hello = 0;
        sm_name_heard = now;
        sm_name_live = 1;
        sm_name_due = 1;
    }
    if (now - sm_name_heard >= SM_TIMEOUT) sm_name_live = 0;
    if (!sm_name_live) return;
    for (i = 0; i < sizeof sm_name_last - 1u && name[i]; ++i)
        if (sm_name_last[i] != name[i]) same = 0;
    if (sm_name_last[i]) same = 0;
    if (!same) {
        for (i = 0; i < sizeof sm_name_last - 1u && name[i]; ++i) sm_name_last[i] = name[i];
        sm_name_last[i] = 0;
        sm_name_due = 1;
    }
    if (!sm_name_due) return;
    m[0] = 0xf0; m[1] = 0x7d; m[2] = 'F'; m[3] = 'S'; m[4] = 2;
    for (i = 0; sm_name_last[i]; ++i) {
        uint8_t c = (uint8_t)sm_name_last[i];
        m[n++] = c < 0x20 || c > 0x7e ? (uint8_t)' ' : c;   /* 7-bit only (the header's middle dot: a space) */
    }
    m[n++] = 0xf7;
    i = (unsigned)send(m, n);
    if ((int)i == 0) sm_name_due = 0;  /* busy (-2) or not sent: again next time */
}
