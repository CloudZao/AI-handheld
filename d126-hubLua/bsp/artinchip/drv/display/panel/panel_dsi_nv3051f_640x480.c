/* SPDX-License-Identifier: Apache-2.0 */

#include <aic_hal_dsi.h>
#include "panel_com.h"
#include "panel_dsi.h"
#if defined(AIC_NV3051F_HD35098) && defined(AIC_XPWM4_PWM_MODE) && defined(AIC_XPWM_DRV_V11)
#define HD35098_HAS_PWM
#include <aic_hal_gpio.h>
#include <hal_xpwm.h>
#endif

/* Each pair is a separate DCS short write, including
 * consecutive FF commands. Page 1, register 20 = 90 selects two lanes. */
static const u8 nv3051f_init[][2] = {
#ifdef AIC_NV3051F_HD35098
#include "nv3051f_hd35098.inc"
#else
    { 0xFF, 0x30 }, { 0xFF, 0x52 }, { 0xFF, 0x01 }, { 0xE3, 0x00 },
    { 0x20, 0x90 }, { 0x24, 0x12 }, { 0x25, 0x1E }, { 0x26, 0x6F },
    { 0x27, 0x52 }, { 0x28, 0x67 }, { 0x29, 0x01 }, { 0x2A, 0xDF },
    { 0x37, 0x9C }, { 0x38, 0xA7 }, { 0x39, 0x53 }, { 0x44, 0x00 },
    { 0x49, 0x3C }, { 0x59, 0xFE }, { 0x5C, 0x00 }, { 0x80, 0x20 },
    { 0x91, 0x77 }, { 0x92, 0x77 }, { 0xA0, 0x55 }, { 0xA1, 0x50 },
    { 0xA4, 0x9C }, { 0xA7, 0x02 }, { 0xA8, 0x01 }, { 0xA9, 0x01 },
    { 0xAA, 0xFC }, { 0xAB, 0x28 }, { 0xAC, 0x06 }, { 0xAD, 0x06 },
    { 0xAE, 0x06 }, { 0xAF, 0x03 }, { 0xB0, 0x08 }, { 0xB1, 0x26 },
    { 0xB2, 0x28 }, { 0xB3, 0x28 }, { 0xB4, 0x33 }, { 0xB5, 0x08 },
    { 0xB6, 0x26 }, { 0xB7, 0x08 }, { 0xB8, 0x26 }, { 0xFF, 0x30 },
    { 0xFF, 0x52 }, { 0xFF, 0x02 }, { 0xB0, 0x0B }, { 0xB1, 0x16 },
    { 0xB2, 0x17 }, { 0xB3, 0x2C }, { 0xB4, 0x32 }, { 0xB5, 0x3B },
    { 0xB6, 0x29 }, { 0xB7, 0x40 }, { 0xB8, 0x0D }, { 0xB9, 0x05 },
    { 0xBA, 0x12 }, { 0xBB, 0x10 }, { 0xBC, 0x12 }, { 0xBD, 0x15 },
    { 0xBE, 0x19 }, { 0xBF, 0x0E }, { 0xC0, 0x16 }, { 0xC1, 0x0A },
    { 0xD0, 0x0C }, { 0xD1, 0x17 }, { 0xD2, 0x14 }, { 0xD3, 0x2E },
    { 0xD4, 0x32 }, { 0xD5, 0x3C }, { 0xD6, 0x22 }, { 0xD7, 0x3D },
    { 0xD8, 0x0D }, { 0xD9, 0x07 }, { 0xDA, 0x13 }, { 0xDB, 0x13 },
    { 0xDC, 0x11 }, { 0xDD, 0x15 }, { 0xDE, 0x19 }, { 0xDF, 0x10 },
    { 0xE0, 0x17 }, { 0xE1, 0x0A }, { 0xFF, 0x30 }, { 0xFF, 0x52 },
    { 0xFF, 0x03 }, { 0x00, 0x2A }, { 0x01, 0x2A }, { 0x02, 0x2A },
    { 0x03, 0x2A }, { 0x04, 0x61 }, { 0x05, 0x80 }, { 0x06, 0xC7 },
    { 0x07, 0x01 }, { 0x08, 0x82 }, { 0x09, 0x83 }, { 0x30, 0x2A },
    { 0x31, 0x2A }, { 0x32, 0x2A }, { 0x33, 0x2A }, { 0x34, 0xA1 },
    { 0x35, 0xC5 }, { 0x36, 0x80 }, { 0x37, 0x23 }, { 0x40, 0x82 },
    { 0x41, 0x83 }, { 0x42, 0x80 }, { 0x43, 0x81 }, { 0x44, 0x55 },
    { 0x45, 0xE6 }, { 0x46, 0xE5 }, { 0x47, 0x55 }, { 0x48, 0xE8 },
    { 0x49, 0xE7 }, { 0x50, 0x02 }, { 0x51, 0x01 }, { 0x52, 0x04 },
    { 0x53, 0x03 }, { 0x54, 0x55 }, { 0x55, 0xEA }, { 0x56, 0xE9 },
    { 0x57, 0x55 }, { 0x58, 0xEC }, { 0x59, 0xEB }, { 0x7E, 0x02 },
    { 0x7F, 0x80 }, { 0xE0, 0x5A }, { 0xB1, 0x00 }, { 0xB4, 0x0E },
    { 0xB5, 0x0F }, { 0xB6, 0x04 }, { 0xB7, 0x07 }, { 0xB8, 0x06 },
    { 0xB9, 0x05 }, { 0xBA, 0x0F }, { 0xC7, 0x00 }, { 0xCA, 0x0E },
    { 0xCB, 0x0F }, { 0xCC, 0x04 }, { 0xCD, 0x07 }, { 0xCE, 0x06 },
    { 0xCF, 0x05 }, { 0xD0, 0x0F }, { 0x81, 0x0F }, { 0x84, 0x0E },
    { 0x85, 0x0F }, { 0x86, 0x07 }, { 0x87, 0x04 }, { 0x88, 0x05 },
    { 0x89, 0x06 }, { 0x8A, 0x00 }, { 0x97, 0x0F }, { 0x9A, 0x0E },
    { 0x9B, 0x0F }, { 0x9C, 0x07 }, { 0x9D, 0x04 }, { 0x9E, 0x05 },
    { 0x9F, 0x06 }, { 0xA0, 0x00 }, { 0xFF, 0x30 }, { 0xFF, 0x52 },
    { 0xFF, 0x02 }, { 0x01, 0x01 }, { 0x02, 0xDA }, { 0x03, 0xBA },
    { 0x04, 0xA8 }, { 0x05, 0x9A }, { 0x06, 0x70 }, { 0x07, 0xFF },
    { 0x08, 0x91 }, { 0x09, 0x90 }, { 0x0A, 0xFF }, { 0x0B, 0x8F },
    { 0x0C, 0x60 }, { 0x0D, 0x58 }, { 0x0E, 0x48 }, { 0x0F, 0x38 },
    { 0x10, 0x2B }, { 0xFF, 0x30 }, { 0xFF, 0x52 }, { 0xFF, 0x00 },
    { 0x36, 0x00 }, { 0x3A, 0x70 },
#endif
};

