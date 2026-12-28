#define _GNU_SOURCE
#include "device.h"

#include "../src/vm.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void *check_alloc(void *p)
{
    if (!p) { fputs("out of memory\n", stderr); exit(1); }
    return p;
}
static char *join(const char *folder, const char *name, const char *end)
{
    char *s;
    if (asprintf(&s, "%s%s%s%s", folder, *folder && folder[strlen(folder) - 1] != '/' ? "/" : "", name, end) < 0) check_alloc(NULL);
    return s;
}

/* ---- Files and folders ---------------------------------------------------- */

void add_string_to(Strings *l, const char *s)
{
    l->items = check_alloc(realloc(l->items, (l->n + 1) * sizeof *l->items));
    l->items[l->n++] = check_alloc(strdup(s));
}
void free_strings(Strings *l)
{
    for (size_t i = 0; i < l->n; i++) free(l->items[i]);
    free(l->items);
    *l = (Strings){0};
}
static int by_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

bool is_folder(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}
bool is_device(const char *folder)
{
    char *path = join(folder, DEVICE_FILE, "");
    bool is = access(path, F_OK) == 0;
    free(path);
    return is;
}

Strings find_devices(const char *project)
{
    Strings l = {0};
    DIR *d = opendir(project);
    for (struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.') continue;
        char *folder = join(project, e->d_name, "");
        if (is_folder(folder) && is_device(folder)) add_string_to(&l, folder);
        free(folder);
    }
    if (d) closedir(d);
    if (l.n) qsort(l.items, l.n, sizeof *l.items, by_name);
    return l;
}

static bool same_file(const char *a, const char *b)
{
    struct stat x, y;
    return !strcmp(a, b) || (stat(a, &x) == 0 && stat(b, &y) == 0 && x.st_dev == y.st_dev && x.st_ino == y.st_ino);
}
static void add_once(Strings *l, const char *path)
{
    for (size_t i = 0; i < l->n; i++) if (same_file(l->items[i], path)) return;
    add_string_to(l, path);
}
void list_sources(Strings *l, const char *path, const char *skip)
{
    DIR *d = opendir(path);
    if (!d) { add_once(l, path); return; }
    Strings found = {0};
    for (struct dirent *e; (e = readdir(d));) {
        size_t n = strlen(e->d_name);
        if (e->d_name[0] == '.' || n < 4 || strcmp(e->d_name + n - 3, ".st") || !strcmp(e->d_name, skip)) continue;
        char *file = join(path, e->d_name, "");
        add_string_to(&found, file);
        free(file);
    }
    closedir(d);
    if (found.n) qsort(found.items, found.n, sizeof *found.items, by_name);
    for (size_t i = 0; i < found.n; i++) add_once(l, found.items[i]);
    free_strings(&found);
}

/* Without the ../ in it, and from here if it is below here */
static char *tidy(const char *path)
{
    char real[PATH_MAX], here[PATH_MAX];
    if (!realpath(path, real)) return check_alloc(strdup(path));
    size_t n = getcwd(here, sizeof here) ? strlen(here) : 0;
    bool below = n > 1 && !strncmp(real, here, n) && real[n] == '/';
    return check_alloc(strdup(below ? real + n + 1 : real));
}

/* ---- The text files -------------------------------------------------------- */

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n && strchr(" \t\r", s[n - 1])) s[--n] = 0;
    return s;
}

static char *read_text(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char *data = NULL;
    size_t n = 0, got;
    do {
        data = check_alloc(realloc(data, n + 4097));
        n += got = fread(data + n, 1, 4096, f);
    } while (got > 0);
    bool bad = ferror(f);
    fclose(f);
    data[n] = 0;
    if (bad) { free(data); return NULL; }
    return data;
}

