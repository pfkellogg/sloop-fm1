/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Patrick F. Kellogg
 *
 * FM-1 Big Screen, added to a Felucca-family firmware by aikellogg.com/#/make-big-screen (unofficial build).
 * While an app asks (F0 7D 'F' 'S' 00/01 F7, about once a second), every rectangle sent to the LCD (lcd.c) also goes
 * out over USB MIDI SysEx, so FM-1 Big Screen (github.com/pfkellogg/fm1-mirror) shows the screen big. screen_mirror.c
 * makes the messages; this is the glue: the hello from usb.c sysex_byte, sending through usb.c's SysEx ring without
 * ever waiting on it, and the main loop's poll. The firmware's name goes out as the sound's name. With nobody asking it
 * does nothing. USB only.
 *
 * Big Knobs (host -> FM-1): F0 7D 'F' 'S' 04 e n F7 turns encoder e (0 SELECT, 1 ALGORITHM, 2..5 KNOB 1..4, 6 PRESETS)
 *   n clicks (7-bit signed: 1..63 clockwise, 127..65 = -1..-63), as if turned by hand;
 *   F0 7D 'F' 'S' 06 lo hi F7 sets MASTER (0..1023, lo + hi * 128) until the real knob moves.
 * Remote panel (host -> FM-1): F0 7D 'F' 'S' 07 id down F7 presses (down 1) or lets go (0) button or key id (0..13 the
 *   buttons, 14..40 the keys F3..G5: FM1_KEYMAP's ids), as a finger would: into the scan before its debounce, so holds
 *   and combinations work. Everything held is let go when the app stops asking.
 * Key Lights (FM-1 -> host): F0 7D 'F' 'S' 05 k0 k1 k2 k3 b0 b1 [g0 g1 g2 g3 h0 h1] F7, while an app asks: the lit
 *   LEDs, keys (bit k = key k, F3 .. G5, 7 bits a byte, k0 first) and buttons (bit i = button id i, 0..13); then, where
 *   the firmware has them (FM1BS_GLOW), the softer glows the same way (dim, breathing, mid-level LEDs that aren't fully
 *   lit). When they change, at most every 20 ms, and once a second.
 */
#ifndef FM1BS_SOUND
#define FM1BS_SOUND FM1BS_NAME                   /* a firmware with no sound name for us: its own name */
#endif
#ifndef FM1BS_BUFFER
#define FM1BS_BUFFER 6144u
#endif
#define SM_BUFFER FM1BS_BUFFER
#define SM_CAPS 15u                              /* the v2 panel: presses in (04 06 07), lights (05), knob names (08), the real knobs (09 0A) */
#include "screen_mirror.c"

static uint16_t fm1bs_row[240];                 /* one row, back in RGB565 order (the LCD's buffers are byte-swapped) */
static uint8_t fm1bs_lost;                      /* rows dropped: the whole screen again when there's room */
static uint32_t fm1bs_full_at;                  /* the last whole-screen redraw asked for (at most twice a second) */

/* One SysEx message into usb.c's ring, or -2 (busy) when it has no room for all of it: never waits */
static int fm1bs_wire_send(const uint8_t *m, unsigned n)
{
#if SLOOP_WIFI
    if (wf_net()) {                              /* a computer on Wi-Fi asked last (wifi.c) */
        if (wf_room() < n)
            wf_turn();
        if (wf_room() < n)
            return -2;
        return ota_wire_send(m, n) ? -1 : 0;
    }
#endif
    if (!usb.config)
        return -1;
    if (SXQ - (so_w - so_r) < (n + 2u) / 3u + 1u)
        return -2;
    return ota_wire_send(m, n) ? -1 : 0;
}

/* Skip a row piece the viewer already has: a firmware like S1Vave redraws about five screens a second while it plays, but under 2% of
 * those pixels change. Each screen row remembers 4 pieces sent (x, width, checksum); a piece with the same x and width
 * and the same checksum is skipped; a piece sent invalidates the others it overlaps on its row, so the viewer is never
 * left with an old picture; a full redraw (new viewer, rows dropped) forgets them all. 240 x 4 x 8 bytes = 7.5 KB. */
#ifndef FM1BS_SKIP
#define FM1BS_SKIP 1
#endif
#if FM1BS_SKIP
#define FM1BS_SLOTS 4u
static struct { uint8_t x, w, on, rr; uint32_t sum; } fm1bs_seen[240][FM1BS_SLOTS];
static void fm1bs_forget(void)
{
    uint32_t y, i;
    for (y = 0; y < 240u; y++)
        for (i = 0; i < FM1BS_SLOTS; i++)
            fm1bs_seen[y][i].on = 0;
}
static uint32_t fm1bs_sum(const uint16_t *p, uint32_t n)
{
    uint32_t h = 2166136261u, i;
    for (i = 0; i < n; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}
#endif

/* lcd.c: a rectangle about to go to the LCD; px (byte-swapped, stride pixels a row) or, for a fill, NULL and the
 * colour c */
#ifndef FM1BS_RECT_MS
#define FM1BS_RECT_MS 400u   /* longest a single rectangle may hold the screen (a firmware drawing big areas at once: more) */
#endif
static void fm1bs_lcd(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint16_t *px, uint32_t stride, uint16_t c)
{
    uint32_t r, i, start = fm1_ms;
    if (!sm_on() || fm1bs_lost || x >= 240u || y >= 240u)
        return;
    if (x + w > 240u)
        w = 240u - x;
    if (y + h > 240u)
        h = 240u - y;
    for (r = 0; r < h; r++) {
        uint32_t t0 = fm1_ms;
        if (fm1_ms - start > FM1BS_RECT_MS) {          /* the host isn't keeping up: never hold the screen longer */
            fm1bs_lost = 1;
            return;
        }
        for (i = 0; i < w; i++)
            fm1bs_row[i] = px ? (uint16_t)((px[r * stride + i] >> 8) | (px[r * stride + i] << 8)) : c;
#if FM1BS_SKIP
        {
            uint32_t sum = fm1bs_sum(fm1bs_row, w), k, hit = FM1BS_SLOTS;
            for (k = 0; k < FM1BS_SLOTS; k++)
                if (fm1bs_seen[y + r][k].on && fm1bs_seen[y + r][k].x == x && fm1bs_seen[y + r][k].w == w)
                    hit = k;
            if (hit < FM1BS_SLOTS && fm1bs_seen[y + r][hit].sum == sum)
                continue;                               /* the viewer has this piece already */
            while (!sm_rows(fm1bs_row, x, y + r, w, 1)) {
                sm_poll(fm1_ms, fm1bs_wire_send);
                if (fm1_ms - t0 > 60u) {
                    fm1bs_lost = 1;
                    return;
                }
            }
            for (k = 0; k < FM1BS_SLOTS; k++)           /* the pieces it covered (part of) are no longer what's shown */
                if (k != hit && fm1bs_seen[y + r][k].on && fm1bs_seen[y + r][k].x < x + w && x < (uint32_t)fm1bs_seen[y + r][k].x + fm1bs_seen[y + r][k].w)
                    fm1bs_seen[y + r][k].on = 0;
            if (hit == FM1BS_SLOTS) {
                for (k = 0; k < FM1BS_SLOTS && fm1bs_seen[y + r][k].on; k++)
                    ;
                if (k == FM1BS_SLOTS) {
                    k = fm1bs_seen[y + r][0].rr;
                    fm1bs_seen[y + r][0].rr = (uint8_t)((k + 1u) % FM1BS_SLOTS);
                }
                hit = k;
            }
            fm1bs_seen[y + r][hit].x = (uint8_t)x;
            fm1bs_seen[y + r][hit].w = (uint8_t)w;
            fm1bs_seen[y + r][hit].sum = sum;
            fm1bs_seen[y + r][hit].on = 1;
        }
#else
        while (!sm_rows(fm1bs_row, x, y + r, w, 1)) {   /* full: send some, briefly; else the whole screen later */
            sm_poll(fm1_ms, fm1bs_wire_send);
            if (fm1_ms - t0 > 60u) {
                fm1bs_lost = 1;
                return;
            }
        }
#endif
    }
}

#define FM1BS_SEND fm1bs_wire_send
#define FM1BS_LISTENING sm_name_live
#define FM1BS_PANEL_V2 sm_v2_panel()     /* a viewer with the v2 panel is looking: the lights as 'B' 'S' 05 too */
#include "fm1bs_panel.c"                         /* Big Knobs, Key Lights, the remote presses */

int fm1bs_sysex(const uint8_t *m, unsigned n)
{
    if (m[2] == 'B' && n > 4u && m[4] != 4u && m[4] != 6u && m[4] != 7u)
        return sm_sysex(m, n);                   /* version 2: the hello (and nothing else of the panel's) */
    if (fm1bs_panel_sysex(m, n))
        return 1;
    return sm_sysex(m, n);
}

/* main loop: send what's queued; a new viewer (or rows dropped) gets the whole screen redrawn */
static void fm1bs_service(void)
{
    static uint32_t named_at;
    sm_poll(fm1_ms, fm1bs_wire_send);
    if (fm1_ms - named_at >= 100u) {
        named_at = fm1_ms;
#ifndef FM1BS_NO_NAME
        sm_name(FM1BS_SOUND, fm1_ms, fm1bs_wire_send);   /* the sound playing (or the firmware's name) */
#endif
    }
    fm1bs_panel_service();
#if SLOOP_WIFI && FM1BS_SKIP
    {                                            /* the cable or Wi-Fi: another viewer, who has nothing yet */
        static uint8_t net_was;
        uint8_t net = wf_net() ? 1u : 0u;
        if (net != net_was) {
            net_was = net;
            fm1bs_lost = 1;
        }
    }
#endif
    if (sm_take_full_request() || (fm1bs_lost && sm_on() && fm1_ms - fm1bs_full_at >= 500u)) {
        fm1bs_lost = 0;
        fm1bs_full_at = fm1_ms;
#if FM1BS_SKIP
        fm1bs_forget();                          /* (the whole screen goes out again) */
#endif
        fm1bs_redraw();
    }
}
