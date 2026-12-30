/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Patrick F. Kellogg
 *
 * FM-1 Big Screen's panel on the M-VAVE SMK-37 (included by fm1bs_panel.c). The app knows the FM-1's panel: its
 * encoders e (0 SELECT, 1 ALGORITHM, 2..5 KNOB 1..4, 6 PRESETS), its buttons 0..13 and its keys 14..40 (F3 .. G5).
 * SLOOP knows each by its role (panel.c: B_*, EN_*), so the app's ids go through the roles, whatever KNOB LAYOUT or
 * the calibration says. The SMK-37's own extras (outer keys, pads, faders, wheels) are not on the app's panel. */
static const uint8_t FM1BS_ROLE_BTN[14] = {B_OCTDN, B_OCTUP, B_FX, B_SCL, B_ENV, B_LFO, B_EDIT, B_GLO, B_HOME, B_SAVE,
                                           B_ARP, B_SEQ, B_PLAY, B_REC};   /* the FM-1's button i (its PANEL_DEFAULT) */
static const uint8_t FM1BS_ROLE_ENC[7] = {EN_SELECT, EN_ALGO, EN_K1, EN_K2, EN_K3, EN_K4, EN_PRESET};
#define FM1BS_NAPP 7u
static uint32_t fm1bs_enc(uint32_t e, int32_t *dir) { return knob_enc(FM1BS_ROLE_ENC[e], dir); }

static volatile uint32_t fm1bs_up_btn, fm1bs_up_key;   /* let go too soon after the press: held FM1BS_MIN_PRESS_MS */
static volatile uint16_t fm1bs_press_at;
static void fm1bs_smk_press(uint32_t id, uint32_t down)
{
    volatile uint32_t *held, *up;
    uint32_t bit;
    if (id < 14u)
        held = &fm1bs_held_btn, up = &fm1bs_up_btn, bit = 1u << panel.btn[FM1BS_ROLE_BTN[id]];
    else if (id < 41u)
        held = &fm1bs_held_key, up = &fm1bs_up_key, bit = 1u << (id - 14u);
    else
        return;
    if (down) {
        *held |= bit;
        *up &= ~bit;
        fm1bs_press_at = (uint16_t)fm1_ms;
    } else if ((uint16_t)((uint16_t)fm1_ms - fm1bs_press_at) < FM1BS_MIN_PRESS_MS) {
        *up |= bit;
    } else {
        *held &= ~bit;
    }
}
static void fm1bs_smk_presses(int listening)          /* every main-loop pass (the messages come in an interrupt) */
{
    uint32_t k = fm1__lock();
    if (!listening)
        fm1bs_held_btn = fm1bs_held_key = fm1bs_up_btn = fm1bs_up_key = 0;
    else if ((fm1bs_up_btn | fm1bs_up_key) && (uint16_t)((uint16_t)fm1_ms - fm1bs_press_at) >= FM1BS_MIN_PRESS_MS) {
        fm1bs_held_btn &= ~fm1bs_up_btn;
        fm1bs_held_key &= ~fm1bs_up_key;
        fm1bs_up_btn = fm1bs_up_key = 0;
    }
    fm1__unlock(k);
}
/* the lights: the lit button LEDs; the SMK-37's keys have none, so the keys that are down (keys and pads) */
static void fm1bs_smk_lit(uint32_t *keys, uint32_t *btns)
{
    uint32_t i;
    for (i = 0; i < 14u; i++)
        if (fm1_led[panel.btn[FM1BS_ROLE_BTN[i]]])
            *btns |= 1u << i;
    *keys = fm1_in.notes & 0x07FFFFFFu;
}