typedef struct { Setting *items; size_t n; } Settings;
static void free_settings(Settings *s)
{
    for (size_t i = 0; i < s->n; i++) { free(s->items[i].name); free(s->items[i].value); }
    free(s->items);
    *s = (Settings){0};
}
/* Its own list, because a name may be there only once in a file */
static bool parse(Device *d, const char *path, Settings *s)
{
    char *text = read_text(path);
    if (!text) { snprintf(d->error, sizeof d->error, "%s: %s", path, strerror(errno)); return false; }
    int number = 1;
    const char *why = NULL;
    for (char *line = text, *rest; line && !why; line = rest, number++) {
        rest = strchr(line, '\n');
        if (rest) *rest++ = 0;
        for (char *c = line; *c; c++) if (*c == '#' && (c == line || c[-1] == ' ' || c[-1] == '\t')) { *c = 0; break; }
        if (!*trim(line)) continue;
        char *value = strchr(line, '=');
        if (!value) { why = "expected name = value"; break; }
        *value++ = 0;
        char *name = trim(line);
        size_t length = strlen(name);
        if (!length || length > BOARD_NAME_MAX || strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != length || (*name >= '0' && *name <= '9'))
            why = "a name is up to 31 letters and digits, and begins with a letter";
        for (size_t i = 0; i < s->n; i++) if (!strcmp(s->items[i].name, name)) why = "this name is there already";
        if (why) break;
        s->items = check_alloc(realloc(s->items, (s->n + 1) * sizeof *s->items));
        s->items[s->n++] = (Setting){check_alloc(strdup(name)), check_alloc(strdup(trim(value)))};
    }
    free(text);
    if (why) snprintf(d->error, sizeof d->error, "%s: line %d: %s", path, number, why);
    return !why;
}
static const char *value_of(const Settings *s, const char *name)
{
    for (size_t i = 0; i < s->n; i++) if (!strcmp(s->items[i].name, name)) return s->items[i].value;
    return NULL;
}

static bool for_tools(const char *name) { return !strcmp(name, "board") || !strcmp(name, "chip") || !strcmp(name, "path") || !strcmp(name, "uses"); }

static void merge(Device *d, const Settings *s)
{
    for (size_t i = 0; i < s->n; i++) {
        const Setting *new = &s->items[i];
        if (!strcmp(new->name, "chip")) {
            free(d->chip);
            d->chip = *new->value ? check_alloc(strdup(new->value)) : NULL;
        }
        if (for_tools(new->name)) continue;
        for (size_t k = 0; k < d->nsettings; k++) {
            if (strcmp(d->settings[k].name, new->name)) continue;
            free(d->settings[k].name);
            free(d->settings[k].value);
            memmove(d->settings + k, d->settings + k + 1, (--d->nsettings - k) * sizeof *d->settings);
        }
        d->settings = check_alloc(realloc(d->settings, (d->nsettings + 1) * sizeof *d->settings));
        d->settings[d->nsettings++] = (Setting){check_alloc(strdup(new->name)), check_alloc(strdup(new->value))};
    }
}

/* A copy of the words in s, for strtok */
#define EACH_WORD(word, s) (char *all_ = check_alloc(strdup(s)), *at_ = NULL, *word = strtok_r(all_, " \t", &at_); word || (free(all_), 0); word = strtok_r(NULL, " \t", &at_))

static char *existing(char *path)
{
    if (access(path, F_OK) == 0) return path;
    free(path);
    return NULL;
}
/* From the folder of the text file, or else from one of those in `path` */
static char *find(const char *base, const char *path, const char *name, const char *end)
{
    if (name[0] == '/') return existing(join("", name, end));
    char *found = existing(join(base, name, end));
    for EACH_WORD(word, path ? path : "") {
        if (found) continue;
        char *folder = word[0] == '/' ? check_alloc(strdup(word)) : join(base, word, "");
        found = existing(join(folder, name, end));
        free(folder);
    }
    return found;
}
/* The boards that come with MicroSmalltalk */
static char *find_board(const char *name)
{
    char exe[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n < 0) return NULL;
    exe[n] = 0;
    for (int i = 0; i < 2; i++) { char *slash = strrchr(exe, '/'); if (slash) *slash = 0; }
    char *boards = join(exe, "boards", ""), *path = existing(join(boards, name, ".txt"));
    free(boards);
    return path;
}

