/* SPDX-License-Identifier: GPL-3.0-or-later */
/* D126 AI HandHeld V1.0. Keep the gauge, shutdown GPIO and codec under
 * their normal owners. Only an active self-test can drive actuators. */
#include "services/diagnostics/hub_diag_board.h"
#include <stdint.h>
#include <rtthread.h>
#include <rthw.h>
#include <rtdevice.h>
#include <aic_core.h>
#include <aic_hal_gpio.h>
#include <hal_gpai.h>

#define MS_TICKS(ms) (((ms) * RT_TICK_PER_SECOND + 999u) / 1000u)
#define ACCEL_ADDR 0x19u  /* 0x18 is the ES8311. Never probe it here. */

static struct hub_diag_board live, snapshot;
static bool active, worker, initialized;
static unsigned generation;
static struct rt_timer motor_timer, led_timer;
static rt_tick_t last_pulse;
static bool pulsed;

/* Hard timers enforce the maximum on-time even if rendering stalls. */
static void motor_off(void *arg)
{
    (void)arg;
    rt_pin_write(PD25, PIN_LOW);
    live.motor_on = false;
}

static void light_off(void *arg)
{
    (void)arg;
    rt_pin_mode(PD16, PIN_MODE_INPUT_PULLDOWN);
    live.led_on = false;
}

bool hub_diag_board_pulse(void)
{
    if (!active) return false;
    rt_base_t key = rt_hw_interrupt_disable();
    rt_tick_t now = rt_tick_get();
    bool start = !live.motor_on &&
                 (!pulsed || (rt_tick_t)(now - last_pulse) >= MS_TICKS(800)) &&
                 rt_timer_start(&motor_timer) == RT_EOK;
    if (start) {
        last_pulse = now;
        pulsed = live.motor_on = true;
        live.pulses++;
        rt_pin_write(PD25, PIN_HIGH);
    }
    rt_hw_interrupt_enable(key);
    return start;
}

bool hub_diag_board_light(void)
{
    if (!active) return false;
    rt_base_t key = rt_hw_interrupt_disable();
    bool start = !live.led_on && rt_timer_start(&led_timer) == RT_EOK;
    if (start) {
        /* No series base resistor on QLD1. Only use weak input bias. */
        live.led_on = true;
        live.lights++;
        rt_pin_mode(PD16, PIN_MODE_INPUT_PULLUP);
    }
    rt_hw_interrupt_enable(key);
    return start;
}

/* SC7A20H access stays off the UI thread. Hold the shared I2C1 bus lock
 * across index and read and verify writes against the sensor itself. */
static bool accel_read(struct rt_i2c_bus_device *bus, uint8_t reg, uint8_t *buf, uint16_t len)
{
    struct rt_i2c_msg msg[] = {
        { .addr=ACCEL_ADDR, .flags=RT_I2C_WR, .buf=&reg, .len=1 },
        { .addr=ACCEL_ADDR, .flags=RT_I2C_RD, .buf=buf, .len=len }
    };
    return rt_i2c_transfer(bus, msg, 2) == 2;
}

static bool accel_write(struct rt_i2c_bus_device *bus, uint8_t reg, uint8_t value)
{
    uint8_t data[] = {reg,value}, check = (uint8_t)~value;
    struct rt_i2c_msg msg = { .addr=ACCEL_ADDR, .flags=RT_I2C_WR, .buf=data, .len=2 };
    return rt_i2c_transfer(bus, &msg, 1) == 1 &&
           accel_read(bus, reg, &check, 1) && check == value;
}

static int axis(const uint8_t *data)
{
    return (int16_t)(data[0] | ((uint16_t)data[1] << 8)) >> 4;
}

static bool current(unsigned id)
{
    rt_base_t key = rt_hw_interrupt_disable();
    bool valid = active && generation == id;
    rt_hw_interrupt_enable(key);
    return valid;
}

static void accel_session(struct rt_i2c_bus_device *bus, unsigned id)
{
    uint8_t who = 0, ctrl1 = 0, ctrl4 = 0, xyz[6];
    if (!bus || !accel_read(bus, 0x0f, &who, 1) || who != 0x11 ||
        !accel_read(bus, 0x20, &ctrl1, 1) || !accel_read(bus, 0x23, &ctrl4, 1) ||
        !current(id)) return;
    /* Match the standalone test, BDU, +/-2 g, 25 Hz XYZ sampling. */
    if (accel_write(bus, 0x23, 0x80) && current(id) && accel_write(bus, 0x20, 0x37)) {
        while (current(id)) {
            rt_thread_mdelay(100);
            if (!current(id)) break;
            bool ok = accel_read(bus, 0xa8, xyz, sizeof xyz);
            rt_base_t key = rt_hw_interrupt_disable();
            if (active && generation == id) {
                live.accel_ok = ok;
                if (ok) {
                    live.x = axis(xyz);
                    live.y = axis(xyz+2);
                    live.z = axis(xyz+4);
                }
            }
            rt_hw_interrupt_enable(key);
            if (!ok) break;
        }
    }
    /* Undo even partially completed setup, including after a fast exit. */
    bool restored = accel_write(bus, 0x20, ctrl1);
    if (!accel_write(bus, 0x23, ctrl4) || !restored)
        rt_kprintf("[diag] accel restore failed\n");
}