#if defined(AIC_NV3051F_HD35098)
/* Read once while still in LP command mode. A completed TX alone does not
 * tell us whether the panel is connected. Never interpret an empty FIFO. */
static void hd35098_check_power(struct aic_panel *panel, void *dsi)
{
    const u8 cmd = DSI_DCS_GET_POWER_MODE;
    u32 status = reg_read(dsi + DSI_CMD_PKG_STA);
    u32 read_time = reg_read(dsi + DSI_PHY_RD_TIME);
    unsigned int i;

    if (!(status & DSI_CMD_PKG_STA_PLD_R_EMPTY) ||
        (status & DSI_CMD_PKG_STA_RD_CMD_BUSY) ||
        panel_dsi_set_maximum_return_packet_size(panel, 1) < 0) {
        pr_info("HD35098: skip power read, status=0x%x\n", status);
        return;
    }
    /* Allow time for the LP bus turnaround and restore the video defaults. */
    reg_write(dsi + DSI_PHY_RD_TIME, 4096);
    dsi_cmd_wr(dsi, DSI_DT_DCS_RD_P0, 0, &cmd, 1);
    for (i = 0; i < 2000; i++) {
        status = reg_read(dsi + DSI_CMD_PKG_STA);
        if (!(status & (DSI_CMD_PKG_STA_RD_CMD_BUSY |
                        DSI_CMD_PKG_STA_PLD_R_EMPTY)) &&
            !(reg_read(dsi + DSI_PHY_STA) & DSI_PHY_STA_PHY_DIRECTION))
            break;
        aic_udelay(10);
    }
    reg_clr_bit(dsi + DSI_CTL, DSI_CTL_PKG_CFG_BTA_EN);
    reg_write(dsi + DSI_PHY_RD_TIME, read_time);
    if (i < 2000)
        pr_info("HD35098: DCS 0x0A reply=0x%02x\n",
                reg_read(dsi + DSI_GEN_PD_CFG) & 0xff);
    else
        pr_info("HD35098: no power reply, status=0x%x phy=0x%x\n",
                status, reg_read(dsi + DSI_PHY_STA));
}
#endif

