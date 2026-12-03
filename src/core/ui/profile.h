/* View, Profile...: the profiled runs' procedures by time. How it works: profile.c. */
#ifndef UI_PROFILE_H
#define UI_PROFILE_H
#include "ui/dialog.h"

/* The box: Go To shows the procedure chosen. */
void uprof_view(Session *S);
/* Its list, filled from the samples, the most first by self or by total; null: no memory. */
const DlogList *uprof_list(Session *S, bool by_total);
/* The box's line over the list: the samples, their time and rate. */
const char *uprof_summary(const Session *S);
#endif
