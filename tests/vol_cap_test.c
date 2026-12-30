/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 Patrick F. Kellogg */
/* Volume Clamping (MAX VOL before), the kid-safe volume cap (firmware/src/volcap.c, volcap_ui.c, fx.c, the settings' side record in ui.c /
 * project.c), on the host with the real storage.c / project.c on a RAM image of the NOR (tests/editor_host.c):
 *   the mapping   OFF changes nothing (every master level exactly), MASTER right up under a cap = the level MASTER had
 *                 at the cap's position, monotonic, never below 10 %, 97 %+ snaps to OFF; the screen's text
 *   the settings  an empty flash: OFF; a settings object an older SLOOP wrote (its 80-byte side record, the rest
 *                 erased): OFF and its favourites kept; a cap saved and read back at power-on; written only when it
 *                 changed; a damaged record: OFF
 *   the buttons   ENV alone, a short hold, a hold without turning, the menu: no change; ENV + LFO held 1 s and MASTER
 *                 turned: the cap follows (heard uncapped meanwhile), kept on release, saved once stopped; MASTER right
 *                 up: OFF
 *   the sound     a note at MASTER full under a 45 % cap is as loud as at MASTER 45 % without one (mix_block, the codec)
 *   the app       FM-1 Big Screen's FS 0F (fm1bs_panel.c, as felucca.c builds it): set, ask, the answer, the cap said
 *                 again when it changes (the buttons too), only while an app listens; other FS messages untouched
 *   the LED       on: PLAY's red LED glows (the dim layer) while stopped, lit as before while playing; off: no glow
 * Exit status: failed checks. */
#include "editor_host.c"
#include "../firmware/src/volcap_ui.c"

/* fm1bs_panel.c as felucca.c builds it (Volume Clamping), its sending caught here */
static uint8_t sent[16][8];
static unsigned n_sent, sent_len[16];
static int app_listening, wire_busy;
static int test_send(const uint8_t *m, unsigned n)
{
    if (wire_busy)
        return -2;
    if (n_sent < 16u && n <= 8u) {
        memcpy(sent[n_sent], m, n);
        sent_len[n_sent] = n;
    }
    n_sent++;
    return 0;
}
#define FM1BS_SEND test_send
#define FM1BS_LISTENING app_listening
#define FM1BS_NO_KNOBS
#define FM1BS_NO_LIGHTS
#define FM1BS_VOLCLAMP 1
#define FM1BS_VOLCLAMP_GET() vcap_report(vol_cap_pct)
#define FM1BS_VOLCLAMP_SET(v) vcap_from_app(v)
#include "../firmware/src/fm1bs_panel.c"

static int said(unsigned i, uint32_t v)                  /* message i sent was F0 7D 'F' 'S' 0F v F7 */
{
    static const uint8_t h[5] = {0xF0, 0x7D, 'F', 'S', 0x0F};
    return i < n_sent && sent_len[i] == 7u && !memcmp(sent[i], h, 5) && sent[i][5] == v && sent[i][6] == 0xF7;
}
static int app_msg(const uint8_t *m, unsigned n)          /* as usb.c hands it over, then a main-loop pass */
{
    int r = fm1bs_panel_sysex(m, n);
    fm1bs_panel_service();
    return r;
}
static int play_glow(void)                                /* PLAY's LED in the dim layer, and lit */
{
    uint8_t q = led_pos[panel.btn[B_PLAY]];
    return (fm1_led_dim[q >> 3] >> (q & 7u) & 1u) | (fm1_led[q >> 3] >> (q & 7u) & 1u) << 1;
}

static int fails;
static void check(int c, const char *what) { printf("vol_cap: %-96s %s\n", what, c ? "ok" : "FAIL"); fails += !c; }

static uint32_t bit(uint32_t b) { return 1u << panel.btn[b]; }

/* an older SLOOP's save: the same settings object, its side record 80 bytes (theme + favourites), nothing after */
static void save_as_older(void)
{
    persist_t p;
    persist_fill(&p);
    side_fill(&side_out);
    st_side = &side_out;
    st_side_len = 80u;
    st_save3(OBJ_SETTINGS, &p, sizeof p, &dsu, sizeof dsu, 0, 0);
    st_side = 0;
}