#ifdef HD35098_HAS_PWM
/* PD17 is wired to EN, so keep it low until the timer is configured.
 * PWM controls brightness. The LED current limit is set by UR9. */
static int hd35098_pwm_running;

static void hd35098_pwm_off(void)
{
    hal_gpio_clr_output(PD_GROUP, 17);
    hal_gpio_direction_output(PD_GROUP, 17);
    hal_gpio_set_func(PD_GROUP, 17, 1);
    if (hd35098_pwm_running) {
        hal_xpwm_disable(4);
        hd35098_pwm_running = 0;
    }
}

static int hd35098_pwm_start(void)
{
    const u32 period_ns = 50000; /* 20 kHz */
    const struct aic_xpwm_arg *pwm = &g_xpwm_args[4];

    if (hal_gpio_name2pin(AIC_PANEL_ENABLE_GPIO) != PD17 ||
        !pwm->available || pwm->xpwm_mode != XPWM_PWM_MODE ||
        !pwm->tb_clk_rate || pwm->act_clk_rate <= 0 ||
        pwm->act_clk_rate % pwm->tb_clk_rate)
        goto fail;

    if (hal_xpwm_set(4, period_ns / 2, period_ns, 0) ||
        !pwm->period || pwm->duty * 2 != pwm->period ||
        hal_xpwm_enable(4))
        goto fail;
    hd35098_pwm_running = 1;
    aic_udelay(100);
    /* D12P XPWM v1.1: check the hardware period, compare and counter events.
     * hal_xpwm_get() alone would return the cached software settings. */
    if (!hal_xpwm_is_enable(4) ||
        reg_read((void *)(XPWM4_BASE + 0x50)) != pwm->period ||
        reg_read((void *)(XPWM4_BASE + 0x60)) != pwm->duty ||
        !(hal_xpwm_int_stat(4) & BIT(CNT_CMP_FLG_SHIFT)))
        goto fail;
#ifdef AIC_HD35098_BACKLIGHT_LIMITED
    if (hal_gpio_set_func(PD_GROUP, 17, 3))
        goto fail;
    pr_info("HD350128: auto BL PD17 XPWM4 20 kHz 50%% (%u/%u)\n",
            pwm->duty, pwm->period);
#else
    hd35098_pwm_off();
    pr_info("HD35098: XPWM4 self-test OK (%u/%u), PD17 held low\n",
            pwm->duty, pwm->period);
#endif
    return 0;
fail:
    hd35098_pwm_off();
    pr_err("HD35098: PWM setup failed, backlight OFF\n");
    return -1;
}

static int hd35098_disable(struct aic_panel *panel)
{
    hd35098_pwm_off();
    return panel_default_disable(panel);
}
#endif

enum nv3051f_source {
    NV3051F_VIDEO,
    NV3051F_INTERNAL,
    NV3051F_BIST_SYNC,
    NV3051F_VENDOR_DEFAULT,
};

