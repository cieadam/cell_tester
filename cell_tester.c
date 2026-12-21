/* XIAO RP2350: LCD on I2C1 (SDA D4/GP6, SCL D5/GP7);
 * encoder A=D8/GP2, B=D10/GP3, SW=D9/GP4.
 * Encoder pins need external 10k pull-ups to 3V3; common and switch to GND. */
#include "pico/stdlib.h"
#include "stdio.h"
#include "hardware/i2c.h"
#include "hardware/pwm.h"
#include "hardware/adc.h"
#include "hardware/dma.h"
#include "hardware/watchdog.h"

#include "lcd1602.h"
#include "encoder.h"
#include <hardware/gpio.h>
#include <hardware/regs/dreq.h>
#include <hardware/timer.h>
#include <pico/time.h>
#include <pico/types.h>
#include <stdint.h>



enum { PIN_PWM = 0, PIN_GATE_DIS = 1, PIN_SDA = 6, PIN_SCL = 7, PIN_A = 2, PIN_SW = 4, PIN_I_SENSE = 26, PIN_V_SENSE = 27 };
enum { NO_CELL = 0, SETUP, DISCH_INFO, DISCH_TIME, FINISHED, ERR = -1 };
enum { DISABLE = 0, ENABLE };

/* Adapters that connect the LCD library to the Pico SDK.
 * The write gives up after 2 ms so a missing display cannot hang the board. */
static bool hal_write(void *ctx, uint8_t addr, const uint8_t *d, size_t n) {
    return i2c_write_timeout_us(ctx, addr, d, n, false, 2000) == (int)n;
}
static void hal_delay(void *ctx, uint32_t us) { (void)ctx; sleep_us(us); }

static encoder_t enc;

/* Timer callback, every 1 ms. The switch is inverted because it pulls
 * the pin low when pressed. Returning true keeps the timer running. */
static bool poll_encoder(repeating_timer_t *t) {
    encoder_update(&enc, !gpio_get(PIN_SW),
                   to_ms_since_boot(get_absolute_time()));
    return true;
}

lcd_t lcd;  // lcd handle

static int state = 0;

static int32_t target_i = 500;
static int32_t measured_i = 0;
static float measured_v = 0;
static float energy = 0.0;

static int32_t trim = 0;

#define ADC_CH 2
#define N_SAMPLES 300
static uint16_t buf[ADC_CH * N_SAMPLES];
static int dma_ch;
static int avg[ADC_CH];
static dma_channel_config c;
bool redraw = true;

#define ERR_TRESHOLD 3
static int err_flag = 0; 

const float gain   = (860.0 - 117.0) / (2920.0 - 585.0);
float offset = 117.0 - gain * 585.0; 
uint64_t d_timer = 0;

void trim_current(int32_t target, int32_t measured);
void read_adc();
void check_safety();
void count_energy(float dt);
void handle_ui();
void enable_disable_charge(bool enable);

/* Set up the hardware, then loop: read the knob and redraw on change. */
/* Current setpoint in mA: 50 mA per click, limited to 100..1000.
 * A long press resets it to 500. */
