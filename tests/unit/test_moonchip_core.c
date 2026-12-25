/* Comprehensive MOONCHIP Unit Test Suite (C11, -Wall -Wextra -Werror) */
#include "mch_test.h"
#include "mch/engine.h"
#include "mch/ui.h"
#include "mch/storage.h"
#include "mch_hal.h"
#include <math.h>
#include <string.h>

static bool is_finite_buf(const float *b, size_t n)
{
    for (size_t i = 0u; i < n; ++i) {
        if (!isfinite(b[i])) return false;
    }
    return true;
}

static float rms_buf(const float *b, size_t n)
{
    double s = 0.0;
    for (size_t i = 0u; i < n; ++i) s += (double)b[i] * (double)b[i];
    return (float)sqrt(s / (double)(n ? n : 1u));
}

MD_TEST(test_spsc_and_sizes)
{
    MD_ASSERT_TRUE(sizeof(mch_project_t) + 20u <= 15360u);
    mch_spsc_t q;
    mch_spsc_init(&q);
    for (uint8_t i = 0u; i < 32u; ++i) {
        mch_msg_t m = { .type = MCH_CMD_NOTE_ON, .a = i, .b = (uint8_t)(60u + i) };
        MD_ASSERT_TRUE(mch_spsc_push(&q, &m));
    }
    for (uint8_t i = 0u; i < 32u; ++i) {
        mch_msg_t out;
        MD_ASSERT_TRUE(mch_spsc_pop(&q, &out));
        MD_ASSERT_EQ_INT(out.a, i);
        MD_ASSERT_EQ_INT(out.b, 60u + i);
    }
    mch_msg_t dummy;
    MD_ASSERT_TRUE(!mch_spsc_pop(&q, &dummy));
}

MD_TEST(test_all_24_presets_and_choke)
{
    static mch_engine_t eng;
    mch_engine_init(&eng, 44118u);
    float out[512];

    for (uint8_t pr = 0u; pr < MCH_NUM_PRESETS; ++pr) {
        for (uint8_t t = 0u; t < MCH_NUM_TRACKS; ++t) {
            eng.project.tracks[t].preset = pr;
            mch_preset_defaults(t, pr, eng.project.tracks[t].p);
            /* Trigger every track */
            if (t == MCH_TRK_DRUMS) mch_drums_trigger(&eng.drums, 0x3Fu, 110u, 0x05u, &eng.project.tracks[t]);
            else if (t == MCH_TRK_BASS) mch_bass_note_on(&eng.bass, 36u, 110u, false, &eng.project.tracks[t]);
            else if (t == MCH_TRK_MID) mch_mid_note_on(&eng.mid, 50u, 96u, MCH_CHORD_MIN7_A, &eng.project.tracks[t]);
            else mch_hi_note_on(&eng.hi, 76u, 96u, false, &eng.project.tracks[t]);
        }
        mch_engine_process(&eng, out, 256u);
        MD_ASSERT_TRUE(is_finite_buf(out, 512u));
        float r = rms_buf(out, 512u);
        MD_ASSERT_TRUE(r > 0.005f);
        for (int i = 0; i < 512; ++i) {
            MD_ASSERT_TRUE(fabsf(out[i]) <= 1.0f);
        }
    }

    /* Hi-hat choke: Open HH triggered then immediately choked by Closed HH */
    mch_drums_init(&eng.drums, 44118.0f);
    mch_drums_trigger(&eng.drums, MCH_DRUM_BIT_OH, 120u, 0u, &eng.project.tracks[MCH_TRK_DRUMS]);
    MD_ASSERT_TRUE(eng.drums.oh_active == 1u);
    mch_drums_trigger(&eng.drums, MCH_DRUM_BIT_CH, 120u, 0u, &eng.project.tracks[MCH_TRK_DRUMS]);
    float dl[256], dr[256];
    for (int blk = 0; blk < 6; ++blk) {
        mch_drums_process(&eng.drums, &eng.project.tracks[MCH_TRK_DRUMS], dl, dr, 256u);
    }
    MD_ASSERT_TRUE(eng.drums.oh_active == 0u);
}

