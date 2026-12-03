/* The app's demos in the user's folder. How it works: demos.h. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "plat/host/demos.h"
#include "util/hash.h"

static const char MANIFEST[] = ".demos";

enum { PATH_ROOM = 4096 };

/* A file the app put in the user's folder: its path there, from the folder, and its hash then. */
typedef struct {
    char    *path;
    uint32_t hash;
} placed_t;

/* The manifest: n files, cap of room. */
typedef struct {
    placed_t *at;
    size_t    n, cap;
} manifest_t;

/* File path's bytes, their count to *n; null none. */
static uint8_t *
slurp(const char *const path, size_t *const n)
{
    FILE *const f   = fopen(path, "rb");
    uint8_t    *buf = nullptr;
    *n              = 0;

    for (size_t cap = 0, got = 1; f && got;) {
        if (*n == cap) {
            uint8_t *const more = realloc(buf, cap = cap ? 2 * cap : 8192);

            if (!more)
                break;

            buf = more;
        }

        *n += got = fread(buf + *n, 1, cap - *n, f);
    }

    if (f)
        fclose(f);

    return buf ? buf : f ? malloc(1)
                         : nullptr;
}

/* n bytes at p written as file path. false: not. */
static bool
spill(const char *const path, const uint8_t *const p, const size_t n)
{
    FILE *const f  = fopen(path, "wb");
    const bool  ok = f && fwrite(p, 1, n, f) == n;
    return (f ? fclose(f) == 0 : false) && ok;
}

static uint32_t
hash(const uint8_t *const p, const size_t n)
{
    return fnv(FNV_SEED, p, (uint32_t) n);
}

/* m's file at path, null none. */
static placed_t *
placed(const manifest_t *const m, const char *const path)
{
    for (size_t i = 0; i < m->n; i++)
        if (!strcmp(m->at[i].path, path))
            return &m->at[i];

    return nullptr;
}

/* path with hash in m, put there again or anew. */
static void
place(manifest_t *const m, const char *const path, const uint32_t hash)
{
    placed_t *p = placed(m, path);

    if (!p && m->n == m->cap) {
        placed_t *const more = realloc(m->at, (m->cap = m->cap ? 2 * m->cap : 64) * sizeof *more);

        if (!more)
            return;

        m->at = more;
    }

    if (!p) {
        p  = &m->at[m->n++];
        *p = (placed_t) { strdup(path), 0 };
    }

    p->hash = hash;
}

/* Folder to's manifest: its lines, a hash in hex and a path. */
static manifest_t
manifest_read(const char *const to)
{
    char       path[PATH_ROOM], line[PATH_ROOM];
    manifest_t m = {};
    snprintf(path, sizeof path, "%s/%s", to, MANIFEST);
    FILE *const f = fopen(path, "r");

    while (f && fgets(line, sizeof line, f)) {
        char          *rest;
        const uint32_t h = (uint32_t) strtoul(line, &rest, 16);

        if (*rest++ != ' ')
            continue;

        rest[strcspn(rest, "\n")] = 0;
        place(&m, rest, h);
    }

    if (f)
        fclose(f);

    return m;
}

static void
manifest_write(const char *const to, manifest_t *const m)
{
    char path[PATH_ROOM];
    snprintf(path, sizeof path, "%s/%s", to, MANIFEST);
    FILE *const f = fopen(path, "w");

    for (size_t i = 0; i < m->n; i++) {
        if (f)
            fprintf(f, "%08x %s\n", m->at[i].hash, m->at[i].path);

        free(m->at[i].path);
    }

    if (f)
        fclose(f);

    free(m->at);
}

/* Each folder of path, from root's, made. */
static void
folders(const char *const root, const char *const rel)
{
    char path[PATH_ROOM];

    for (const char *s = strchr(rel, '/'); s; s = strchr(s + 1, '/')) {
        snprintf(path, sizeof path, "%s/%.*s", root, (int) (s - rel), rel);
        mkdir(path, 0755);
    }
}

/* The app's file rel, n bytes at p, refreshed in folder to. */
static void
refresh(const char *const to, const char *const rel, const uint8_t *const p, const size_t n,
        manifest_t *const m)
{
    char           on[PATH_ROOM], old[PATH_ROOM], aside[PATH_ROOM];
    const uint32_t want = hash(p, n);
    size_t         had;
    snprintf(on, sizeof on, "%s/%s", to, rel);
    uint8_t *const        there = slurp(on, &had);
    const uint32_t        now   = there ? hash(there, had) : 0;
    const placed_t *const was   = placed(m, rel);
    struct stat           st;
    free(there);

    if (there && now == want) {
        place(m, rel, want);
        return;
    }

    if (there && was && was->hash != now) /* edited: the user's */
        return;

    if (there && !was) { /* from before the manifest: moved to old/ */
        snprintf(aside, sizeof aside, "old/%s", rel);
        snprintf(old, sizeof old, "%s/%s", to, aside);
        folders(to, aside);

        if (!stat(old, &st) || rename(on, old))
            return;
    }

    folders(to, rel);

    if (spill(on, p, n))
        place(m, rel, want);
}

/* The files of folder from, rel from the app's first, refreshed in folder to. */
static void
walk(const char *const from, const char *const rel, const char *const to, manifest_t *const m)
{
    char           dir[PATH_ROOM];
    struct dirent *e;
    snprintf(dir, sizeof dir, "%s%s%s", from, *rel ? "/" : "", rel);
    DIR *const d = opendir(dir);

    while (d && (e = readdir(d))) {
        char        at[PATH_ROOM], sub[PATH_ROOM];
        struct stat st;
        size_t      n;

        if (e->d_name[0] == '.')
            continue;

        snprintf(sub, sizeof sub, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
        snprintf(at, sizeof at, "%s/%s", from, sub);

        if (stat(at, &st))
            continue;

        if (S_ISDIR(st.st_mode)) {
            walk(from, sub, to, m);
            continue;
        }

        uint8_t *const p = slurp(at, &n);

        if (p)
            refresh(to, sub, p, n, m);

        free(p);
    }

    if (d)
        closedir(d);
}

void
demos_refresh(const char *const from, const char *const to)
{
    manifest_t m = manifest_read(to);
    walk(from, "", to, &m);
    manifest_write(to, &m);
}
