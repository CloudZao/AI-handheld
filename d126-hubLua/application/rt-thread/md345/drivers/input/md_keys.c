/* D126 AI HandHeld V1.0, 3.45-inch board. */
#include "drivers/input/md_keys.h"

#include <stdbool.h>
#include <rtthread.h>
#include <rthw.h>
#include <rtdevice.h>
#include <aic_core.h>
#include <aic_hal_gpio.h>

#if defined(AIC_USING_UART0) && !defined(AIC_UART0_DMA_ENABLE_FLAG) && !defined(RT_USING_SMP)
#define MD_SHARED_START
#include <aic_hal_uart.h>
#include <aic_time.h>
#endif

#if defined(RT_USING_ADC) && defined(AIC_GPAI2_MODE_PERIOD) && defined(AIC_GPAI3_MODE_PERIOD)
#define MD_STICKS
#include <hal_gpai.h>
#endif

#define MS_TICKS(ms) (((ms) * RT_TICK_PER_SECOND + 999u) / 1000u)
#define HORIZONTAL (MD_KEY_LEFT | MD_KEY_RIGHT)
#define VERTICAL   (MD_KEY_UP | MD_KEY_DOWN)
#define DPAD       (HORIZONTAL | VERTICAL)

/* CSW1..15 and the two stick clicks have external pull-ups. */
static const struct {
    unsigned pin;
    uint32_t bit;
} buttons[] = {
    { PE8, MD_KEY_UP },    { PE4, MD_KEY_DOWN },
    { PE5, MD_KEY_LEFT },  { PE6, MD_KEY_RIGHT },
    { PE3, MD_KEY_A },     { PE1, MD_KEY_B },
    { PE0, MD_KEY_X },     { PE2, MD_KEY_Y },
    { PD1, MD_KEY_L1 },    { PD2, MD_KEY_R1 },
    { PD3, MD_KEY_L2 },    { PD4, MD_KEY_R2 },
    { PE10, MD_KEY_L3 },   { PE11, MD_KEY_R3 },
    { PD5, MD_KEY_VOL_UP }, { PD6, MD_KEY_VOL_DOWN },
    { PD7, MD_KEY_SELECT },
#if !defined(AIC_USING_UART0) || defined(MD_SHARED_START)
    { PA0, MD_KEY_START },
#endif
};

static rt_tick_t changed[ARRAY_SIZE(buttons)];
static uint32_t sampled, pressed;
static bool initialized;

#if defined(MD_STICKS) || defined(RT_USING_FINSH)
static int16_t raw_axes[4] = { -1, -1, -1, -1 };
#endif

#ifdef MD_SHARED_START
/* SW2 (START/BOOT) grounds the UART0 TX line beyond R39 (100 ohms).
 * R17 keeps it high when SW2 is open. Save and restore the entire PA0
 * configuration in one write (register layout in aic_hal_gpio.c).
 * While SW2 is held, the USB bridge physically cannot receive TX data. */
static int read_start(void)
{
    static uint32_t saved;
    static bool held;
    const uintptr_t cfg = GPIO_BASE + 0x80u;
    const aic_usart_reg_t *uart = (const aic_usart_reg_t *)UART0_BASE;
    int value = -1;
    rt_base_t level = rt_hw_interrupt_disable();
    if (uart->LSR & AIC_LSR_TEMT) {
        uint32_t current = readl(cfg);
        if (!held && (current & 0xfu) == 5u) {
            saved = current;
            /* Switch function, pull and direction together. Never drive PA0. */
            uint32_t input = (saved & ~(0xfu | (3u << 8) | (3u << 16))) |
                             1u | (PIN_PULL_UP << 8) | (1u << 16);
            writel(input, cfg);
            aic_udelay(2);
            held = true;
        }
        if (held) {
            value = readl(GPIO_BASE) & 1u;
            if (value != PIN_LOW) {
                writel(saved, cfg);
                held = false;
            }
        }
    }
    rt_hw_interrupt_enable(level);
    return value; /* -1: skip this sample, never wait for a busy UART. */
}
#endif

static uint32_t read_buttons(rt_tick_t now)
{
    for (unsigned i = 0; i < ARRAY_SIZE(buttons); ++i) {
        uint32_t bit = buttons[i].bit;
        int value;
#ifdef MD_SHARED_START
        if (bit == MD_KEY_START) {
            value = read_start();
            if (value < 0)
                continue;
        } else
#endif
            value = rt_pin_read(buttons[i].pin);

        /* Independent timers let a new button settle during a held chord. */
        uint32_t down = value == PIN_LOW ? bit : 0;
        if ((sampled & bit) != down) {
            sampled = (sampled & ~bit) | down;
            changed[i] = now;
            /* A short D-pad contact must reach at least one game frame.
             * Register the first low sample, filter bounce on release. */
            if (down & DPAD)
                pressed |= down;
        } else if ((rt_tick_t)(now - changed[i]) >= MS_TICKS((bit & DPAD) ? 10 : 6)) {
            pressed = (pressed & ~bit) | down;
        }
    }
    /* Don't let the release filter suppress a quick reversal. */
    if ((sampled & HORIZONTAL) && (sampled & HORIZONTAL) != HORIZONTAL)
        pressed &= ~(HORIZONTAL & ~sampled);
    if ((sampled & VERTICAL) && (sampled & VERTICAL) != VERTICAL)
        pressed &= ~(VERTICAL & ~sampled);
    return pressed;
}

