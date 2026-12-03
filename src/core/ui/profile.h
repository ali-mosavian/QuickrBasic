/* View, Profile... and Profile Gutter: the profiled runs by procedure, their calls, and by line.
   How it works: profile.c. */
#ifndef UI_PROFILE_H
#define UI_PROFILE_H
#include "ui/dialog.h"

enum { UPROF_GUTTER = 7 }; /* the gutter's columns: "100.0%" and a space */

/* The box: Go To shows the procedure chosen; Calls... its callers and callees. */
void uprof_view(Session *S);
/* Its list, filled from the samples, the most first by self or by total; null: no memory. */
const DlogList *uprof_list(Session *S, bool by_total);
/* The box's line over the list: the samples, their time and spacing. */
const char *uprof_summary(const Session *S);
/* The Calls box's list for procedure root: its callers, then its callees, the most first; null: no
   memory. */
const DlogList *uprof_calls(Session *S, uint32_t root);
/* The gutter's shares from the samples: when a run returns, before the text is edited. */
void uprof_ran(Session *S);
/* The shares told of the text's edits; after undo's and jumps' hooks. */
void uprof_init(void);
/* Text line line's share on screen row row, cols columns from col, right-aligned; blank none. */
void uprof_gutter(Session *S, uint8_t row, uint8_t col, uint8_t cols, uint32_t line);
#endif
