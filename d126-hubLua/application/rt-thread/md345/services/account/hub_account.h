/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

struct hub_account {
    bool known,bound,error;
    char code[7],nickname[96];
    const char *avatar_status;
};
extern struct hub_account account;
extern const uint16_t *hub_avatar;
bool account_poll(uint64_t now);
void account_refresh(void);
void account_presented(void);