static bool read_settings(Device *d, const char *path, Settings *s)
{
    if (!parse(d, path, s)) return false;
    const char *slash = strrchr(path, '/'), *board = value_of(s, "board"), *paths = value_of(s, "path");
    char *base = check_alloc(slash ? strndup(path, (size_t)(slash - path) + 1) : strdup(""));
    bool ok = true;
    if (board && *board) {
        char *file = find(base, paths, board, ".txt");
        if (!file) file = find_board(board);
        Settings b = {0};
        if (!file) { snprintf(d->error, sizeof d->error, "%s: there is no board %s", path, board); ok = false; }
        ok = ok && parse(d, file, &b);
        for (size_t i = 0; ok && i < b.n; i++) {
            if (!for_tools(b.items[i].name) || !strcmp(b.items[i].name, "chip")) continue;
            snprintf(d->error, sizeof d->error, "%s: a board cannot have %s", file, b.items[i].name);
            ok = false;
        }
        if (ok) merge(d, &b);
        if (file) add_string_to(&d->texts, file);
        free_settings(&b);
        free(file);
    }
    for EACH_WORD(word, value_of(s, "uses") ? value_of(s, "uses") : "") {
        if (!ok) continue;
        char *found = find(base, paths, word, "");
        if (!found) { snprintf(d->error, sizeof d->error, "%s: there is no %s to use", path, word); ok = false; continue; }
        char *source = tidy(found);
        add_once(&d->sources, source);
        free(source);
        free(found);
    }
    if (ok) merge(d, s);
    free(base);
    return ok;
}

bool device_read_text(Device *d, const char *path)
{
    Settings s = {0};
    add_string_to(&d->texts, path);
    bool ok = read_settings(d, path, &s);
    free_settings(&s);
    return ok;
}

bool device_read(Device *d, const char *folder)
{
    char *path = join(folder, DEVICE_FILE, "");
    Settings s = {0};
    d->folder = tidy(folder);
    add_string_to(&d->sources, d->folder);
    add_string_to(&d->texts, path);
    bool ok = read_settings(d, path, &s);
    const char *name = value_of(&s, "name");
    if (ok && (!name || !*name || strlen(name) > DEVICE_NAME_MAX)) {
        snprintf(d->error, sizeof d->error, "%s: a device needs a name of its own, up to %d characters", path, DEVICE_NAME_MAX);
        ok = false;
    }
    /* Something to show in any case */
    const char *last = strrchr(d->folder, '/');
    d->name = check_alloc(strdup(name && *name ? name : last ? last + 1 : d->folder));
    free_settings(&s);
    free(path);
    return ok;
}

bool device_table(Device *d, uint32_t table[BOARD_MAX / 4], size_t *size)
{
    memset(table, 0, BOARD_MAX);
    BoardHeader *h = (BoardHeader *)table;
    char *text = (char *)(h + 1), *to = text, *end = (char *)table + BOARD_MAX;
    for (size_t i = 0; i < d->nsettings; i++) {
        const Setting *s = &d->settings[i];
        if (!*s->value) continue; /* taken away */
        if ((size_t)(end - to) < strlen(s->name) + strlen(s->value) + 3) { snprintf(d->error, sizeof d->error, "the table is too long"); return false; }
        to += sprintf(to, "%s=%s\n", s->name, s->value);
    }
    size_t n = (size_t)(to - text);
    *h = (BoardHeader){BOARD_MAGIC, (uint32_t)n, hash_bytes((const uint8_t *)text, (uint32_t)n)};
    *size = (sizeof *h + n + 3) & ~(size_t)3;
    return true;
}

void device_free(Device *d)
{
    Settings s = {d->settings, d->nsettings};
    free_settings(&s);
    free_strings(&d->sources);
    free_strings(&d->texts);
    free(d->folder);
    free(d->name);
    free(d->chip);
    *d = (Device){0};
}
