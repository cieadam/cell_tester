#include "encoder.h"
#include <string.h>
#include "hardware/clocks.h"
#include "hardware/gpio.h"
#include "quadrature.pio.h"     /* generated from quadrature.pio by CMake */

bool encoder_init(encoder_t *e, PIO pio, uint pin_a, uint8_t steps_per_detent) {
    /* the program is shared by all encoders on a PIO block: load it once */
    static bool loaded[NUM_PIOS];

    memset(e, 0, sizeof *e);
    e->pio = pio;
    e->steps_per_detent = steps_per_detent ? steps_per_detent : 4;

    int sm = pio_claim_unused_sm(pio, false);
    if (sm < 0) return false;
    if (!loaded[pio_get_index(pio)]) {
        if (!pio_can_add_program(pio, &quadrature_program)) {
            pio_sm_unclaim(pio, (uint)sm);
            return false;
        }
        pio_add_program(pio, &quadrature_program);      /* lands at address 0 */
        loaded[pio_get_index(pio)] = true;
    }
    e->sm = (uint)sm;

    /* A and B are inputs; PIO can read them while they stay ordinary GPIOs */
    for (uint p = pin_a; p < pin_a + 2; p++) {
        gpio_init(p);
        gpio_set_dir(p, GPIO_IN);
    }

    pio_sm_config c = quadrature_program_get_default_config(0);
    sm_config_set_in_pins(&c, pin_a);
    sm_config_set_in_shift(&c, false, false, 32);   /* shift left, no autopush */
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);  /* 8-word receive FIFO */
    /* 1 MHz PIO clock: about 100k samples per second, plenty for a knob */
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / 1000000.0f);
    pio_sm_init(pio, e->sm, quadrature_offset_update, &c);

    /* start with position 0 and Y = current pins, so no false first step */
    pio_sm_exec(pio, e->sm, pio_encode_set(pio_x, 0));
    pio_sm_exec(pio, e->sm, pio_encode_mov(pio_y, pio_pins));
    pio_sm_set_enabled(pio, e->sm, true);
    return true;
}

/* The FIFO holds old values, so empty it and wait for one fresh push
 * (a few microseconds). */
static int32_t read_position(encoder_t *e) {
    uint n = pio_sm_get_rx_fifo_level(e->pio, e->sm) + 1;
    uint32_t v = 0;
    while (n--) v = pio_sm_get_blocking(e->pio, e->sm);
    return (int32_t)v;
}

int32_t encoder_get_delta(encoder_t *e) {
    /* unsigned subtraction stays correct if the counter wraps around */
    int32_t diff = (int32_t)((uint32_t)read_position(e) - (uint32_t)e->used_steps);
    int32_t clicks = diff / e->steps_per_detent;
    /* keep the remainder: a half turn of a click is not lost */
    e->used_steps += clicks * e->steps_per_detent;
    return clicks;
}

/* Debounce the button. A short press is counted on release, a long press
 * while the button is still held. */
void encoder_update(encoder_t *e, bool pressed, uint32_t now_ms) {
    if (pressed != e->raw) { e->raw = pressed; e->raw_since = now_ms; }
    if (e->raw != e->stable && now_ms - e->raw_since >= ENC_DEBOUNCE_MS) {
        e->stable = e->raw;
        if (e->stable) { e->pressed_at = now_ms; e->long_sent = false; }
        else if (!e->long_sent) e->short_count++;
    }
    if (e->stable && !e->long_sent && now_ms - e->pressed_at >= ENC_LONG_MS) {
        e->long_sent = true;
        e->long_count++;
    }
}

/* One pending button event per call. */
enc_btn_t encoder_get_button(encoder_t *e) {
    if (e->long_count != e->read_long)   { e->read_long++;  return ENC_BTN_LONG; }
    if (e->short_count != e->read_short) { e->read_short++; return ENC_BTN_SHORT; }
    return ENC_BTN_NONE;
}