static void power_on(void)                                /* the RAM as after a power-off, then the boot's read */
{
    vol_cap_pct = 77;                                     /* (garbage: the boot must set it) */
    vol_cap_g = 1234;
    persist_boot();
}

/* the peak of the codec's output for a held sine at master level m with cap gain g */
static int32_t peak_at(uint32_t m, uint32_t g)
{
    static int32_t o[2 * CTL];
    track_t *t = &trk[0];
    uint32_t b, i;
    int32_t pk = 0;
    host_tracks_init();
    for (i = 0; i < NVOICE; i++)
        memset(&t->v[i], 0, sizeof t->v[i]);
    t->nmono = 0, t->mono_note = 0;
    host_preset(t, 0, 3);
    t->p[P_E0] = 3, t->p[P_E1] = 0, t->p[P_E2] = 0, t->p[P_E3] = 0, t->p[P_E4] = 127, t->p[P_E5] = 0;
    t->p[P_E6] = 0, t->p[P_DIST] = 0, t->p[P_ED_PIT] = 0;
    t->p[P_ATK] = 0, t->p[P_DEC] = 127, t->p[P_SUS] = 127, t->p[P_REL] = 60;
    t->p[P_CHOR] = t->p[P_DLY] = t->p[P_REV] = 0;
    song.master_q12 = m;
    vol_cap_g = (uint16_t)g;
    master_cur = -1;
    for (b = 0; b < 4; b++)
        mix_block(o, CTL);
    trk_note_on(t, 60, 100);
    for (b = 0; b < 400; b++) {
        mix_block(o, CTL);
        if (b > 200)
            for (i = 0; i < 2 * CTL; i++)
                if (o[i] > pk || -o[i] > pk)
                    pk = o[i] > 0 ? o[i] : -o[i];
    }
    trk_note_off(t, 60);
    for (b = 0; b < 400; b++)
        mix_block(o, CTL);
    vol_cap_g = 4096u;
    return pk;
}

