/* Rotary encoder for RP2040/RP2350: rotation counted by PIO, button in software.
 * Pin B must be the GPIO right after pin A. */
#ifndef ENCODER_H
#define ENCODER_H
#include <stdbool.h>
#include <stdint.h>
#include "hardware/pio.h"

#define ENC_DEBOUNCE_MS 20
#define ENC_LONG_MS     800

typedef enum { ENC_BTN_NONE, ENC_BTN_SHORT, ENC_BTN_LONG } enc_btn_t;

typedef struct {
    PIO pio;                    /* PIO block and state machine in use */
    uint sm;
    int32_t steps_per_detent;
    int32_t used_steps;         /* quarter steps already reported */
    /* button: written by encoder_update */
    volatile uint32_t short_count, long_count;
    bool raw, stable, long_sent;
    uint32_t raw_since, pressed_at;
    /* button: written by the reader */
    uint32_t read_short, read_long;
} encoder_t;

/* Returns false if this PIO block has no free state machine or program space. */
bool encoder_init(encoder_t *e, PIO pio, uint pin_a, uint8_t steps_per_detent);
/* Button only. Call about every 1 ms. */
void encoder_update(encoder_t *e, bool pressed, uint32_t now_ms);
int32_t encoder_get_delta(encoder_t *e);    /* clicks since the last call */
enc_btn_t encoder_get_button(encoder_t *e);
#endif