#ifdef MD_STICKS
/* D126 HandHeld V1.0 in landscape orientation. Both sticks use the
 * higher-numbered channel for X. The right module is rotated 180 degrees.
 * Calibrate and log raw ADC values, then orient movement around neutral. */
struct stick {
    uint8_t x_channel, y_channel;
    bool inverted;
    bool enabled;
    unsigned samples;
    int center_x, center_y;
    uint32_t bits;
};

static struct stick sticks[] = {
    { .x_channel = 3, .y_channel = 2 },
#if defined(AIC_GPAI4_MODE_PERIOD) && defined(AIC_GPAI5_MODE_PERIOD)
    { .x_channel = 5, .y_channel = 4, .inverted = true },
#endif
};
static rt_adc_device_t adc;

static int axis_sample(unsigned channel)
{
    /* Use the full FIFO structure. The SDK's periodic mode can return
     * multiple values, more than fit into rt_adc_read's scalar buffer. */
    struct aic_gpai_ch_info info = { .chan_id = channel };
    if (rt_adc_control(adc, RT_ADC_CMD_GET_CH_INFO, &info) != RT_EOK ||
        !info.fifo_valid_cnt || info.fifo_valid_cnt > AIC_GPAI_FIFO_MAX_DEPTH)
        return -1;
    return info.adc_values[info.fifo_valid_cnt - 1] & 0xfff;
}

static uint32_t axis_direction(int delta, uint32_t old, uint32_t low, uint32_t high)
{
    /* Hysteresis in 12-bit samples, relative to the measured centre. */
    if (delta < -((old & low) ? 360 : 620))
        return low;
    if (delta > ((old & high) ? 360 : 620))
        return high;
    return 0;
}

static bool near_neutral(int x, int y)
{
    /* Keep the expected idle window no wider than the engagement threshold. */
    return x >= 1950 && x <= 2570 && y >= 1950 && y <= 2570;
}

static uint32_t read_stick(struct stick *stick)
{
    if (!stick->enabled)
        return 0;
    int x = axis_sample(stick->x_channel);
    int y = axis_sample(stick->y_channel);
    raw_axes[stick->x_channel - 2] = x;
    raw_axes[stick->y_channel - 2] = y;
    if (x < 0 || y < 0)
        return 0;
    if (stick->samples < 8) {
        /* Reject rails, a held stick at boot and unstable floating inputs.
         * Calibrate independently so a missing stick cannot block the other. */
        int dx = x - stick->center_x, dy = y - stick->center_y;
        if (x < 1450 || x > 3150 || y < 1450 || y > 3150 ||
            (stick->samples && (dx < -120 || dx > 120 || dy < -120 || dy > 120))) {
            stick->samples = 0;
            return 0;
        }
        int n = ++stick->samples;
        stick->center_x += dx / n;
        stick->center_y += dy / n;
        return 0;
    }
    const int sign = stick->inverted ? -1 : 1;
    stick->bits = axis_direction(sign * (x - stick->center_x), stick->bits, MD_KEY_LEFT, MD_KEY_RIGHT) |
                  axis_direction(sign * (y - stick->center_y), stick->bits, MD_KEY_UP, MD_KEY_DOWN);
    /* A partly held stick can pass the broad boot calibration. If releasing
     * it looks like a press, relearn neutral using the same stable samples. */
    if (stick->bits && !near_neutral(stick->center_x, stick->center_y) && near_neutral(x, y)) {
        stick->samples = 0;
        stick->bits = 0;
    }
    return stick->bits;
}

static uint32_t read_sticks(rt_tick_t now, uint32_t gpio, bool playing)
{
    static rt_tick_t last;
    static uint32_t bits[2];
    if ((rt_tick_t)(now - last) >= MS_TICKS(4)) {
        last = now;
        for (unsigned i = 0; i < ARRAY_SIZE(sticks); ++i)
            bits[i] = read_stick(&sticks[i]);
    }
    return md_key_directions(gpio, bits[0], bits[1], playing);
}
#endif