/* Re-initialize the glass without touching the current backlight setting. */
static int nv3051f_set_source(struct aic_panel *panel, enum nv3051f_source source)
{
    void *dsi = (void *)MIPI_DSI_BASE;
    void *video_cfg = dsi + DSI_VID_MODE_CFG;
    struct gpio_desc reset;
    unsigned int i;
    int ret;

    panel_dsi_send_perpare(panel);
    /* The host starts its HS clock at DI enable. Keep CLK in LP-11 through
     * panel reset and the page 1 two-lane selection. */
    dsi_hs_clk(dsi, 0);

    panel_get_gpio(&reset, NV3051F_RESET_PIN);
    panel_gpio_set_value(&reset, 1);
    aic_delay_ms(20);
    panel_gpio_set_value(&reset, 0);
    aic_delay_ms(50);
    panel_gpio_set_value(&reset, 1);
    aic_delay_ms(200);

    for (i = 0; i < ARRAY_SIZE(nv3051f_init); i++) {
#ifdef AIC_NV3051F_HD35098
        /* The vendor places the optional BIST pair after E3 on page 1.
         * With external sync, keep the board's two-lane video setup. */
        if (i == 4 && nv3051f_init[i][0] == 0x20) {
            if (source == NV3051F_VENDOR_DEFAULT)
                continue;
            if (source == NV3051F_INTERNAL || source == NV3051F_BIST_SYNC) {
                const u8 bist[][2] = {{0xF6, 0xC0}, {0xF0, 0x0C}};
                for (unsigned int j = 0; j < ARRAY_SIZE(bist); j++) {
                    ret = mipi_dsi_dcs_send(panel, bist[j], sizeof(bist[j]));
                    if (ret < 0)
                        return ret;
                }
                if (source == NV3051F_INTERNAL)
                    continue;
            }
        }
#endif
        ret = mipi_dsi_dcs_send(panel, nv3051f_init[i], sizeof(nv3051f_init[i]));
        if (ret < 0) {
            pr_err("NV3051F init write %u failed: %d\n", i, ret);
            return ret;
        }
    }

    ret = panel_dsi_dcs_exit_sleep_mode(panel);
    if (ret < 0)
        return ret;
    aic_delay_ms(200);
    ret = panel_dsi_dcs_set_display_on(panel);
    if (ret < 0)
        return ret;
    aic_delay_ms(100);
#ifdef AIC_NV3051F_HD35098
    if (source == NV3051F_INTERNAL) {
        pr_info("HD35098: BIST requested, DE stopped, HS clock off\n");
        return 0;
    }
#endif
    panel_dsi_dcs_send_seq(panel, 0x35, 0x00);
    aic_delay_ms(20);

#if defined(AIC_NV3051F_HD35098)
    hd35098_check_power(panel, dsi);
#endif
    dsi_hs_clk(dsi, 1);
    panel_dsi_setup_realmode(panel);
    /* This module loses synchronization on LP transitions in blanking.
     * Non-burst + VID_HBP keeps HFP/HBP in HS. Override the four vertical
     * LP defaults for this panel only, before starting DE scanout. */
    reg_clr_bits(video_cfg, DSI_VID_MODE_CFG_LP_EN_VSA |
                 DSI_VID_MODE_CFG_LP_EN_VBP | DSI_VID_MODE_CFG_LP_EN_VFP |
                 DSI_VID_MODE_CFG_LP_EN_VACT);
    panel_de_timing_enable(panel, 40);
    return 0;
}

#if defined(AIC_NV3051F_HD35098) && defined(RT_USING_FINSH)
int hd35098_test_source(int bist, int vendor_default)
{
    struct aic_panel *panel = &dsi_nv3051f_640x480;
    enum nv3051f_source source;
    int ret;

    if (bist)
        source = vendor_default ? NV3051F_INTERNAL : NV3051F_BIST_SYNC;
    else
        source = vendor_default ? NV3051F_VENDOR_DEFAULT : NV3051F_VIDEO;
    panel_de_timing_disable(panel, 20);
    ret = nv3051f_set_source(panel, source);
    if (ret < 0 && source != NV3051F_VIDEO)
        nv3051f_set_source(panel, NV3051F_VIDEO);
    return ret;
}
#endif