int main(void) {

    /* I2C at 100 kHz, the speed the PCF8574 supports. */
    i2c_init(i2c1, 100000);
    gpio_set_function(PIN_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PIN_SCL, GPIO_FUNC_I2C);



    // pwm setup
    gpio_set_function(PIN_PWM, GPIO_FUNC_PWM);
    uint slice_num = pwm_gpio_to_slice_num(PIN_PWM);
    // wrap = sys_clk / pwm_frequency
    pwm_set_wrap(slice_num, 4095);             // 150 MHz / 4096 = 36.6 kHz
    pwm_set_gpio_level(PIN_PWM,0);        // start with zero current
    pwm_set_enabled(slice_num, true);


    // adc setup
    adc_init();
    adc_gpio_init(26);
    adc_gpio_init(27);
    // store adc results in fifo, request dma transfer, 1 len fifo, no flag, keep all bits
    adc_fifo_setup(true, true, 1, false, false);
    dma_ch = dma_claim_unused_channel(true);

    // dma adc setup
    c = dma_channel_get_default_config(dma_ch);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_16);
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, true);
    channel_config_set_dreq(&c, DREQ_ADC);

    // gate disabe setup external pull-up
    gpio_init(PIN_GATE_DIS);
    gpio_put(PIN_GATE_DIS, 1);
    gpio_set_dir(PIN_GATE_DIS, GPIO_OUT);
    

    // encoder setup
    gpio_init(PIN_SW);
    gpio_set_dir(PIN_SW, GPIO_IN);
    encoder_init(&enc, pio0, PIN_A, 4);   /* B is PIN_A + 1 */
    repeating_timer_t timer;
    add_repeating_timer_ms(-1, poll_encoder, NULL, &timer);

    
    // lcd driver is generic
    // it requires funciton to sent bytes, the i2c_instance, and delay function
    const lcd_hal_t hal = {hal_write, hal_delay, i2c1};
    lcd_init(&lcd, &hal, 0x27, 16, 2);

    
    // used for main loop timing and time calculating
    absolute_time_t next_sample = get_absolute_time();
    uint64_t last_us = time_us_64();
    uint32_t tick = 0;

    // if loop stalls for more than 1s reset the core
    watchdog_enable(1000, true);

    while (true) {

        handle_ui();        // only encoder and button

        if (time_reached(next_sample))      // runs the loop no more than every 100ms
        {
            next_sample = delayed_by_ms(next_sample, 100);

            uint64_t now = time_us_64();
            float dt = (now - last_us) * 1e-6f;
            last_us = now;


            read_adc();
            

            tick++;
            if (tick % 5 == 0)
            {
                if ( state == DISCH_INFO || state == DISCH_TIME )
                {
                    check_safety();
                    trim_current(target_i, measured_i);
                    count_energy(dt);
                }
                
                
                // update_lcd();
                redraw = true;
            }
        }
        
        watchdog_update();
    }
}


void enable_disable_charge(bool enable)
{
    gpio_put(PIN_GATE_DIS, !enable);
}

static char *format_hms(char *buf, uint64_t us) {
    uint32_t total_s = (uint32_t)(us / 1000000u);   /* whole seconds, dropping the fraction */
    uint32_t h = (total_s / 3600u) % 100u;
    uint32_t m = (total_s / 60u) % 60u;
    uint32_t s = total_s % 60u;
    snprintf(buf, 9, "%02u:%02u:%02u", (unsigned)h, (unsigned)m, (unsigned)s);
    return buf;
}

void handle_ui()
{
    
    char time[16];
    uint64_t delta_us = time_us_64() - d_timer;
    
    if (state == NO_CELL)
    {
        if ( ( measured_v >= 2.5 ) && ( measured_v <= 4.25 ) ) { state = SETUP; redraw = true; }
        else if ( ( ( measured_v > 0.5 ) && ( measured_v <= 2.45 ) ) || measured_v > 4.3 ) { state = ERR; redraw = true; }
        if ( measured_i >= 100 ) { state = ERR; redraw = true; }

        switch (encoder_get_button(&enc)) 
        {
        case ENC_BTN_SHORT:
        case ENC_BTN_LONG:
        case ENC_BTN_NONE:
        default:
            break;
        }

        if (redraw) 
        {
            lcd_printf_line(&lcd, 0, "CONNECT THE CELL");
            lcd_printf_line(&lcd, 1, "                ");
        }
    }
    else if (state == SETUP)
    {
        energy = 0;
        trim = 0;
        err_flag = 0;
        // target_i = 500;
        int d = encoder_get_delta(&enc);
        if (d) 
        {
            target_i += d * 50;
            if (target_i < 100) target_i = 100;
            if (target_i > 1000) target_i = 1000;
            redraw = true;
        }

        switch (encoder_get_button(&enc)) 
        {
        case ENC_BTN_SHORT:
            target_i = 500;
            redraw = true;
            break;
        case ENC_BTN_LONG:
            d_timer = time_us_64();
            state = DISCH_INFO;
            enable_disable_charge(ENABLE);
            redraw = true;
            break;
        case ENC_BTN_NONE:
        default:
            break;
        }

        if ( redraw == true )
        {
            lcd_printf_line(&lcd, 0, "Set current");
            lcd_printf_line(&lcd, 1, "%d mA", target_i);
        }
        
    }
    else if (state == DISCH_INFO)
    {
        static int cutoff_tick = 0;
        // for now the voltage cutoff is 3v
        // delay is longer than safety check so it doesnt fire in case of fault
        if ( measured_v <= 3.0 )
        {
            cutoff_tick++;
            if ( cutoff_tick >= 50 ) state = FINISHED;
            redraw = true;
        }
        else cutoff_tick = 0;


        switch (encoder_get_button(&enc)) 
        {
        case ENC_BTN_SHORT:
            state = DISCH_TIME;
            redraw = true;
            break;
        case ENC_BTN_LONG:
            state = FINISHED;
            redraw = true;
            break;
        case ENC_BTN_NONE:
        default:
            break;
        }

        if (redraw) 
        {
            // for now the temp is hardcoded; to be added later
            lcd_printf_line(&lcd, 0, "%.2fV %dmA %d", measured_v, measured_i , 25);
            lcd_printf_line(&lcd, 1, "%4dmAh", (int32_t)energy);
        }
    }
    else if (state == DISCH_TIME)
    {

        switch (encoder_get_button(&enc)) 
        {
        case ENC_BTN_SHORT:
            state = DISCH_INFO;
            redraw = true;
            break;
        case ENC_BTN_LONG:
            state = FINISHED;
            redraw = true;
            break;
        case ENC_BTN_NONE:
        default:
            break;
        }

        if (redraw) 
        {
            lcd_printf_line(&lcd, 0, "DISCHARGE TIME:");
            lcd_printf_line(&lcd, 1, "%s", format_hms(time, delta_us));
        }
    }
    else if (state == FINISHED)
    {
        enable_disable_charge(DISABLE);
        pwm_set_gpio_level(PIN_PWM, 0); // temporary until gate_dis connected

        switch (encoder_get_button(&enc)) 
        {
        case ENC_BTN_SHORT:
            break;
        case ENC_BTN_LONG:
            state = NO_CELL;
            redraw = true;
            break;
        case ENC_BTN_NONE:
        default:
            break;
        }

        if (redraw)
        {
            lcd_printf_line(&lcd, 0, "    FINISHED    ");
            lcd_printf_line(&lcd, 1, "%4dmAh %.2fV", (int)energy, measured_v);
        }
    }
    else
    {
        // this is dead end by design
        state = ERR;
        enable_disable_charge(DISABLE);
        pwm_set_gpio_level(PIN_PWM, 0); // temporary until gate_dis connected
        if (redraw)
        {
            lcd_printf_line(&lcd, 0, "     ERROR!     ");
            lcd_printf_line(&lcd, 1, "REMOVE THE LOAD!");
        }
    }

    redraw = false;
    
}