void md_keys_sources(struct md_key_sources *out)
{
    *out = (struct md_key_sources){ .gpio = pressed };
    for (unsigned i = 0; i < 2; ++i) {
        out->stick[i].x = out->stick[i].y = -1;
#ifdef MD_STICKS
        if (i >= ARRAY_SIZE(sticks) || !sticks[i].enabled) continue;
        const struct stick *s = &sticks[i];
        out->stick[i].inverted = s->inverted;
        out->stick[i].x = raw_axes[s->x_channel - 2];
        out->stick[i].y = raw_axes[s->y_channel - 2];
        if (s->samples == 8) {
            out->stick[i].cx = s->center_x;
            out->stick[i].cy = s->center_y;
            if (out->stick[i].x >= 0 && out->stick[i].y >= 0)
                out->stick[i].directions = s->bits;
        }
#endif
    }
}

#ifdef RT_USING_FINSH
/* The console only consumes snapshots. It must never poll the shared TX pin
 * or change the debouncer state from a second thread. */
struct key_sample {
    rt_tick_t at;
    uint32_t keys, gpio;
    int16_t ad[4];
};
static struct key_sample latest;
static const char *const directions[] = {"UP", "DOWN", "LEFT", "RIGHT"};
static unsigned hits[4], low_samples[4];

static void record_keys(rt_tick_t now, uint32_t keys)
{
    struct key_sample sample = {
        .at = now, .keys = keys, .gpio = pressed,
        .ad = { raw_axes[0], raw_axes[1], raw_axes[2], raw_axes[3] }
    };
    rt_base_t level = rt_hw_interrupt_disable();
    uint32_t edge = (pressed ^ latest.gpio) & DPAD;
    for (unsigned i = 0; i < ARRAY_SIZE(directions); ++i) {
        if (sampled & (1u << i))
            ++low_samples[i];
        if (edge & pressed & (1u << i))
            ++hits[i];
    }
    latest = sample;
    rt_hw_interrupt_enable(level);
}

static void mdkeys(void)
{
    rt_base_t level = rt_hw_interrupt_disable();
    struct key_sample current = latest;
    rt_hw_interrupt_enable(level);
    rt_kprintf("bits 0..17: U D L R A B X Y START SELECT L1 R1 L2 R2 L3 R3 VOL+ VOL-\n");
    for (unsigned i = 0; i < ARRAY_SIZE(directions); ++i)
        rt_kprintf("[dpad] %s presses=%u low_samples=%u\n",
                   directions[i], hits[i], low_samples[i]);
#ifdef MD_STICKS
    for (unsigned i = 0; i < ARRAY_SIZE(sticks); ++i)
        rt_kprintf("stick %u center=%d,%d samples=%u/8 X=PA%u Y=PA%u\n",
                   i + 1, sticks[i].center_x, sticks[i].center_y, sticks[i].samples,
                   (unsigned)sticks[i].x_channel, (unsigned)sticks[i].y_channel);
#endif
    rt_kprintf("now t=%u keys=0x%05x gpio=0x%05x AD=%d,%d,%d,%d\n",
               (unsigned)current.at, (unsigned)current.keys, (unsigned)current.gpio,
               current.ad[0], current.ad[1], current.ad[2], current.ad[3]);
}
MSH_CMD_EXPORT(mdkeys, Show current buttons and thumbstick samples);
#endif

int md_keys_init(void)
{
    if (initialized)
        return RT_EOK;
    for (unsigned i = 0; i < ARRAY_SIZE(buttons); ++i) {
#ifdef MD_SHARED_START
        if (buttons[i].bit == MD_KEY_START)
            continue;
#endif
        /* PE8/4/5/6 already have 10k pull-ups to SX_3V3 on this board. */
        rt_pin_mode(buttons[i].pin, (buttons[i].bit & DPAD) ?
                    PIN_MODE_INPUT : PIN_MODE_INPUT_PULLUP);
    }
#ifdef MD_STICKS
    adc = (rt_adc_device_t)rt_device_find("gpai");
    for (unsigned i = 0; i < ARRAY_SIZE(sticks); ++i) {
        struct stick *stick = &sticks[i];
        if (adc && rt_adc_enable(adc, stick->x_channel) == RT_EOK) {
            if (rt_adc_enable(adc, stick->y_channel) == RT_EOK) {
                stick->enabled = true;
                continue;
            }
            rt_adc_disable(adc, stick->x_channel);
        }
        rt_kprintf("[md345] stick %u unavailable, use directional buttons\n", i + 1);
    }
#endif
    initialized = true;
    return RT_EOK;
}

static uint32_t read_keys(bool playing)
{
    if (!initialized)
        return 0;
    rt_tick_t now = rt_tick_get();
    uint32_t keys = read_buttons(now);
#ifdef MD_STICKS
    keys = read_sticks(now, keys, playing);
#else
    keys = md_key_directions(keys, 0, 0, playing);
#endif
#ifdef RT_USING_FINSH
    record_keys(now, keys);
#endif
    return keys;
}

uint32_t md_keys_read(void)
{
    return read_keys(true);
}

uint32_t md_keys_read_ui(void)
{
    return read_keys(false);
}