static int nv3051f_enable(struct aic_panel *panel)
{
    void *video_cfg = (void *)MIPI_DSI_BASE + DSI_VID_MODE_CFG;
    int ret;

    panel_backlight_disable(panel, 0);
#ifdef AIC_NV3051F_HD35098
    /* Drive EN low before reset. The stock D126 current setting is 40 mA. */
#if !defined(AIC_PANEL_ENABLE_GPIO) || defined(AIC_PANEL_ENABLE_GPIO_LOW) || defined(AIC_PWM_BACKLIGHT_CHANNEL)
#error HD35098 bring-up requires an active-high GPIO backlight enable
#endif
#ifdef HD35098_HAS_PWM
    hd35098_pwm_off();
#else
    struct gpio_desc bl;
    panel_get_gpio(&bl, AIC_PANEL_ENABLE_GPIO);
    panel_gpio_set_value(&bl, 0);
#endif
#endif
    panel_di_enable(panel, 0);
    ret = nv3051f_set_source(panel, NV3051F_VIDEO);
    if (ret < 0)
        return ret;
#ifdef AIC_NV3051F_HD35098
#if defined(HD35098_HAS_PWM) && !defined(AIC_MD345)
    /* The board must limit LED current to 20 mA. Never bypass PWM on failure. */
    if (hd35098_pwm_start() < 0)
        return -1;
#endif
#ifndef AIC_HD35098_BACKLIGHT_LIMITED
    pr_info("HD350128C30-H-V1: backlight OFF, check 20 mA hardware limit\n");
#endif
#else
    panel_backlight_enable(panel, 0);
#endif
    pr_info("NV3051F: %u writes, 640x480 RGB888, 2 lanes, reset %s, video=0x%08x\n",
            (unsigned int)ARRAY_SIZE(nv3051f_init), NV3051F_RESET_PIN,
            reg_read(video_cfg));
    return 0;
}

static struct aic_panel_funcs nv3051f_funcs = {
    .prepare = panel_default_prepare,
    .enable = nv3051f_enable,
#ifdef HD35098_HAS_PWM
    .disable = hd35098_disable,
#else
    .disable = panel_default_disable,
#endif
    .unprepare = panel_default_unprepare,
    .register_callback = panel_register_callback,
};

static struct display_timing nv3051f_timing = {
#ifdef AIC_NV3051F_HD35098
    /* RGB888 on two lanes: 22 MHz gives 264 Mb/s and D-PHY range 0x04.
     * At 22.5 MHz the SDK switches to 0x14 and this module loses HS RX. */
    .pixelclock = 22000000,
#else
    .pixelclock = 22500000,
#endif
    .hactive = 640,
    .hfront_porch = 46,
#ifdef AIC_NV3051F_HD35098
    /* Vendor forward-scan timings, 732 x 512 including blanking. */
    .hback_porch = 44,
    .hsync_len = 2,
    .vback_porch = 14,
    .vsync_len = 2,
#else
    .hback_porch = 36,
    .hsync_len = 10,
    .vback_porch = 12,
    .vsync_len = 4,
#endif
    .vactive = 480,
    .vfront_porch = 16,
};

static struct panel_dsi nv3051f_dsi = {
#ifdef AIC_NV3051F_HD35098
    /* HSA is only 3 byte clocks at 2 pixels, RGB888, 2 lanes.
     * Sync events avoid the DSI errors seen with a separate sync end. */
    .mode = DSI_MOD_VID_EVENT | DSI_MOD_VID_HBP,
#else
    .mode = DSI_MOD_VID_PULSE | DSI_MOD_VID_HBP,
#endif
    .format = DSI_FMT_RGB888,
    .lane_num = 2,
};

struct aic_panel dsi_nv3051f_640x480 = {
#ifdef AIC_NV3051F_HD35098
    .name = "HD350128C30-H-V1",
#else
    .name = "JC-LCM035-005",
#endif
    .timings = &nv3051f_timing,
    .funcs = &nv3051f_funcs,
    .dsi = &nv3051f_dsi,
    .connector_type = AIC_MIPI_COM,
};

#if defined(AIC_MD345) && defined(HD35098_HAS_PWM) && defined(AIC_HD35098_BACKLIGHT_LIMITED)
int hd350128_after_frame(void)
{
    u32 phy = reg_read((void *)(MIPI_DSI_BASE + DSI_PHY_STA));
    pr_info("HD350128: first frame ready, PHY=0x%x\n", phy);
    if (!(phy & DSI_PHY_STA_PHY_LOCK))
        return -1;
    return hd35098_pwm_start();
}
#endif
