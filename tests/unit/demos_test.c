/* The app's demos refreshed in the user's folder (plat/host/demos.h). */
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "plat/host/demos.h"
#include "unit.h"

static char root[] = "/tmp/qb_demos_XXXXXX";
static char from[64], to[64];

/* File name under dir written with text. */
static void
put(const char *const dir, const char *const name, const char *const text)
{
    char path[160];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *const f = fopen(path, "wb");
    CHECK(f && fputs(text, f) >= 0);
    fclose(f);
}

/* File name under dir is text. */
static bool
is(const char *const dir, const char *const name, const char *const text)
{
    char path[160], got[64] = {};
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *const f = fopen(path, "rb");

    if (!f)
        return false;

    fread(got, 1, sizeof got - 1, f);
    fclose(f);
    return !strcmp(got, text);
}

static void
made(void)
{
    CHECK(mkdtemp(root));
    snprintf(from, sizeof from, "%s/app", root);
    snprintf(to, sizeof to, "%s/user", root);
    CHECK(!mkdir(from, 0755) && !mkdir(to, 0755));
    char pkg[80];
    snprintf(pkg, sizeof pkg, "%s/pkg", from);
    CHECK(!mkdir(pkg, 0755));
}

static void
gone(void)
{
    char cmd[100];
    snprintf(cmd, sizeof cmd, "rm -r %s", root);
    CHECK(!system(cmd));
    memcpy(root + sizeof root - 7, "XXXXXX", 6);
}

/* Once a demo was copied only where missing: a copy of an older one stayed, and once the language
   changed it would not run (CHARLIE.BAS's SCREEN 13 on two pages). A copy as the app left it now
   takes the newer demo; one the user edited stays; one from before the app kept track goes to
   old/, the newer demo in its place. */
TEST(demos_refresh_replaces_stale_unedited_copies)
{
    made();
    put(from, "A.BAS", "a1");
    put(from, "pkg/B.BAS", "b1");
    demos_refresh(from, to);
    CHECK(is(to, "A.BAS", "a1") && is(to, "pkg/B.BAS", "b1"));

    put(from, "A.BAS", "a2"); /* a newer app */
    put(from, "pkg/B.BAS", "b2");
    put(to, "pkg/B.BAS", "mine"); /* edited */
    demos_refresh(from, to);
    CHECK(is(to, "A.BAS", "a2"));
    CHECK(is(to, "pkg/B.BAS", "mine"));

    put(from, "pkg/B.BAS", "b3");
    demos_refresh(from, to);
    CHECK(is(to, "pkg/B.BAS", "mine")); /* still the user's */
    gone();
}

/* A folder from before the app kept track: a copy unlike the app's to old/, the app's in its place;
   one like it left as it is. */
TEST(demos_refresh_moves_untracked_copies_aside)
{
    made();
    put(from, "A.BAS", "a2");
    put(from, "C.BAS", "c1");
    put(to, "A.BAS", "a1");
    put(to, "C.BAS", "c1");
    demos_refresh(from, to);
    CHECK(is(to, "A.BAS", "a2") && is(to, "old/A.BAS", "a1"));
    CHECK(is(to, "C.BAS", "c1") && !is(to, "old/C.BAS", "c1"));
    gone();
}
