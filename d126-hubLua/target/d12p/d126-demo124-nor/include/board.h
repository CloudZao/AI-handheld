/*
 * Copyright (c) 2022-2026, ArtInChip Technology Co., Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 * Modified for the D126 handheld by the AI-handheld project, 2026-12-30.
 *
 * Authors: weilin.peng@artinchip.com
 */

#ifndef __AIC_BOARD_H__
#define __AIC_BOARD_H__

#include <rtconfig.h>

#if (defined(AIC_MD345) && !defined(AIC_DIAG345)) || \
    (defined(KERNEL_BAREMETAL) && defined(AIC_AB_SYSTEM_INTERFACE))
#define BOARD_CHARGER_STAT_PD0
#endif

#if defined(KERNEL_RTTHREAD)
#elif defined(KERNEL_FREERTOS)
#elif defined(KERNEL_BAREMETAL)
void aic_hw_board_init(void);
#endif

#endif /* __AIC_BOARD_H__ */
