#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum store_state { STORE_IDLE, STORE_LOADING, STORE_READY, STORE_OFFLINE, STORE_CLOCK, STORE_ERROR, STORE_LIMIT, STORE_POWER };
enum catalog_error { CATALOG_NETWORK, CATALOG_DNS, CATALOG_TLS, CATALOG_HTTP, CATALOG_DATA, CATALOG_MEMORY };
enum store_dl { DL_IDLE, DL_WORK, DL_OK, DL_FAIL, DL_CARD, DL_FULL, DL_HASH, DL_FORMAT, DL_STORAGE, DL_EXTRA, DL_BACKUP, DL_RANGE, DL_POWER, DL_RESCAN, DL_CONFLICT };
struct store_entry {
    char id[40], title[100], original_title[100], title_en[100], genre[48], author[64], file[72], sha256[65];
    char *intro; /* Owned by the catalog, NULL for empty text. */
    unsigned size, revision, downloads;
};
static inline const char *store_intro(const struct store_entry *g)
{
    return g && g->intro?g->intro:"";
}
#define STORE_CAPACITY 100 /* Transport batch size only. */
#define STORE_RESPONSE_MAX (192*1024)
#define STORE_INTRO_BUDGET (2u*STORE_RESPONSE_MAX)
struct catalog {
    unsigned count;
    uint32_t page_signature;
    unsigned page,total; /* Next batch and unfiltered row count. */
    bool more;
    struct store_index *index;
    unsigned focus; /* One-based request, consumed once by the UI. */
    size_t intro_bytes;
    int http_status;
    bool english; /* Snapshot for all pages of one refresh. */
    enum { LIST_COMPLETE, LIST_PARTIAL, LIST_OVERSIZE } notice;
    struct store_entry games[STORE_CAPACITY];
};
extern struct catalog store;
extern volatile enum store_state store_state;
void catalog_error(enum catalog_error why,int status);
extern volatile enum catalog_error store_error;
extern volatile enum store_dl store_dl;
extern volatile unsigned store_missing;
extern volatile unsigned store_percent, store_tick, store_attempt;
extern volatile unsigned store_got, store_total, store_speed;
void store_disconnected(void);
void store_refresh(void);
unsigned store_count(void);
const struct store_entry *store_at(unsigned index);
void store_retry(void);
void store_reorder(void);
bool store_reading(void);
bool store_updating(void);
struct store_options {
    char query[21], genre[48];
    char just_installed[40]; /* Keep Play available until the next explicit filter. */
    unsigned installed; /* 0 all, 1 new, 2 installed */
    bool popular;
};
extern struct store_options shop;
static inline bool store_filtered(void)
{
    return *shop.query || *shop.genre || shop.installed || shop.popular;
}
unsigned store_matches(const char *query);
bool store_same_game(const struct store_entry *g,const char *name);
void store_fetch_cover(unsigned index);
void store_install(unsigned index,bool replace);
void store_cancel(void);
void store_leave(void);
void store_poll(void);
bool store_scanning(void);
bool store_busy(void);
const char *store_local_name(unsigned index);
const uint16_t *store_cover_px(unsigned index);
bool store_valid_id(const char *id);
bool store_game_dir(const char *file,char *dir,size_t cap);
bool store_path(const char *file,char *path,size_t cap);
/* Start with a zeroed catalog. Release strings and page history with store_reset. */
int store_parse(struct catalog *out,const char *body);
void store_trim(struct catalog *out,unsigned keep);
void store_reset(struct catalog *out);