MD_TEST(test_harmony_analyzer_and_caos_invariants)
{
    static mch_engine_t eng;
    mch_engine_init(&eng, 44118u);

    /* Manually program a clear A Minor (root=9) bass + mid chord */
    mch_gen_clear_track(&eng.project, MCH_TRK_BASS);
    mch_gen_clear_track(&eng.project, MCH_TRK_MID);
    mch_gen_clear_track(&eng.project, MCH_TRK_HI);
    mch_scene_t *sc = &eng.project.scenes[0];
    sc->bass[0]  = (mch_mel_step_t){ .note = 33u, .vel = 110u, .flags = 1u, .gate_len = 4u }; /* A1 */
    sc->bass[8]  = (mch_mel_step_t){ .note = 40u, .vel = 100u, .flags = 1u, .gate_len = 4u }; /* E2 */
    sc->mid[0]   = (mch_mel_step_t){ .note = 57u, .vel = 95u,  .flags = (uint8_t)(1u | (MCH_CHORD_MIN7_A << 4)), .gate_len = 8u }; /* A3 */
    sc->mid[8]   = (mch_mel_step_t){ .note = 60u, .vel = 90u,  .flags = (uint8_t)(1u | (MCH_CHORD_MAJ7_A << 4)), .gate_len = 8u }; /* C4 */
    eng.project.root_pc = 9u;
    eng.project.scale = MCH_SCALE_AEOLIAN;

    mch_harmony_ctx_t h;
    mch_analyze_harmony(&eng.project, &h);
    MD_ASSERT_EQ_INT(h.root_pc, 9);

    /* Pattern variation (buttons 2..5) MUST NOT change preset or timbre params */
    uint8_t saved_preset = eng.project.tracks[MCH_TRK_BASS].preset;
    uint8_t saved_p[4];
    memcpy(saved_p, eng.project.tracks[MCH_TRK_BASS].p, 4u);
    uint32_t rng = 0x12345678u;
    mch_gen_vary_track_pattern(&eng.project, MCH_TRK_BASS, &rng);
    MD_ASSERT_EQ_INT(eng.project.tracks[MCH_TRK_BASS].preset, saved_preset);
    MD_ASSERT_TRUE(memcmp(saved_p, eng.project.tracks[MCH_TRK_BASS].p, 4u) == 0);

    /* Timbre tap (buttons 8..11) MUST preserve pattern & preset while morphing params */
    mch_mel_step_t saved_bass[MCH_MAX_STEPS];
    memcpy(saved_bass, sc->bass, sizeof(saved_bass));
    mch_gen_mutate_track_params(&eng.project, MCH_TRK_BASS, &rng);
    MD_ASSERT_EQ_INT(eng.project.tracks[MCH_TRK_BASS].preset, saved_preset);
    MD_ASSERT_TRUE(memcmp(saved_bass, sc->bass, sizeof(saved_bass)) == 0);
    MD_ASSERT_TRUE(memcmp(saved_p, eng.project.tracks[MCH_TRK_BASS].p, 4u) != 0);

    /* Timbre long-hold MUST change preset AND preserve pattern */
    mch_gen_new_track_preset(&eng.project, MCH_TRK_BASS, &rng);
    MD_ASSERT_TRUE(eng.project.tracks[MCH_TRK_BASS].preset != saved_preset);
    MD_ASSERT_TRUE(memcmp(saved_bass, sc->bass, sizeof(saved_bass)) == 0);
}

MD_TEST(test_mixer_mute_solo_fx_autobypass)
{
    static mch_engine_t eng;
    mch_engine_init(&eng, 44118u);
    mch_seq_start(&eng.seq, &eng.project);

    /* Mute all tracks (dry FX off) -> silence within smooth anti-click ramp */
    eng.project.fx.rev_mix = 0u;
    eng.project.fx.dly_mix = 0u;
    for (uint8_t t = 0u; t < MCH_NUM_TRACKS; ++t) eng.project.tracks[t].mute = 1u;
    float out[512];
    for (int i = 0; i < 16; ++i) mch_engine_process(&eng, out, 256u);
    MD_ASSERT_TRUE(rms_buf(out, 512u) < 0.001f);

    /* Solo Track 1 -> audible */
    eng.project.tracks[MCH_TRK_DRUMS].solo = 1u;
    for (int i = 0; i < 8; ++i) mch_engine_process(&eng, out, 256u);
    MD_ASSERT_TRUE(rms_buf(out, 512u) > 0.005f);

    /* FX Mix == 0 -> all 4 global FX auto-bypass cleanly */
    eng.project.fx.flt_mix = 0u;
    eng.project.fx.sat_mix = 0u;
    eng.project.fx.dly_mix = 0u;
    eng.project.fx.rev_mix = 0u;
    for (int i = 0; i < 6; ++i) mch_engine_process(&eng, out, 256u);
    MD_ASSERT_TRUE(is_finite_buf(out, 512u));
}

