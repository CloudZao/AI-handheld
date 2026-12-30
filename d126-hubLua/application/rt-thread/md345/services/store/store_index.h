/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "services/store/store.h"

/* Only the UI merges a finished batch or changes the visible order. Always
 * trim the scratch page afterwards, even on error. On failure the old view
 * and next page number are intact. Reapply current filters after a merge. */
int store_merge(struct catalog *out,struct catalog *page,int raw_rows);
const struct store_entry *store_row(const struct catalog *out,unsigned index);
void store_filter(struct catalog *out,const char *query,const char *genre,bool popular,
                  bool (*exclude)(const struct store_entry *));
unsigned store_match_count(const struct catalog *out,const char *query,const char *genre,
                           bool (*exclude)(const struct store_entry *));
/* Genres follow first occurrence, independent of the current filters. */
unsigned store_genres(const struct catalog *out);
const char *store_genre(const struct catalog *out,unsigned index);
