/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef D126_HUB_RETRY_H
#define D126_HUB_RETRY_H

#define HUB_RETRY_ATTEMPTS 10
#define HUB_IP_CHECKS 10

/* Delay after the first, second and subsequent transient failures. */
static inline unsigned hub_retry_ms(unsigned failures)
{
    return failures<=1?500:failures==2?1000:2000;
}
#endif