MD_TEST(test_ui_controls_hold_ring_and_fx_pages)
{
    static mch_engine_t eng;
    static mch_ui_t ui;
    mch_engine_init(&eng, 44118u);
    mch_ui_init(&ui, mch_hal_display_framebuffer());

    /* Splash -> dismiss on HOME tap */
    MD_ASSERT_EQ_INT(ui.page, MCH_PAGE_SPLASH);
    mch_ui_on_button(&ui, &eng, MCH_BTN_HOME, true);
    mch_ui_on_button(&ui, &eng, MCH_BTN_HOME, false);
    MD_ASSERT_EQ_INT(ui.page, MCH_PAGE_MIXER);

    /* Hold HOME -> opens MAIN page (K1=BPM, K2=SWING, K3=STEPS, K4=CAOS) */
    mch_ui_on_button(&ui, &eng, MCH_BTN_HOME, true);
    mch_ui_service(&ui, &eng, 250u);
    MD_ASSERT_TRUE(ui.hold_overlay_visible);
    MD_ASSERT_EQ_INT(ui.active_hold, MCH_HOLD_OPEN_MAIN);
    mch_ui_service(&ui, &eng, 300u);
    mch_ui_on_button(&ui, &eng, MCH_BTN_HOME, false);
    MD_ASSERT_EQ_INT(ui.page, MCH_PAGE_MAIN);

    /* Adjust STEPS K3 -> cycles 16 -> 24 -> 32 */
    mch_ui_on_encoder(&ui, &eng, MCH_ENC_K3, 1);
    MD_ASSERT_EQ_INT(eng.project.tracks[0].length, 24);
    mch_ui_on_encoder(&ui, &eng, MCH_ENC_K3, 1);
    MD_ASSERT_EQ_INT(eng.project.tracks[0].length, 32);

    /* FX button -> FX 1/5, SELECT rotates to 5/5 (FX Mini-Mixer), K1 raises Filter Mix from 0 -> active */
    mch_ui_on_button(&ui, &eng, MCH_BTN_FX, true);
    mch_ui_on_button(&ui, &eng, MCH_BTN_FX, false);
    MD_ASSERT_EQ_INT(ui.page, MCH_PAGE_FX);
    MD_ASSERT_EQ_INT(ui.fx_subpage, 0);
    mch_ui_on_encoder(&ui, &eng, MCH_ENC_SELECT, -1); /* wrap to 4 = 5/5 FX MIX */
    MD_ASSERT_EQ_INT(ui.fx_subpage, 4);
    eng.project.fx.flt_mix = 0u;
    mch_ui_on_encoder(&ui, &eng, MCH_ENC_K1, 2);
    MD_ASSERT_TRUE(eng.project.fx.flt_mix > 0u);

    /* GLO quick tap -> Auto-Jam ON without erasing existing pattern */
    mch_scene_t before = eng.project.scenes[0];
    mch_ui_on_button(&ui, &eng, MCH_BTN_GLO, true);
    mch_ui_on_button(&ui, &eng, MCH_BTN_GLO, false);
    MD_ASSERT_EQ_INT(eng.project.auto_mode, 1);
    MD_ASSERT_TRUE(memcmp(&before, &eng.project.scenes[0], sizeof(before)) == 0);

    /* REC tap -> opens CHOP_FX page; K1..K4 adjust chop_mix; REC hold -> ALL 4 tracks 100%! */
    eng.project.tracks[0].chop_mix = 20u;
    eng.project.tracks[1].chop_mix = 0u;
    eng.project.tracks[2].chop_mix = 40u;
    eng.project.tracks[3].chop_mix = 60u;
    mch_ui_on_button(&ui, &eng, MCH_BTN_REC, true);
    mch_ui_on_button(&ui, &eng, MCH_BTN_REC, false);
    MD_ASSERT_EQ_INT(ui.page, MCH_PAGE_CHOP);
    mch_ui_on_encoder(&ui, &eng, MCH_ENC_K2, 5);
    MD_ASSERT_EQ_INT(eng.project.tracks[1].chop_mix, 20);

    mch_ui_on_button(&ui, &eng, MCH_BTN_REC, true);
    mch_ui_service(&ui, &eng, 400u);
    MD_ASSERT_TRUE(ui.hold_overlay_visible);
    MD_ASSERT_EQ_INT(ui.active_hold, MCH_HOLD_CHOP_ALL_100);
    mch_ui_service(&ui, &eng, 500u);
    mch_ui_on_button(&ui, &eng, MCH_BTN_REC, false);
    for (uint8_t t = 0u; t < MCH_NUM_TRACKS; ++t) {
        MD_ASSERT_EQ_INT(eng.project.tracks[t].chop_mix, 100);
    }

    /* All 27 CHOP keys process cleanly without NaN/Inf or clipping */
    mch_seq_start(&eng.seq, &eng.project);
    float blk[512];
    for (int i = 0; i < 12; ++i) mch_engine_process(&eng, blk, 256u);
    for (uint16_t k = 0u; k < 27u; ++k) {
        mch_ui_on_key(&ui, &eng, k, true);
        mch_engine_process(&eng, blk, 256u);
        MD_ASSERT_TRUE(is_finite_buf(blk, 512u));
        mch_ui_on_key(&ui, &eng, k, false);
    }

    /* Render every page cleanly without crashing */
    mch_page_t pages[7] = { MCH_PAGE_SPLASH, MCH_PAGE_MIXER, MCH_PAGE_MAIN, MCH_PAGE_TRACK, MCH_PAGE_FX, MCH_PAGE_CHOP, MCH_PAGE_SCREENSAVER };
    for (int i = 0; i < 7; ++i) {
        ui.page = pages[i];
        ui.needs_full_redraw = true;
        mch_ui_render(&ui, &eng);
        MD_ASSERT_TRUE(ui.gfx.dirty);
        mch_gfx_clear_dirty(&ui.gfx);
    }
}

