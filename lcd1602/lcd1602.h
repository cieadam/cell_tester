/* HD44780 character LCD behind a PCF8574 I2C backpack. Platform independent.
 * Wiring assumed: P0=RS P1=RW P2=E P3=backlight P4..P7=D4..D7. Not ISR safe. */
#ifndef LCD1602_H
#define LCD1602_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The functions your platform must provide. ctx is passed back to them
 * unchanged, for example the I2C peripheral to use. */
typedef struct {
    /* write len bytes to the 7-bit address; return true on success */
    bool (*i2c_write)(void *ctx, uint8_t addr, const uint8_t *data, size_t len);
    void (*delay_us)(void *ctx, uint32_t us);
    void *ctx;
} lcd_hal_t;

typedef struct {
    lcd_hal_t hal;
    uint8_t addr, cols, rows, backlight;
    bool ok;            /* false after any I2C error */
} lcd_t;

/* addr is usually 0x27 or 0x3F */
bool lcd_init(lcd_t *lcd, const lcd_hal_t *hal, uint8_t addr, uint8_t cols, uint8_t rows);
void lcd_clear(lcd_t *lcd);
void lcd_set_cursor(lcd_t *lcd, uint8_t col, uint8_t row);
void lcd_print(lcd_t *lcd, const char *s);
/* printf to a whole row, padded with spaces, so no lcd_clear() flicker */
void lcd_printf_line(lcd_t *lcd, uint8_t row, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
void lcd_backlight(lcd_t *lcd, bool on);
/* slot 0..7, 8 rows of 5 bits; print it with lcd_putc(lcd, slot) */
void lcd_create_char(lcd_t *lcd, uint8_t slot, const uint8_t rows[8]);
void lcd_putc(lcd_t *lcd, char c);
#endif
