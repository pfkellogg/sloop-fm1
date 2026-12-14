/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 Patrick F. Kellogg */
/* MAX VOL, the kid-safe volume cap (firmware/src/volcap.c, volcap_ui.c, fx.c, the settings' side record in ui.c /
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
 * Exit status: failed checks. */
#include "editor_host.c"
#include "../firmware/src/volcap_ui.c"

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
    ok = !strcmp(b, "MAX VOL 45%");
    vcap_text(b, 10);
    ok &= !strcmp(b, "MAX VOL 10%");
    vcap_text(b, 100);
    ok &= !strcmp(b, "MAX VOL OFF");
    check(ok, "the screen: MAX VOL 45% / MAX VOL 10% / MAX VOL OFF");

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
        check(c >= 0 && vol_cap_pct == VCAP_OFF && vol_cap_g == 4096u && fav[0] == 7, "a damaged MAX VOL record: OFF (the favourites still read)");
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
    ok = ui.msg_t && !strcmp(ui.msg, "MAX VOL OFF");
    RUN(500, 715);                                     /* (a pot's jitter: under 4 %) */
    fm1_in.buttons = 0;
    RUN(100, 715);
    check(ok && vol_cap_pct == VCAP_OFF && !settings_later, "ENV + LFO held without turning MASTER: MAX VOL OFF shown, nothing changes");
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
    ok = vol_cap_g == 4096u && !strcmp(ui.msg, "MAX VOL 45%") && vol_cap_pct == VCAP_OFF;
    fm1_in.buttons = bit(B_LFO);                        /* ENV let go first */
    RUN(100, 460);
    fm1_in.buttons = 0;
    RUN(100, 460);
    check(ok, "ENV + LFO held 1 s, MASTER turned to 45 %: MAX VOL 45% on the screen, heard uncapped while setting");
    check(vol_cap_pct == 45u && vol_cap_g == vcap_gain(45) && settings_later && !strcmp(ui.msg, "MAX VOL 45% SET"),
          "let go: the cap is 45 % (MAX VOL 45% SET), to be saved");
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
    check(vol_cap_pct == VCAP_OFF && vol_cap_g == 4096u && !strcmp(ui.msg, "MAX VOL OFF"), "MASTER right up while setting: MAX VOL OFF");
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
        ok = vol_cap_g == 4096u && !strcmp(ui.msg, "MAX VOL 29%");
        fm1_in.buttons = 0;
        RUN(100, 300);
        check(ok && vol_cap_pct == 29u && vol_cap_g == vcap_gain(29),
              "from the app: 07 ENV + LFO down, then 06 MASTER 300: MAX VOL 29% shown, kept on 07 up");
        fm1_in.buttons = (1u << 4) | (1u << 5);
        RUN(1200, 300);
        RUN(400, 1023);                                  /* an 06 of 1023: OFF */
        fm1_in.buttons = 0;
        RUN(100, 1023);
        check(vol_cap_pct == VCAP_OFF, "from the app: 06 MASTER 1023 while held clears it (MAX VOL OFF)");
    }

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
