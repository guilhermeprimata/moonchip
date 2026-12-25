/* MOONCHIP FM-1 Main Entry Point (FM-1_708) */
#include "mch_hal.h"
#include "mch/engine.h"
#include "mch/ui.h"
#include "mch/storage.h"
#include <stdio.h>

extern void mch_fm1_bsp_boot_init(void);
extern void mch_fm1_start_irqs(void);
extern void mch_fm1_show_audio_err(void);
extern void mch_fm1_housekeeping(void);
extern void mch_fm1_wait_tick(void);
extern bool mch_fm1_midi_consume_panic(void);

static mch_engine_t g_engine;
static mch_ui_t     g_ui;

static void fm1_audio_cb(float *out_lr, uint32_t frames, void *user)
{
    mch_engine_process((mch_engine_t *)user, out_lr, frames);
}

static void update_leds(const mch_ui_t *ui, const mch_engine_t *eng)
{
    for (uint16_t b = 0u; b < MCH_BTN_COUNT; ++b) {
        mch_hal_led_set_level(b, mch_ui_btn_led(ui, eng, b));
    }
    for (uint16_t k = 0u; k < 27u; ++k) {
        mch_hal_led_set_level((uint16_t)(14u + k), mch_ui_key_led(ui, eng, k));
    }
}

int main(void)
{
    mch_fm1_bsp_boot_init();

    uint32_t sr = mch_hal_audio_sample_rate();
    mch_engine_init(&g_engine, sr);

    mch_storage_io_t sio = {
        .read       = mch_hal_storage_read,
        .erase_slot = mch_hal_storage_erase_slot,
        .write      = mch_hal_storage_write,
        .slot_count = (uint32_t)mch_hal_storage_slot_count()
    };
    if (mch_storage_load(&sio, &g_engine.project, NULL)) {
        mch_analyze_harmony(&g_engine.project, &g_engine.harmony);
        mch_engine_sync_params(&g_engine);
    }

    mch_ui_init(&g_ui, mch_hal_display_framebuffer());
    mch_ui_render(&g_ui, &g_engine);
    if (g_ui.gfx.dirty) {
        mch_hal_display_flush_rect(g_ui.gfx.dx0, g_ui.gfx.dy0,
                                   (uint16_t)(g_ui.gfx.dx1 - g_ui.gfx.dx0),
                                   (uint16_t)(g_ui.gfx.dy1 - g_ui.gfx.dy0));
        mch_gfx_clear_dirty(&g_ui.gfx);
    }

    /* Audio init MUST run with global IRQs disabled and BEFORE fm1_guard_lock_top() */
    bool audio_ok = mch_hal_audio_start(fm1_audio_cb, sr, 256u, &g_engine);
    mch_fm1_start_irqs();
    if (!audio_ok) {
        mch_fm1_show_audio_err();
        g_ui.needs_full_redraw = true;
    }

    uint32_t saved_gen = g_engine.dirty_gen;
    uint32_t last_edit_us = mch_hal_time_us();
    uint32_t last_us = last_edit_us;
    uint32_t last_led_us = last_us;
    uint32_t last_draw_us = last_us;

    for (;;) {
        mch_fm1_housekeeping();

        if (mch_fm1_midi_consume_panic()) {
            (void)mch_engine_post_panic(&g_engine);
        }
        {
            uint8_t mbuf[32];
            size_t nu = mch_hal_midi_recv(MCH_MIDI_USB, mbuf, sizeof(mbuf));
            for (size_t i = 0u; i < nu; ++i) (void)mch_engine_post_midi_byte(&g_engine, mbuf[i]);
            size_t nt = mch_hal_midi_recv(MCH_MIDI_TRS, mbuf, sizeof(mbuf));
            for (size_t i = 0u; i < nt; ++i) (void)mch_engine_post_midi_byte(&g_engine, mbuf[i]);
            size_t tx = mch_engine_pop_midi_tx(&g_engine, mbuf, sizeof(mbuf));
            for (size_t i = 0u; i < tx; ++i) (void)mch_hal_midi_send(MCH_MIDI_USB, &mbuf[i], 1u);
        }

        uint32_t now_us = mch_hal_time_us();
        uint32_t dt_ms = (now_us - last_us) / 1000u;
        if (dt_ms >= 20u) {
            last_us = now_us;
            mch_ui_service(&g_ui, &g_engine, dt_ms);
        }

        mch_input_event_t evt;
        for (unsigned budget = 0u; budget < 24u && mch_hal_input_poll(&evt); ++budget) {
            if (evt.type == MCH_EVT_KEY_DOWN)      mch_ui_on_key(&g_ui, &g_engine, evt.code, true);
            else if (evt.type == MCH_EVT_KEY_UP)   mch_ui_on_key(&g_ui, &g_engine, evt.code, false);
            else if (evt.type == MCH_EVT_BTN_DOWN) mch_ui_on_button(&g_ui, &g_engine, evt.code, true);
            else if (evt.type == MCH_EVT_BTN_UP)   mch_ui_on_button(&g_ui, &g_engine, evt.code, false);
            else if (evt.type == MCH_EVT_ENC_DELTA) mch_ui_on_encoder(&g_ui, &g_engine, evt.code, evt.value);
        }

        if (g_engine.dirty_gen != saved_gen) {
            last_edit_us = now_us;
        }
        /* Safe Flash commit: only when stopped (debounced 2s) or manual OCT- hold */
        if (g_ui.manual_save_req || (!g_engine.seq.playing && g_engine.dirty_gen != saved_gen && (now_us - last_edit_us >= 2000000u))) {
            mch_storage_result_t res = mch_storage_save_ex(&sio, &g_engine.project);
            g_ui.manual_save_req = false;
            if (res == MCH_STORE_OK) {
                saved_gen = g_engine.dirty_gen;
            }
            g_ui.needs_full_redraw = true;
        }

        if (now_us - last_led_us >= 50000u) {
            last_led_us = now_us;
            update_leds(&g_ui, &g_engine);
        }

        uint32_t draw_period = (g_ui.page == MCH_PAGE_SCREENSAVER) ? 125000u : 50000u;
        if (mch_hal_cpu_load_pct() > 75u) draw_period = 125000u;
        if (now_us - last_draw_us < draw_period) {
            mch_fm1_wait_tick();
            continue;
        }
        last_draw_us = now_us;
        mch_ui_render(&g_ui, &g_engine);
        if (g_ui.gfx.dirty) {
            mch_hal_display_flush_rect(g_ui.gfx.dx0, g_ui.gfx.dy0,
                                       (uint16_t)(g_ui.gfx.dx1 - g_ui.gfx.dx0),
                                       (uint16_t)(g_ui.gfx.dy1 - g_ui.gfx.dy0));
            mch_gfx_clear_dirty(&g_ui.gfx);
        }
        mch_fm1_wait_tick();
    }
    return 0;
}