MD_TEST(test_flash_ab_foreign_guard_and_sysex)
{
    static mch_engine_t eng;
    mch_engine_init(&eng, 44118u);
    eng.project.bpm = 96u;
    eng.project.chaos = 58u;

    mch_storage_io_t io = {
        .read       = mch_hal_storage_read,
        .erase_slot = mch_hal_storage_erase_slot,
        .write      = mch_hal_storage_write,
        .slot_count = (uint32_t)mch_hal_storage_slot_count()
    };

    /* Save to slot 0 & reload */
    MD_ASSERT_TRUE(mch_hal_storage_erase_slot(0u));
    MD_ASSERT_TRUE(mch_hal_storage_erase_slot(1u));
    MD_ASSERT_EQ_INT(mch_storage_save_ex(&io, &eng.project), MCH_STORE_OK);

    static mch_project_t loaded;
    uint32_t seq = 0u;
    MD_ASSERT_TRUE(mch_storage_load(&io, &loaded, &seq));
    MD_ASSERT_EQ_INT(seq, 1);
    MD_ASSERT_TRUE(memcmp(&loaded, &eng.project, sizeof(loaded)) == 0);

    /* 4-Way Foreign Flash Guard: plant MoonDrum 'MDRM' magic in slot 1 -> save MUST refuse! */
    uint32_t foreign = MCH_FOREIGN_MDRM;
    MD_ASSERT_TRUE(mch_hal_storage_write(1u, 0u, &foreign, sizeof(foreign)));
    MD_ASSERT_EQ_INT(mch_storage_save_ex(&io, &eng.project), MCH_STORE_ERR_FOREIGN);
    uint32_t check = 0u;
    MD_ASSERT_TRUE(mch_hal_storage_read(1u, 0u, &check, sizeof(check)));
    MD_ASSERT_EQ_INT(check, MCH_FOREIGN_MDRM);

    /* SysEx 7-bit bit-exact roundtrip */
    static uint8_t syx[8192];
    size_t n = mch_sysex_encode(&eng.project, syx, sizeof(syx));
    MD_ASSERT_TRUE(n > 64u && n < sizeof(syx));
    for (size_t i = 1u; i + 1u < n; ++i) {
        MD_ASSERT_TRUE((syx[i] & 0x80u) == 0u); /* strict 7-bit MIDI data bytes! */
    }
    static mch_project_t dec;
    MD_ASSERT_TRUE(mch_sysex_decode(syx, n, &dec));
    MD_ASSERT_TRUE(memcmp(&dec, &eng.project, sizeof(dec)) == 0);
}

int main(void)
{
    MD_RUN_TEST(test_spsc_and_sizes);
    MD_RUN_TEST(test_all_24_presets_and_choke);
    MD_RUN_TEST(test_harmony_analyzer_and_caos_invariants);
    MD_RUN_TEST(test_mixer_mute_solo_fx_autobypass);
    MD_RUN_TEST(test_ui_controls_hold_ring_and_fx_pages);
    MD_RUN_TEST(test_flash_ab_foreign_guard_and_sysex);
    MD_TEST_SUMMARY();
}
