/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (c) 2026 Patrick F. Kellogg
 *
 * Volume Clamping's buttons (MAX VOL before; the cap itself: volcap.c, applied in fx.c). After ui_input.c (panel, ui_say, settings_later),
 * before main.c, which calls vcap_service from the MASTER read; tests/vol_cap_test.c drives it on the host. */
/* Volume Clamping, the kid-safe volume cap (volcap.c): hold ENV + LFO 1 s and the screen shows the cap; still holding
 * them, turn MASTER and the cap follows it ("VOL CLAMP 45%"), heard as MASTER plays it (no cap while setting); let go: kept
 * (saved with the settings once stopped and quiet). MASTER right up (97 %+) = OFF. ENV and LFO are the only two
 * buttons with nothing on a hold (no layer, no lock: GLO / SEQ / FX + HOME lock a layer, OCT- + OCT+ is octave 0 then
 * UPDATE MODE in 5 s, REC held clears a track, HOME held opens the menu), and the cap changes only when MASTER moves
 * by 4 % while both have been held for 1 s: two buttons pressed by chance, or the knob turned alone, change nothing.
 * k10: MASTER as read (0..1023, smoothed), not the editor's LIVE level */
UI_SMALL static void vcap_service(uint32_t k10)
{
    static uint32_t t0, k_at = 0xFFFFu, setting, pend, shown_at;
    uint32_t both = (1u << panel.btn[B_ENV]) | (1u << panel.btn[B_LFO]);
    char b[16];
    if ((fm1_in.buttons & both) != both || ui.menu) {
        if (setting) {                                  /* let go: the new cap */
            vol_cap_pct = (uint8_t)pend;
            vcap_text(b, pend);
            ui_say(b, pend < VCAP_OFF ? " SET" : "");
            settings_later = 1;                         /* (project.c: written once stopped and quiet) */
        }
        if (setting || k_at != 0xFFFFu)
            vol_cap_g = (uint16_t)vcap_gain(vol_cap_pct);
        setting = 0;
        k_at = 0xFFFFu;
        t0 = fm1_ms;
        return;
    }
    if (fm1_ms - t0 < 1000u)
        return;
    if (k_at == 0xFFFFu) {                              /* held 1 s: where MASTER is now */
        k_at = k10;
        pend = vol_cap_pct;
        shown_at = fm1_ms - 1000u;
    }
    if (!setting && (k10 + 40u < k_at || k10 > k_at + 40u)) {
        setting = 1;                                    /* MASTER turned: the cap follows it, heard uncapped */
        vol_cap_g = 4096u;
    }
    if (setting && vcap_pct_of_k10(k10) != pend) {
        pend = vcap_pct_of_k10(k10);
        shown_at = fm1_ms - 1000u;
    }
    if (fm1_ms - shown_at >= 250u) {                    /* the cap on the screen while they are held */
        shown_at = fm1_ms;
        vcap_text(b, pend);
        ui_message(b);
    }
}

/* Volume Clamping set from FM-1 Big Screen (fm1bs_panel.c: F0 7D 'F' 'S' 0F v F7, taken in the main loop): v as
 * vcap_of_app reads it, kept like a cap set with the buttons (on the screen "VOL CLAMP 45% SET" / "VOL CLAMP OFF",
 * saved once stopped and quiet). The same value again: nothing (no message, no write) */
UI_SMALL static void vcap_from_app(uint32_t v)
{
    uint32_t p = vcap_of_app(v);
    char b[16];
    if (p == vol_cap_pct)
        return;
    vol_cap_pct = (uint8_t)p;
    vol_cap_g = (uint16_t)vcap_gain(p);
    vcap_text(b, p);
    ui_say(b, p < VCAP_OFF ? " SET" : "");
    settings_later = 1;
}
