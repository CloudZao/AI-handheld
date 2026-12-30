/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum ai_state {
    AI_IDLE, AI_CONNECT, AI_READY, AI_RECORD, AI_ANSWER, AI_SPEAK, AI_BIND,
    AI_OFFLINE, AI_CLOCK, AI_CONFIG, AI_LINK, AI_PROTOCOL, AI_TIMEOUT, AI_AUDIO, AI_MEMORY
};
struct ai_view {
    enum ai_state state;
    char question[160],answer[8192];
    bool searching,stopped,unheard,play_failed,sending_voice;
    unsigned revision;
};
static inline bool ai_replying(enum ai_state state){return state==AI_ANSWER || state==AI_SPEAK;}
static inline bool ai_can_ask(enum ai_state state)
{
    return state==AI_READY || state==AI_TIMEOUT || ai_replying(state);
}
bool ai_interrupt(void);
bool ai_waiting(void);
bool ai_cancelled(void);
void ai_start(void);
void ai_stop(void);
bool ai_busy(void);
void ai_keys(uint32_t keys,unsigned percent);
bool ai_ask(const char *text);
bool ai_poll(struct ai_view *out);
extern struct ai_view chat;
extern char ai_edit[128];
