#ifndef MCH_HAL_H
#define MCH_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "mch/types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MCH_DISP_W 240u
#define MCH_DISP_H 240u
#define MCH_DEFAULT_SAMPLE_RATE 44118u

typedef void (*mch_audio_cb_t)(float *out_lr, uint32_t frames, void *user);

typedef enum {
    MCH_EVT_NONE = 0,
    MCH_EVT_BTN_DOWN,
    MCH_EVT_BTN_UP,
    MCH_EVT_KEY_DOWN,
    MCH_EVT_KEY_UP,
    MCH_EVT_ENC_DELTA
} mch_event_type_t;

typedef struct {
    mch_event_type_t type;
    uint16_t         code;
    int16_t          value;
    uint32_t         time_us;
} mch_input_event_t;

typedef enum {
    MCH_MIDI_USB = 0,
    MCH_MIDI_TRS = 1
} mch_midi_port_t;

/* Audio */
uint32_t mch_hal_audio_sample_rate(void);
bool     mch_hal_audio_start(mch_audio_cb_t cb, uint32_t sample_rate, uint32_t block_frames, void *user);
void     mch_hal_audio_stop(void);

/* Display */
uint16_t *mch_hal_display_framebuffer(void);
void      mch_hal_display_flush_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h);

/* Input & LEDs */
bool mch_hal_input_poll(mch_input_event_t *out_evt);
void mch_hal_led_set_level(uint16_t id, uint8_t level);

/* MIDI */
size_t mch_hal_midi_send(mch_midi_port_t port, const uint8_t *data, size_t len);
size_t mch_hal_midi_recv(mch_midi_port_t port, uint8_t *dst, size_t max_len);

/* Persistent Flash A/B storage */
size_t mch_hal_storage_sector_size(void);
size_t mch_hal_storage_slot_count(void);
bool   mch_hal_storage_read(uint32_t slot, uint32_t offset, void *dst, size_t len);
bool   mch_hal_storage_erase_slot(uint32_t slot);
bool   mch_hal_storage_write(uint32_t slot, uint32_t offset, const void *src, size_t len);

/* Time & Diagnostics */
uint32_t mch_hal_time_us(void);
uint32_t mch_hal_cycles_now(void);
uint8_t  mch_hal_cpu_load_pct(void);

#ifdef __cplusplus
}
#endif

#endif /* MCH_HAL_H */
