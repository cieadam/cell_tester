#include "lcd1602.h"
#include <stdarg.h>
#include <stdio.h>

/* Backpack output bits wired to the LCD control lines:
 * RS selects data (1) or command (0), EN latches a nibble, BL is the backlight. */
#define RS 0x01
#define EN 0x04
#define BL 0x08

/* Set all eight PCF8574 outputs at once. A failed write clears lcd->ok. */
static void raw(lcd_t *l, uint8_t v) {
    if (!l->hal.i2c_write(l->hal.ctx, l->addr, &v, 1)) l->ok = false;
}

/* Send 4 bits (the upper half of "high"). The LCD reads them when EN
 * falls, so write: data, data with EN high, data with EN low.
 * The 50 us wait gives the LCD time to execute. */
static void nibble(lcd_t *l, uint8_t high, uint8_t flags) {
    uint8_t v = (uint8_t)((high & 0xF0) | flags | l->backlight);
    raw(l, v);
    raw(l, v | EN);
    l->hal.delay_us(l->hal.ctx, 1);
    raw(l, v);
    l->hal.delay_us(l->hal.ctx, 50);
}

/* Send a full byte as two nibbles, upper half first. */
static void send(lcd_t *l, uint8_t b, uint8_t flags) {
    nibble(l, b, flags);
    nibble(l, (uint8_t)(b << 4), flags);
}

/* A command is a byte sent with RS low. */
static void command(lcd_t *l, uint8_t c) { send(l, c, 0); }

/* Store the settings and run the HD44780 start-up sequence. */
bool lcd_init(lcd_t *l, const lcd_hal_t *hal, uint8_t addr, uint8_t cols, uint8_t rows) {
    l->hal = *hal;
    l->addr = addr;
    l->cols = cols;
    l->rows = rows;
    l->backlight = BL;
    l->ok = true;

    l->hal.delay_us(l->hal.ctx, 50000);      /* power-up */
    /* The LCD may be in 8-bit or half-way through 4-bit mode after a reset.
     * Sending 0x3 three times brings it to a known state, then 0x2 selects 4-bit. */
    nibble(l, 0x30, 0); l->hal.delay_us(l->hal.ctx, 4500);
    nibble(l, 0x30, 0); l->hal.delay_us(l->hal.ctx, 150);
    nibble(l, 0x30, 0);
    nibble(l, 0x20, 0);                      /* 4-bit mode */
    command(l, rows > 1 ? 0x28 : 0x20);      /* lines, 5x8 font */
    command(l, 0x0C);                        /* display on, cursor off */
    lcd_clear(l);
    command(l, 0x06);                        /* cursor moves right */
    return l->ok;
}

/* Erase the screen and return the cursor home. This command is slow. */
void lcd_clear(lcd_t *l) {
    command(l, 0x01);
    l->hal.delay_us(l->hal.ctx, 2000);
}

/* Move to a column and row (both start at 0). Out of range is ignored. */
void lcd_set_cursor(lcd_t *l, uint8_t col, uint8_t row) {
    if (col >= l->cols || row >= l->rows) return;
    /* Rows are not contiguous in LCD memory: the second row starts at 0x40,
     * and rows 3 and 4 continue rows 1 and 2. 0x80 means "set address". */
    uint8_t base = (row & 1) ? 0x40 : 0x00;
    if (row >= 2) base += l->cols;           /* 16x4 and 20x4 layout */
    command(l, (uint8_t)(0x80 | (base + col)));
}

/* Write one character: a byte sent with RS high. */
void lcd_putc(lcd_t *l, char c) { send(l, (uint8_t)c, RS); }

/* Write a zero-terminated string from the cursor position. */
void lcd_print(lcd_t *l, const char *s) {
    while (*s) lcd_putc(l, *s++);
}

/* Format into a buffer, then write exactly one row width, padding with
 * spaces so that leftovers from longer text are overwritten. */
void lcd_printf_line(lcd_t *l, uint8_t row, const char *fmt, ...) {
    char buf[41];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    lcd_set_cursor(l, 0, row);
    const char *p = buf;
    for (uint8_t i = 0; i < l->cols; i++) lcd_putc(l, *p ? *p++ : ' ');
}

/* Switch the backlight. The state is remembered for later writes. */
void lcd_backlight(lcd_t *l, bool on) {
    l->backlight = on ? BL : 0;
    raw(l, l->backlight);
}

/* Upload a custom 5x8 symbol into one of the eight character slots.
 * The cursor is left at the top left afterwards. */
void lcd_create_char(lcd_t *l, uint8_t slot, const uint8_t rows[8]) {
    command(l, (uint8_t)(0x40 | ((slot & 7) << 3)));
    for (int i = 0; i < 8; i++) send(l, rows[i], RS);
    command(l, 0x80);                        /* back to display memory */
}