int main(void)
{
    char b[24];
    uint32_t k, p;
    int ok;

    /* ---- the mapping */
    ok = vcap_gain(VCAP_OFF) == 4096u;
    for (k = 0; k <= 4200u; k++)
        ok &= vcap_apply((int32_t)k, vcap_gain(VCAP_OFF)) == (int32_t)k;
    check(ok, "OFF (100 %): every master level 0..4200 exactly as it was (no change for anyone who never sets it)");
    ok = 1;
    for (p = VCAP_MIN; p < VCAP_OFF; p++) {
        uint32_t kp = p * 1023u / 100u, want = (kp * kp) >> 8;
        int32_t got = vcap_apply((int32_t)((1023u * 1023u) >> 8), vcap_gain(p));
        ok &= got >= (int32_t)want - 12 && got <= (int32_t)want + 12;
        ok &= vcap_gain(p) > vcap_gain(p - 1u) || p == VCAP_MIN;
    }
    check(ok, "a cap of p %: MASTER right up gives the level MASTER had at p % of its travel (within 12 / 4096), monotonic");
    ok = 1;
    for (k = 0; k < 1023u; k++)
        ok &= vcap_apply((int32_t)((k * k) >> 8), vcap_gain(45)) <= vcap_apply((int32_t)(((k + 1) * (k + 1)) >> 8), vcap_gain(45));
    check(ok, "scaled, not clipped: under a cap the level still rises over MASTER's whole travel");
    check(vcap_pct_of_k10(0) == VCAP_MIN && vcap_pct_of_k10(40) == VCAP_MIN && vcap_pct_of_k10(460) == 45u &&
          vcap_pct_of_k10(980) == 96u && vcap_pct_of_k10(992) == VCAP_OFF && vcap_pct_of_k10(1023) == VCAP_OFF,
          "MASTER's reading as a cap: never below 10 %, 460 = 45 %, 97 % and up = OFF");
    vcap_text(b, 45);
    ok = !strcmp(b, "VOL CLAMP 45%");
    vcap_text(b, 10);
    ok &= !strcmp(b, "VOL CLAMP 10%");
    vcap_text(b, 100);
    ok &= !strcmp(b, "VOL CLAMP OFF");
    vcap_text(b, 99);
    ok &= !strcmp(b, "VOL CLAMP 99%") && strlen("VOL CLAMP 99% SET") < sizeof ui.msg;
    check(ok, "the screen: VOL CLAMP 45% / VOL CLAMP 10% / VOL CLAMP OFF (and VOL CLAMP 99% SET fits ui.msg)");

    /* ---- the settings */
    harness_init();
    check(vol_cap_pct == VCAP_OFF && vol_cap_g == 4096u, "an empty flash (a first install): OFF");
    for (k = 0; k < FAV_N; k++) fav[k] = FAV_NONE;
    fav[0] = 7, fav[1] = 9;
    vol_cap_pct = 45;                                     /* (in RAM only: an older SLOOP never writes it) */
    save_as_older();
    for (k = 0; k < FAV_N; k++) fav[k] = FAV_NONE;
    power_on();
    check(vol_cap_pct == VCAP_OFF && vol_cap_g == 4096u && fav[0] == 7 && fav[1] == 9,
          "settings an older SLOOP wrote (an 80-byte side record, the rest erased): OFF, its favourites kept");
    vol_cap_pct = 45;
    k = fl_erases;
    settings_save();
    ok = fl_erases > k;
    power_on();
    ok &= vol_cap_pct == 45u && vol_cap_g == vcap_gain(45) && fav[0] == 7 && fav[1] == 9;
    check(ok, "a cap of 45 % saved (the settings written because it changed) and read back at power-on, favourites too");
    k = fl_erases;
    settings_save();
    check(fl_erases == k, "nothing changed: no flash write");
    {   /* damaged: the check byte */
        st_hdr_t h;
        int c = st_current(OBJ_SETTINGS, &h);
        nor[st_sector(OBJ_SETTINGS, (uint32_t)c) + ST_SIDE_OFF + 80u + 5u] ^= 0x10u;   /* (inv: bits only cleared) */
        power_on();
        check(c >= 0 && vol_cap_pct == VCAP_OFF && vol_cap_g == 4096u && fav[0] == 7, "a damaged Volume Clamping record: OFF (the favourites still read)");
    }
    vol_cap_pct = 45;
    save_as_older();                                     /* an older SLOOP installed again over it: it saves */
    power_on();
    check(vol_cap_pct == VCAP_OFF, "back to an older SLOOP and its save: the cap is forgotten (OFF), nothing else breaks");

    /* ---- the buttons (as main.c calls it: every pass, MASTER's reading) */
    harness_init();
    ui.menu = 0;
    fm1_in.buttons = 0;
    settings_later = 0;
#define RUN(ms, kk) do { uint32_t e_ = fm1_ms + (ms); while (fm1_ms < e_) { vcap_service(kk); fm1_ms += 4; } } while (0)
    RUN(100, 1023);
    fm1_in.buttons = bit(B_ENV);                        /* ENV alone, MASTER turned */
    RUN(1500, 1023);
    RUN(500, 300);
    fm1_in.buttons = 0;
    RUN(100, 300);
    check(vol_cap_pct == VCAP_OFF && vol_cap_g == 4096u && !settings_later, "ENV alone held and MASTER turned: nothing");
    fm1_in.buttons = bit(B_ENV) | bit(B_LFO);           /* both, but MASTER turned before 1 s */
    RUN(500, 300);
    RUN(400, 700);
    fm1_in.buttons = 0;
    RUN(100, 700);
    check(vol_cap_pct == VCAP_OFF && !settings_later, "ENV + LFO held under 1 s while MASTER turns: nothing");
    fm1_in.buttons = bit(B_ENV) | bit(B_LFO);           /* both held 1.5 s, MASTER left alone: the cap shown */
    ui.msg_t = 0;
    RUN(1500, 700);
    ok = ui.msg_t && !strcmp(ui.msg, "VOL CLAMP OFF");
    RUN(500, 715);                                     /* (a pot's jitter: under 4 %) */
    fm1_in.buttons = 0;
    RUN(100, 715);
    check(ok && vol_cap_pct == VCAP_OFF && !settings_later, "ENV + LFO held without turning MASTER: VOL CLAMP OFF shown, nothing changes");
    fm1_in.buttons = bit(B_ENV) | bit(B_LFO);
    ui.menu = 1;
    RUN(1500, 1023);
    RUN(500, 460);
    fm1_in.buttons = 0;
    ui.menu = 0;
    RUN(100, 460);
    check(vol_cap_pct == VCAP_OFF && !settings_later, "in the HOME menu: nothing");
    vol_cap_pct = VCAP_OFF;                             /* set it: held 1 s, MASTER from the top down to 45 % */
    fm1_in.buttons = bit(B_ENV) | bit(B_LFO);
    RUN(1200, 1023);
    for (k = 1023; k > 460; k -= 3) {
        vcap_service(k);
        fm1_ms += 4;
    }
    RUN(600, 460);
    ok = vol_cap_g == 4096u && !strcmp(ui.msg, "VOL CLAMP 45%") && vol_cap_pct == VCAP_OFF;
    fm1_in.buttons = bit(B_LFO);                        /* ENV let go first */
    RUN(100, 460);
    fm1_in.buttons = 0;
    RUN(100, 460);
    check(ok, "ENV + LFO held 1 s, MASTER turned to 45 %: VOL CLAMP 45% on the screen, heard uncapped while setting");
    check(vol_cap_pct == 45u && vol_cap_g == vcap_gain(45) && settings_later && !strcmp(ui.msg, "VOL CLAMP 45% SET"),
          "let go: the cap is 45 % (VOL CLAMP 45% SET), to be saved");
    for (k = 0; k < 700; k++) {                         /* stopped and quiet: written (project.c sections_flush) */
        ui_frame();
        vcap_service(460);
    }
    power_on();
    check(vol_cap_pct == 45u && vol_cap_g == vcap_gain(45), "saved once stopped and quiet: 45 % after a power-off");
    fm1_in.buttons = bit(B_ENV) | bit(B_LFO);           /* clear it: MASTER right up */
    RUN(1200, 460);
    for (k = 460; k < 1023; k += 3) {
        vcap_service(k);
        fm1_ms += 4;
    }
    RUN(300, 1023);
    fm1_in.buttons = 0;
    RUN(100, 1023);
    check(vol_cap_pct == VCAP_OFF && vol_cap_g == 4096u && !strcmp(ui.msg, "VOL CLAMP OFF"), "MASTER right up while setting: VOL CLAMP OFF");
    for (k = 0; k < 700; k++)
        ui_frame();
    power_on();
    check(vol_cap_pct == VCAP_OFF, "OFF saved: OFF after a power-off");

    {   /* from the Big Screen app (factory glue, fm1bs_panel.c): 07 presses ENV (id 4) and LFO (id 5) go through the key
         * scan into fm1_in.buttons like real presses, and 06 sets MASTER in one jump (fm1_adc_read returns it), smoothed
         * by main.c's IIR (knob += (a * 16 - knob) / 8) before vcap_service: the whole cap set with no hands on the FM-1 */
        int32_t knob = 1023 * 16, a = 1023;
        check(panel.btn[B_ENV] == 4u && panel.btn[B_LFO] == 5u, "the app's ids: ENV = 4, LFO = 5 (the default panel)");
        fm1_in.buttons = (1u << 4) | (1u << 5);
        for (k = 0; k < 2000u; k++) {
            if (k == 400u) a = 300;                       /* an 06 at 1.6 s: MASTER 300 (29 %) */
            knob += (a * 16 - knob) / 8;
            vcap_service((uint32_t)(knob / 16));
            fm1_ms += 4;
        }
        ok = vol_cap_g == 4096u && !strcmp(ui.msg, "VOL CLAMP 29%");
        fm1_in.buttons = 0;
        RUN(100, 300);
        check(ok && vol_cap_pct == 29u && vol_cap_g == vcap_gain(29),
              "from the app: 07 ENV + LFO down, then 06 MASTER 300: VOL CLAMP 29% shown, kept on 07 up");
        fm1_in.buttons = (1u << 4) | (1u << 5);
        RUN(1200, 300);
        RUN(400, 1023);                                  /* an 06 of 1023: OFF */
        fm1_in.buttons = 0;
        RUN(100, 1023);
        check(vol_cap_pct == VCAP_OFF, "from the app: 06 MASTER 1023 while held clears it (VOL CLAMP OFF)");
    }

    /* ---- FM-1 Big Screen's Volume Clamping message (FS 0F) */
    ok = vcap_of_app(0) == VCAP_OFF && vcap_of_app(127) == VCAP_OFF && vcap_of_app(100) == VCAP_OFF &&
         vcap_of_app(126) == VCAP_OFF && vcap_of_app(1) == VCAP_MIN && vcap_of_app(9) == VCAP_MIN &&
         vcap_of_app(10) == 10u && vcap_of_app(33) == 33u && vcap_of_app(99) == 99u && vcap_of_app(0x80u | 33u) == 33u;
    ok &= vcap_report(VCAP_OFF) == 0u && vcap_report(33) == 33u && vcap_report(10) == 10u && vcap_report(99) == 99u &&
          vcap_report(0) == 0u && vcap_report(200) == 0u;
    check(ok, "the app's value as a cap (10..99 as is, 1..9 = 10, 0 and 100..127 OFF) and the report (0 OFF, else the %)");
    harness_init();
    ui.menu = 0;
    fm1_in.buttons = 0;
    fm1_ms += 5000u;
    vcap_service(1023);
    fm1bs_panel_service();                                /* (the first pass: nobody listening, nothing said) */
    check(n_sent == 0u && vol_cap_pct == VCAP_OFF, "no app listening: nothing sent");
    {
        static const uint8_t ask[6] = {0xF0, 0x7D, 'F', 'S', 0x0F, 0xF7};
        static const uint8_t set33[7] = {0xF0, 0x7D, 'F', 'S', 0x0F, 33, 0xF7};
        static const uint8_t set33b[7] = {0xF0, 0x7D, 'F', 'S', 0x0F, 33, 0xF7};
        static const uint8_t set5[7] = {0xF0, 0x7D, 'F', 'S', 0x0F, 5, 0xF7};
        static const uint8_t off0[7] = {0xF0, 0x7D, 'F', 'S', 0x0F, 0, 0xF7};
        static const uint8_t off127[7] = {0xF0, 0x7D, 'F', 'S', 0x0F, 127, 0xF7};
        static const uint8_t bad8[8] = {0xF0, 0x7D, 'F', 'S', 0x0F, 33, 0, 0xF7};
        static const uint8_t hello[6] = {0xF0, 0x7D, 'F', 'S', 0x00, 0xF7};
        uint32_t e0;
        n_sent = 0;
        settings_later = 0;
        ok = app_msg(ask, 6) == 1 && n_sent == 1u && said(0, 0) && vol_cap_pct == VCAP_OFF && !settings_later;
        check(ok, "asked (F0 7D 'F' 'S' 0F F7): answers 0F 00 (OFF), changes nothing");
        app_listening = 1;
        n_sent = 0;
        ui.msg_t = 0;
        ok = app_msg(set33, 7) == 1 && vol_cap_pct == 33u && vol_cap_g == vcap_gain(33) && settings_later &&
             !strcmp(ui.msg, "VOL CLAMP 33% SET") && n_sent == 1u && said(0, 33);
        fm1bs_panel_service();
        check(ok && n_sent == 1u, "set to 33 % (0F 21): clamped, VOL CLAMP 33% SET on the screen, to be saved, answered 0F 21 once");
        for (k = 0; k < 700; k++)                         /* stopped and quiet: written */
            ui_frame();
        power_on();
        check(vol_cap_pct == 33u && vol_cap_g == vcap_gain(33), "set from the app: saved, 33 % after a power-off");
        settings_later = 0;
        n_sent = 0;
        e0 = fl_erases;
        ok = app_msg(set33b, 7) == 1 && !settings_later && n_sent == 1u && said(0, 33);
        for (k = 0; k < 700; k++)
            ui_frame();
        check(ok && fl_erases == e0, "the same 33 % again: answered, no message, no flash write");
        n_sent = 0;
        ok = app_msg(set5, 7) == 1 && vol_cap_pct == VCAP_MIN && said(0, 10);
        check(ok, "5 % asked: the lowest, 10 % (answered 0F 0A)");
        n_sent = 0;
        ok = app_msg(off0, 7) == 1 && vol_cap_pct == VCAP_OFF && vol_cap_g == 4096u && !strcmp(ui.msg, "VOL CLAMP OFF") && said(0, 0);
        app_msg(set33, 7);
        n_sent = 0;
        ok &= app_msg(off127, 7) == 1 && vol_cap_pct == VCAP_OFF && said(0, 0);
        check(ok, "0 and 127: OFF (VOL CLAMP OFF, answered 0F 00)");
        n_sent = 0;
        wire_busy = 1;                                    /* usb.c's ring full: the answer waits, never lost */
        app_msg(set33, 7);
        ok = n_sent == 0u && vol_cap_pct == 33u;
        wire_busy = 0;
        fm1bs_panel_service();
        check(ok && n_sent == 1u && said(0, 33), "the ring full: the answer goes at the next pass");
        n_sent = 0;
        ok = app_msg(bad8, 8) == 0 && app_msg(hello, 6) == 0 && n_sent == 0u && vol_cap_pct == 33u;
        check(ok, "another length, a hello: not taken (the screen mirror's), nothing said");
        /* the buttons on the FM-1 change it: the app hears it */
        n_sent = 0;
        fm1_in.buttons = bit(B_ENV) | bit(B_LFO);
        for (k = 0; k < 300u; k++) { vcap_service(460); fm1bs_panel_service(); fm1_ms += 4; }
        for (k = 460; k > 200; k -= 3) { vcap_service(k); fm1bs_panel_service(); fm1_ms += 4; }
        for (k = 0; k < 100u; k++) { vcap_service(200); fm1bs_panel_service(); fm1_ms += 4; }
        ok = n_sent == 0u;                                /* (while held: the old cap is still the cap) */
        fm1_in.buttons = 0;
        for (k = 0; k < 25u; k++) { vcap_service(200); fm1bs_panel_service(); fm1_ms += 4; }
        check(ok && vol_cap_pct == 20u && n_sent == 1u && said(0, 20),
              "set with ENV + LFO + MASTER on the FM-1: the app is told once, on letting go (0F 14)");
        app_listening = 0;                                /* nobody listening: changes are not said ... */
        n_sent = 0;
        app_msg(off0, 7);                                 /* (a set is always answered) */
        ok = n_sent == 1u && said(0, 0);
        vol_cap_pct = 45;
        fm1bs_panel_service();
        ok &= n_sent == 1u;
        app_listening = 1;                                /* ... until one listens again */
        fm1bs_panel_service();
        check(ok && n_sent == 2u && said(1, 45), "a change while no app listens: said when one does");
    }

    /* ---- the LED: PLAY's red one glows while clamping is on. (The host's FM1_KEYMAP is empty: PLAY, id 12, put where
     * hal/fm1_input.h has it, column 10 row PA6, its red LED; column 8 row PA5, its green one, has no key) */
    harness_init();
    ui.menu = 0;
    song.playing = 0;
    ui_leds();                                            /* (its first call fills led_pos) */
    led_pos[panel.btn[B_PLAY]] = (uint8_t)(10u << 3 | 2u);
    vol_cap_pct = 33;
    ui_leds();
    ok = panel.btn[B_PLAY] == 12u && play_glow() == 1;
    vol_cap_pct = VCAP_OFF;
    ui_leds();
    ok &= play_glow() == 0;
    check(ok, "stopped: PLAY (id 12) glows (the dim layer, not lit) while clamping is on, nothing while OFF");
    vol_cap_pct = 33;
    song.playing = 1;
    {
        uint32_t lit = 0, right = 1, c;
        for (c = 0; c < BEAT_U; c += BEAT_U / 16u) {     /* through a beat: PLAY flashes as before */
            clk_pos = c;
            ui_leds();
            right &= ((play_glow() >> 1) & 1) == (play_led() != 0);
            lit += (play_glow() >> 1) & 1;
        }
        check(right && lit > 0 && lit < 16u, "playing: PLAY flashes on the beats as before (the glow only between them)");
    }
    song.playing = 0;
    vol_cap_pct = VCAP_OFF;

    /* ---- the sound */
    {
        int32_t k45 = (int32_t)peak_at((460u * 460u) >> 8, 4096u);
        int32_t full_cap = (int32_t)peak_at((1023u * 1023u) >> 8, vcap_gain(45));
        int32_t full = (int32_t)peak_at((1023u * 1023u) >> 8, 4096u);
        printf("vol_cap: peak at MASTER 45 %% %d, MASTER full under a 45 %% cap %d, MASTER full uncapped %d\n", k45, full_cap, full);
        check(k45 > 500 && full_cap >= k45 * 97 / 100 && full_cap <= k45 * 103 / 100,
              "the codec: MASTER full under a 45 % cap as loud as MASTER at 45 % without one (+-3 %)");
        check(full > full_cap * 4, "and well under MASTER full without the cap (the speaker spared)");
    }
    printf("vol_cap: %s\n", fails ? "FAILED" : "all ok");
    return fails;
}