static void sample_sensors(void *arg)
{
    (void)arg;
    for (;;) {
        rt_base_t key = rt_hw_interrupt_disable();
        if (!active) {
            worker = false;
            rt_hw_interrupt_enable(key);
            return;
        }
        unsigned id = generation;
        rt_hw_interrupt_enable(key);
        accel_session(rt_i2c_bus_device_find("i2c1"), id);
        /* Retry a missing sensor slowly and allow an early exit. */
        for (unsigned n=0; n<20 && current(id); n++) rt_thread_mdelay(100);
    }
}

static rt_adc_device_t adc;
static uint8_t last_irq;
static rt_tick_t sampled;

static int jack_sample(void)
{
    if (!adc) return -1;
    /* The GPAI driver keeps old FIFO data across disable/enable. Require a
     * fresh period interrupt and invalidate the reading if sampling stops. */
    const struct aic_gpai_ch *ch = hal_gpai_ch_is_valid(7);
    if (!ch) return -1;
    rt_base_t key = rt_hw_interrupt_disable();
    rt_tick_t now = rt_tick_get();
    if (ch->irq_count != last_irq) {
        last_irq = ch->irq_count;
        sampled = now;
    }
    unsigned count = ch->fifo_valid_cnt;
    int value = (rt_tick_t)(now - sampled) < MS_TICKS(200) &&
                count && count <= AIC_GPAI_FIFO_MAX_DEPTH
              ? (int)(ch->fifo_data[count-1] & 4095) : -1;
    rt_hw_interrupt_enable(key);
    return value;
}

void hub_diag_board_leave(void)
{
    if (!active) return;
    rt_base_t key = rt_hw_interrupt_disable();
    active = false;
    rt_timer_stop(&motor_timer);
    motor_off(NULL);
    rt_timer_stop(&led_timer);
    light_off(NULL);
    generation++;
    live.accel_ok = false;
    rt_hw_interrupt_enable(key);
    if (adc) {
        rt_adc_disable(adc, 7);
        adc = NULL;
    }
}

void hub_diag_board_enter(void)
{
    hub_diag_board_leave();
    live = (struct hub_diag_board){ .jack_raw=-1, .headphone=-1 };
    adc = (rt_adc_device_t)rt_device_find("gpai");
    if (adc && rt_adc_enable(adc, 7) != RT_EOK) adc = NULL;
    last_irq = 0;
    sampled = rt_tick_get() - MS_TICKS(200);
    if (!initialized) {
        motor_off(NULL);
        rt_pin_mode(PD25, PIN_MODE_OUTPUT);
        rt_timer_init(&motor_timer, "diag_mot", motor_off, NULL, MS_TICKS(120),
                      RT_TIMER_FLAG_ONE_SHOT | RT_TIMER_FLAG_HARD_TIMER);
        light_off(NULL);
        rt_timer_init(&led_timer, "diag_led", light_off, NULL, MS_TICKS(900),
                      RT_TIMER_FLAG_ONE_SHOT | RT_TIMER_FLAG_HARD_TIMER);
        initialized = true;
    }
    rt_base_t key = rt_hw_interrupt_disable();
    active = true;
    bool launch = !worker;
    worker = true;
    rt_hw_interrupt_enable(key);
    if (launch) {
        rt_thread_t t = rt_thread_create("diag_xyz", sample_sensors, NULL, 3072, 22, 10);
        if (!t || rt_thread_startup(t) != RT_EOK) {
            if (t) rt_thread_delete(t);
            worker = false;
            rt_kprintf("[diag] accel task unavailable\n");
        }
    }
}

const struct hub_diag_board *hub_diag_board_poll(void)
{
    int value = jack_sample();
    rt_base_t key = rt_hw_interrupt_disable();
    snapshot = live;
    rt_hw_interrupt_enable(key);
    snapshot.jack_raw = value;
    /* CN5 normally ties DETECT low. An inserted plug releases it to R18. */
    snapshot.headphone = value < 0 ? -1 : value < 1024 ? 0 : value > 3072 ? 1 : -1;
    snapshot.usb = rt_pin_read(PA8);
    snapshot.stat = rt_pin_read(PD0);
    return &snapshot;
}