void read_adc()
{

    // make sure the adc0 is first 
    adc_select_input(0);
    adc_set_round_robin(0x3);
    dma_channel_configure(dma_ch, &c, buf, &adc_hw->fifo, ADC_CH * N_SAMPLES, true);
    
    
    // all samples are collected one after another in round robin mode
    // all values are stored in buffer
    // wait until all n_samples are collected and drain fifo
    adc_run(true);
    dma_channel_wait_for_finish_blocking(dma_ch);
    adc_run(false);
    adc_fifo_drain();



    for (int ch = 0; ch < ADC_CH; ch++)
    {
        uint32_t sum = 0;
        for (int i = 0; i < N_SAMPLES; i++) sum += buf[i * ADC_CH + ch];
        avg[ch] = sum / N_SAMPLES;
    }

    //lcd_printf_line(&lcd, 1, "          %d", avg[0]);
    // 47 gain and 0.05 shunt
    //measured_i = (int32_t)((avg[0] * 3.3f / 4.096f ) / (47.0f * 0.05f));
    measured_i = gain * avg[0] + offset;
    measured_v = (float)(avg[1] * 3.3f / 4096 * 2.0f);
}

void trim_current(int32_t target, int32_t measured)
{
    int32_t error = target - measured;

    trim += error;                  // max +- 200mA per step
    if (trim > 600) trim = 600;     // to prevent oscilating too much
    if (trim < -600) trim = -600;

    // for max current setting it takes about 2.5s to ramp up current
    int32_t level = target * 4096 / 1375 + trim;
    if (level < 0) level = 0;
    if (level > 3500) level = 3500;

    pwm_set_gpio_level(PIN_PWM, (uint16_t)level);
}

void check_safety()
{
    // while disch:
    // if voltage/current/temp not in acceptable range for 2s -> disable discharge
    // overheat control can be added
    if (( measured_i > 1100 ) || ( measured_v > 4.25f ) || ( measured_v < 2.4f ))
    {
        err_flag++;
    }
    else { err_flag = 0; return; }

    if ( err_flag >= ERR_TRESHOLD) 
    {
        pwm_set_gpio_level(PIN_PWM, 0);
        enable_disable_charge(DISABLE);
        state = ERR;
        redraw = true;
    }
}

void count_energy(float dt)
{
    // energy in mAh dt is 500ms so 1/7200 of an hour
    energy += ( (float)measured_i * dt );

    // energy in mWh can be added
}