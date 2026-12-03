/* View, Profile... and Profile Gutter: the profiled run as a tree of call paths, and by line.
   How it works: profile.c. */
#ifndef UI_PROFILE_H
#define UI_PROFILE_H
#include "ui/dialog.h"

enum { UPROF_GUTTER = 8 }; /* the gutter's columns: "100.0%", its heat, its edge */

/* The box: Go To shows the procedure chosen. */
void uprof_view(Session *S);
/* Its list, from the samples' call paths: from the module down, or callers first; its key hook
   opens and closes nodes. null: no memory. */
DlogList *uprof_list(Session *S, bool callers);
/* The box's line over the list: the samples, their time and spacing. */
const char *uprof_summary(const Session *S);
/* The gutter's shares from the samples: when a run returns, before the text is edited. */
void uprof_ran(Session *S);
/* The shares told of the text's edits; after undo's and jumps' hooks. */
void uprof_init(void);
/* Text line line's gutter on screen row row, cols columns from col: its share, its heat, its edge;
   only the edge none. */
void uprof_gutter(Session *S, uint8_t row, uint8_t col, uint8_t cols, uint32_t line);
#endif
