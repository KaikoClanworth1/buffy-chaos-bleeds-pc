/* "Report a problem": the zip (report.h). */
#include "report.h"

#include <share.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

const WCHAR *const report_kinds[REPORT_KINDS] = {
    L"The game crashed (closed by itself)", L"The game froze or hung", L"Graphics look wrong", L"Sound or music",
    L"Controller, keyboard or mouse", L"Mods or texture packs", L"Saves", L"The launcher or installing",
    L"Something else",
};
const WCHAR *const report_happens[REPORT_HAPPENS] = { L"Every time", L"Sometimes", L"It happened once" };

const WCHAR *report_check(const ReportAnswers *a)
{
    const char *p = a->what;
    while (*p == ' ' || *p == '\r' || *p == '\n' || *p == '\t')
        p++;
    return *p ? NULL : L"Please say what happened first.";
}

/* ── a small zip writer (stored entries) ─────────────────────────────────── */

static uint32_t s_crc[256];

static void crc_init(void)
{
    uint32_t i, k, c;
    for (i = 0; i < 256; i++) {
        for (c = i, k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        s_crc[i] = c;
    }
}

static uint32_t crc32_of(const uint8_t *p, size_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--)
        c = s_crc[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

typedef struct {
    char name[260];
    uint32_t crc, size, offset;
} ZEntry;

typedef struct {
    FILE *f;
    ZEntry e[64];
    int n;
    uint16_t time, date;
} Zip;

static void w16(FILE *f, uint32_t v) { fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f); }
static void w32(FILE *f, uint32_t v) { w16(f, v & 0xFFFF); w16(f, v >> 16); }

static int zip_add(Zip *z, const char *name, const uint8_t *data, size_t size)
{
    ZEntry *e;
    size_t nl = strlen(name);
    if (z->n >= 64 || nl >= sizeof z->e[0].name || size > 0x7FFFFFFF)
        return 0;
    e = &z->e[z->n++];
    strcpy_s(e->name, sizeof e->name, name);
    e->crc = crc32_of(data, size);
    e->size = (uint32_t)size;
    e->offset = (uint32_t)ftell(z->f);
    w32(z->f, 0x04034b50); w16(z->f, 10); w16(z->f, 0x0800); w16(z->f, 0);
    w16(z->f, z->time); w16(z->f, z->date); w32(z->f, e->crc); w32(z->f, e->size); w32(z->f, e->size);
    w16(z->f, (uint32_t)nl); w16(z->f, 0);
    fwrite(name, 1, nl, z->f);
    fwrite(data, 1, size, z->f);
    return 1;
}

static void zip_finish(Zip *z)
{
    uint32_t start = (uint32_t)ftell(z->f), i, end;
    for (i = 0; i < (uint32_t)z->n; i++) {
        ZEntry *e = &z->e[i];
        size_t nl = strlen(e->name);
        w32(z->f, 0x02014b50); w16(z->f, 20); w16(z->f, 10); w16(z->f, 0x0800); w16(z->f, 0);
        w16(z->f, z->time); w16(z->f, z->date); w32(z->f, e->crc); w32(z->f, e->size); w32(z->f, e->size);
        w16(z->f, (uint32_t)nl); w16(z->f, 0); w16(z->f, 0); w16(z->f, 0); w16(z->f, 0); w32(z->f, 0);
        w32(z->f, e->offset);
        fwrite(e->name, 1, nl, z->f);
    }
    end = (uint32_t)ftell(z->f);
    w32(z->f, 0x06054b50); w16(z->f, 0); w16(z->f, 0); w16(z->f, (uint32_t)z->n); w16(z->f, (uint32_t)z->n);
    w32(z->f, end - start); w32(z->f, start); w16(z->f, 0);
}

/* ── reading, and what is taken out of every text ────────────────────────── */

/* The file's end (max bytes at most): what happened last. */
static uint8_t *read_file(const WCHAR *path, size_t *size, size_t max)
{
    FILE *f;
    uint8_t *buf;
    long n;
    /* (shared: a game still running -- frozen -- has its log open) */
    f = _wfsopen(path, L"rb", _SH_DENYNO);
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0) {
        fclose(f);
        return NULL;
    }
    if ((size_t)n > max) {
        fseek(f, n - (long)max, SEEK_SET);
        n = (long)max;
    }
    buf = (uint8_t *)malloc((size_t)n + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    *size = fread(buf, 1, (size_t)n, f);
    fclose(f);
    return buf;
}

static int is_digit(uint8_t c) { return c >= '0' && c <= '9'; }
static int is_alnum(uint8_t c) { return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80; }
static uint8_t lower(uint8_t c) { return c >= 'A' && c <= 'Z' ? (uint8_t)(c + 32) : c; }

static int starts_nocase(const uint8_t *p, size_t left, const char *what)
{
    size_t k = strlen(what), i;
    if (k > left)
        return 0;
    for (i = 0; i < k; i++)
        if (lower(p[i]) != (uint8_t)what[i])
            return 0;
    return 1;
}

/* Every IPv4 address becomes x.x.x.x, in place (the text only gets shorter).
 * Loopback stays, and so do lines with "ersion" in them (driver and API
 * versions such as 1.3.1.1). */
static void redact_ips(uint8_t *data, size_t *size)
{
    size_t i = 0, o = 0, n = *size, line = 0;
    int skip_line = -1;                 /* (-1: not looked at yet) */
    while (i < n) {
        if (skip_line < 0) {
            size_t e = line;
            skip_line = 0;
            while (e < n && data[e] != '\n') {
                if (e + 5 < n && !memcmp(data + e, "ersion", 6))
                    skip_line = 1;
                e++;
            }
        }
        if (!skip_line && is_digit(data[i]) && (i == 0 || (!is_digit(data[i - 1]) && data[i - 1] != '.'))) {
            size_t p = i;
            int part, ok = 1;
            unsigned v[4];
            for (part = 0; part < 4 && ok; part++) {
                size_t s = p;
                v[part] = 0;
                while (p < n && is_digit(data[p]) && p - s < 3)
                    v[part] = v[part] * 10 + (data[p++] - '0');
                if (p == s || v[part] > 255)
                    ok = 0;
                else if (part < 3) {
                    if (p < n && data[p] == '.')
                        p++;
                    else
                        ok = 0;
                }
            }
            if (ok && (p >= n || (!is_digit(data[p]) && !(data[p] == '.' && p + 1 < n && is_digit(data[p + 1]))))) {
                if (v[0] != 127) {
                    memcpy(data + o, "x.x.x.x", 7);
                    o += 7;
                } else {
                    memmove(data + o, data + i, p - i);
                    o += p - i;
                }
                i = p;
                continue;
            }
        }
        if (data[i] == '\n') {
            line = i + 1;
            skip_line = -1;
        }
        data[o++] = data[i++];
    }
    *size = o;
}

/* The Windows user name becomes *, in place: the folder after \Users\ (and
 * Wine's /home/), and the signed-in user's name wherever it stands alone. */
static char s_user[128];

static void redact_user(uint8_t *data, size_t *size)
{
    static const char *const k_before[] = { "\\users\\", "/users/", "/home/" };
    size_t i = 0, o = 0, n = *size, ul = strlen(s_user);
    while (i < n) {
        int k, done = 0;
        for (k = 0; k < 3 && !done; k++) {
            if (starts_nocase(data + i, n - i, k_before[k])) {
                size_t pl = strlen(k_before[k]), e = i + pl;
                while (e < n && data[e] != '\\' && data[e] != '/' && data[e] != '\r' && data[e] != '\n' && data[e] != '"')
                    e++;
                if (e > i + pl) {
                    memmove(data + o, data + i, pl);
                    o += pl;
                    data[o++] = '*';
                    i = e;
                    done = 1;
                }
            }
        }
        if (done)
            continue;
        if (ul >= 3 && starts_nocase(data + i, n - i, s_user) && (i == 0 || !is_alnum(data[i - 1]))
            && (i + ul >= n || !is_alnum(data[i + ul]))) {
            data[o++] = '*';
            i += ul;
            continue;
        }
        data[o++] = data[i++];
    }
    *size = o;
}

/* A line said over and over (a fault each frame) pushes out what came before
 * it: after 20 the same in a row the rest go, with a note of how many. A new
 * buffer (free it), or NULL. */
static uint8_t *condense(const uint8_t *data, size_t size, size_t *out_size)
{
    const size_t cap = size * 2 + 96;   /* (a note can be longer than the short line it stands for) */
    uint8_t *out = (uint8_t *)malloc(cap);
    size_t i = 0, o = 0, prev = 0, prev_len = (size_t)-1;
    int run = 0, dropped = 0;
    if (!out)
        return NULL;
    while (i <= size) {
        size_t e = i, len;
        int same;
        while (e < size && data[e] != '\n')
            e++;
        len = e - i;
        same = i < size && len == prev_len && len > 0 && !memcmp(data + i, data + prev, len);
        if (same && ++run > 20) {
            dropped++;
        } else {
            if (dropped) {              /* (shorter than the lines it stands for) */
                o += (size_t)sprintf_s((char *)out + o, cap - o, "(report: the line above %d more times)\n", dropped);
                dropped = 0;
            }
            if (i >= size)
                break;
            if (!same)
                run = 0;
            memcpy(out + o, data + i, len + (e < size ? 1 : 0));
            o += len + (e < size ? 1 : 0);
        }
        prev = i;
        prev_len = len;
        i = e + 1;
    }
    if (dropped)                        /* (the file ended inside a run, with no newline) */
        o += (size_t)sprintf_s((char *)out + o, cap - o, "\n(report: the line above %d more times)\n", dropped);
    *out_size = o;
    return out;
}

/* A text file into the zip: its end, condensed, with addresses and the user
 * name out. */
static int add_text_file(Zip *z, const WCHAR *path, const char *name, size_t max)
{
    size_t size = 0, cs = 0;
    uint8_t *data = read_file(path, &size, max), *c;
    int ok;
    if (!data)
        return 0;
    c = condense(data, size, &cs);
    free(data);
    if (!c)
        return 0;
    redact_ips(c, &cs);
    redact_user(c, &cs);
    ok = zip_add(z, name, c, cs);
    free(c);
    return ok;
}

/* A growing text (the report's own files). */
typedef struct {
    char *p;
    size_t n, cap;
} Text;

static void text_add(Text *t, const char *s, size_t n)
{
    if (t->n + n + 1 > t->cap) {
        size_t cap = (t->cap ? t->cap * 2 : 4096) + n;
        char *p = (char *)realloc(t->p, cap);
        if (!p)
            return;
        t->p = p, t->cap = cap;
    }
    memcpy(t->p + t->n, s, n);
    t->n += n;
    t->p[t->n] = 0;
}

static void text_printf(Text *t, const char *fmt, ...)
{
    char line[1024];
    int n;
    va_list ap;
    va_start(ap, fmt);
    n = vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (n > 0)
        text_add(t, line, (size_t)n < sizeof line ? (size_t)n : sizeof line - 1);
}

static int text_zip(Zip *z, const char *name, Text *t)
{
    size_t n = t->n;
    int ok = 0;
    if (t->p) {
        redact_ips((uint8_t *)t->p, &n);
        redact_user((uint8_t *)t->p, &n);
        ok = zip_add(z, name, (const uint8_t *)t->p, n);
        free(t->p);
    }
    return ok;
}

/* ── the parts ───────────────────────────────────────────────────────────── */

/* mods.txt: the ticked mods and each mod's mod.ini -- never its files. */
static void add_mods(Zip *z, const WCHAR *game_dir)
{
    WCHAR pat[MAX_PATH], path[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    Text t = {0};
    size_t size = 0;
    uint8_t *d;
    swprintf_s(path, MAX_PATH, L"%s\\mods\\.launcher\\enabled.txt", game_dir);
    text_printf(&t, "Ticked mods, in order (mods\\.launcher\\enabled.txt):\r\n");
    if ((d = read_file(path, &size, 64u << 10)) != NULL) {
        text_add(&t, (const char *)d, size);
        free(d);
    } else {
        text_printf(&t, "(none)\r\n");
    }
    swprintf_s(pat, MAX_PATH, L"%s\\mods\\*", game_dir);
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.')
                continue;
            if (_snwprintf_s(path, MAX_PATH, _TRUNCATE, L"%s\\mods\\%s\\mod.ini", game_dir, fd.cFileName) < 0)
                continue;                   /* (a path too long to be one) */
            if (!(d = read_file(path, &size, 16u << 10)))
                continue;
            text_printf(&t, "\r\n==== mods\\%ls\\mod.ini (%u bytes)\r\n", fd.cFileName, (unsigned)size);
            text_add(&t, (const char *)d, size);
            text_add(&t, "\r\n", 2);
            free(d);
        } while (FindNextFileW(h, &fd) && t.n < (256u << 10));
        FindClose(h);
    }
    text_zip(z, "mods.txt", &t);
}

/* saves_check.txt: how many saves and how big -- what "my save is gone" needs,
 * without a save or its name (a name is the player's own words). */
static void add_saves_check(Zip *z, const WCHAR *game_dir)
{
    WCHAR pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    Text t = {0};
    int n = 0;
    text_printf(&t, "Saves in SaveData (sizes only; no save and no save name is in this report):\r\n");
    swprintf_s(pat, MAX_PATH, L"%s\\SaveData\\*.sav", game_dir);
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            SYSTEMTIME st;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                continue;
            FileTimeToSystemTime(&fd.ftLastWriteTime, &st);
            text_printf(&t, "save %d: %llu bytes, written %04u-%02u-%02u %02u:%02u UTC\r\n", ++n,
                        (unsigned long long)fd.nFileSizeHigh << 32 | fd.nFileSizeLow, st.wYear, st.wMonth, st.wDay,
                        st.wHour, st.wMinute);
        } while (FindNextFileW(h, &fd) && n < 200);
        FindClose(h);
    }
    if (!n)
        text_printf(&t, "(none)\r\n");
    swprintf_s(pat, MAX_PATH, L"%s\\UDATA", game_dir);
    if (GetFileAttributesW(pat) != INVALID_FILE_ATTRIBUTES)
        text_printf(&t, "There is a UDATA folder too (saves in the Xbox layout, from before 0.4).\r\n");
    text_zip(z, "saves_check.txt", &t);
}

/* The captures of the last day (bug_reports\<date>_<time>), newest first. */
typedef struct {
    WCHAR name[64];
} Capture;

static int capture_newer(const void *a, const void *b)
{
    return wcscmp(((const Capture *)b)->name, ((const Capture *)a)->name);
}

static int captures_find(const WCHAR *game_dir, Capture *out, int max)
{
    WCHAR pat[MAX_PATH];
    WIN32_FIND_DATAW fd;
    HANDLE h;
    Capture all[256];
    SYSTEMTIME lt;
    FILETIME now;
    ULARGE_INTEGER a, b;
    int n = 0, i;
    GetLocalTime(&lt);                  /* (local, as the folders' names) */
    SystemTimeToFileTime(&lt, &now);
    a.LowPart = now.dwLowDateTime, a.HighPart = now.dwHighDateTime;
    swprintf_s(pat, MAX_PATH, L"%s\\bug_reports\\*", game_dir);
    h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.' || wcslen(fd.cFileName) >= 64)
            continue;
        {
            /* when it was made: its name (a copied folder's own times are the copy's) */
            SYSTEMTIME ct;
            FILETIME cf;
            int y, mo, d, hh, mi, ss;
            if (swscanf_s(fd.cFileName, L"%4d-%2d-%2d_%2d-%2d-%2d", &y, &mo, &d, &hh, &mi, &ss) != 6)
                continue;
            memset(&ct, 0, sizeof ct);
            ct.wYear = (WORD)y, ct.wMonth = (WORD)mo, ct.wDay = (WORD)d;
            ct.wHour = (WORD)hh, ct.wMinute = (WORD)mi, ct.wSecond = (WORD)ss;
            if (!SystemTimeToFileTime(&ct, &cf))
                continue;
            b.LowPart = cf.dwLowDateTime, b.HighPart = cf.dwHighDateTime;
        }
        if (a.QuadPart > b.QuadPart && a.QuadPart - b.QuadPart > 864000000000ull)   /* (a day, in 100 ns) */
            continue;
        if (n < 256)
            wcscpy_s(all[n++].name, 64, fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    qsort(all, (size_t)n, sizeof all[0], capture_newer);
    for (i = 0; i < n && i < max; i++)
        out[i] = all[i];
    return i;
}

int report_pictures(const WCHAR *game_dir, WCHAR out[REPORT_PICTURES][MAX_PATH])
{
    static const WCHAR *const k_pics[] = { L"screen.png", L"screen_p2.png" };
    Capture c[3];
    int caps = captures_find(game_dir, c, 3), i, k, n = 0;
    for (k = 0; k < 2; k++)             /* (each capture's main picture before any of player 2's) */
        for (i = 0; i < caps && n < REPORT_PICTURES; i++) {
            swprintf_s(out[n], MAX_PATH, L"%s\\bug_reports\\%s\\%s", game_dir, c[i].name, k_pics[k]);
            if (GetFileAttributesW(out[n]) != INVALID_FILE_ATTRIBUTES)
                n++;
        }
    return n;
}

int report_recent_captures(const WCHAR *game_dir)
{
    Capture c[3];
    return captures_find(game_dir, c, 3);
}

static void add_captures(Zip *z, const WCHAR *game_dir, int pictures, ReportMade *made)
{
    static const WCHAR *const k_pics[] = { L"screen.png", L"screen_p2.png" };
    Capture c[3];
    int n = captures_find(game_dir, c, 3), i, k;
    for (i = 0; i < n; i++) {
        WCHAR path[MAX_PATH];
        char name[200];
        swprintf_s(path, MAX_PATH, L"%s\\bug_reports\\%s\\report.txt", game_dir, c[i].name);
        snprintf(name, sizeof name, "captures/%ls/report.txt", c[i].name);
        if (!add_text_file(z, path, name, 512u << 10))
            continue;
        made->captures++;
        swprintf_s(path, MAX_PATH, L"%s\\bug_reports\\%s\\log.txt", game_dir, c[i].name);
        snprintf(name, sizeof name, "captures/%ls/log.txt", c[i].name);
        add_text_file(z, path, name, 512u << 10);
        for (k = 0; k < 2 && pictures; k++) {
            size_t size = 0;
            uint8_t *d;
            swprintf_s(path, MAX_PATH, L"%s\\bug_reports\\%s\\%s", game_dir, c[i].name, k_pics[k]);
            /* (whole or not at all: the end of a picture is no picture) */
            if (!(d = read_file(path, &size, 24u << 20)))
                continue;
            if (size < (24u << 20)) {
                snprintf(name, sizeof name, "captures/%ls/%ls", c[i].name, k_pics[k]);
                made->pictures += zip_add(z, name, d, size);
            }
            free(d);
        }
    }
}

/* ── the line a crash or freeze is known by ──────────────────────────────── */

/* The last of these in a log: where the line begins, or NULL. */
static const char *last_line_with(const char *d, size_t n, const char *what)
{
    size_t k = strlen(what), i, hit = (size_t)-1;
    for (i = 0; i + k <= n; i++)
        if (d[i] == what[0] && !memcmp(d + i, what, k))
            hit = i;
    if (hit == (size_t)-1)
        return NULL;
    while (hit && d[hit - 1] != '\n')
        hit--;
    return d + hit;
}

int report_signature(const WCHAR *game_dir, const char *kind, char *out, int outn)
{
    static const WCHAR *const k_files[] = { L"buffy_log.txt", L"buffy_log_previous.txt" };
    int crash = strstr(kind, "crash") != NULL, hang = strstr(kind, "froze") != NULL, i;
    if (!crash && !hang)
        return 0;
    for (i = 0; i < 2; i++) {           /* (the run before: the player may have started the game again) */
        WCHAR path[MAX_PATH];
        size_t n = 0, k, o;
        char *d, where[160] = "", tag[160];
        const char *line, *p, *end;
        swprintf_s(path, MAX_PATH, L"%s\\%s", game_dir, k_files[i]);
        if (!(d = (char *)read_file(path, &n, 4u << 20)))
            continue;
        line = last_line_with(d, n, crash ? "[CRASH]" : "game thread stalled");
        if (!line) {
            free(d);
            continue;
        }
        /* where: the function ("  in name+0x12") or the first address on the
         * game's own stack ("    [esp+0   ] 0x00123456") after it */
        end = d + n - line > 8000 ? line + 8000 : d + n;
        for (p = line; p < end && !where[0]; ) {
            const char *e = p, *w = NULL;
            while (e < end && *e != '\n')
                e++;
            if (e - p > 5 && !memcmp(p, "  in ", 5))
                w = p + 5;
            else if (e - p > 14 && !memcmp(p, "    [esp+", 9) && (w = memchr(p, ']', (size_t)(e - p))) != NULL)
                w += 2;
            if (!w && e - p > 18 && !memcmp(p, "  host stack ", 13)) {
                /* a freeze: the first function of the game's own on the stack */
                for (w = p + 13; w + 4 < e && memcmp(w, "sub_", 4); w++)
                    ;
                if (w + 4 >= e)
                    w = NULL;
            }
            if (w && w < e) {
                for (k = 0; w + k < e && w[k] != '+' && w[k] != '\r' && w[k] != ' ' && k < sizeof where - 1; k++)
                    where[k] = w[k];
                where[k] = 0;
            }
            p = e + 1;
        }
        free(d);
        /* (the server counts reports as the same with the numbers taken out,
         * and here the place is a number: said in letters too) */
        for (k = o = 0; where[k] && o < sizeof tag - 1; k++)
            tag[o++] = is_digit((uint8_t)where[k]) ? (char)('g' + where[k] - '0') : where[k];
        tag[o] = 0;
        if (!where[0])
            return 0;                   /* (nowhere known: not the same as every other one) */
        snprintf(out, (size_t)outn, "%s %s (%s)", crash ? "Crash: access violation in" : "Freeze: game thread stalled in",
                 where, tag);
        return 1;
    }
    return 0;
}

int report_make(const WCHAR *game_dir, const WCHAR *version, const char *platform, const ReportAnswers *a,
                WCHAR *out, int outn, ReportMade *made)
{
    static const struct { const WCHAR *file; const char *name; size_t max; int is_log; } k_logs[] = {
        { L"buffy_log.txt", "logs/buffy_log.txt", 4u << 20, 1 },
        { L"buffy_log_previous.txt", "logs/buffy_log_previous.txt", 3u << 20, 1 },
        { L"buffy_log_previous2.txt", "logs/buffy_log_previous2.txt", 1u << 20, 1 },
        { L"buffy_out.txt", "logs/buffy_out.txt", 1u << 20, 0 },
        { L"xbox_kernel.log", "logs/xbox_kernel.log", 1u << 20, 0 },
    };
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW *);
    WCHAR dir[MAX_PATH], path[MAX_PATH];
    SYSTEMTIME st;
    OSVERSIONINFOW os = { sizeof os };
    RtlGetVersionFn rtl = (RtlGetVersionFn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    Zip z;
    Text t = {0};
    DWORD ul = sizeof s_user;
    int i;

    memset(made, 0, sizeof *made);
    crc_init();
    if (!GetUserNameA(s_user, &ul))
        s_user[0] = 0;
    for (i = 0; s_user[i]; i++)         /* (starts_nocase wants it in lower case) */
        s_user[i] = (char)lower((uint8_t)s_user[i]);
    swprintf_s(dir, MAX_PATH, L"%s\\Reports", game_dir);
    CreateDirectoryW(dir, NULL);
    GetLocalTime(&st);
    swprintf_s(out, outn, L"%s\\Buffy-report-%04d%02d%02d-%02d%02d%02d.zip", dir, st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond);
    memset(&z, 0, sizeof z);
    z.time = (uint16_t)((st.wHour << 11) | (st.wMinute << 5) | (st.wSecond / 2));
    z.date = (uint16_t)(((st.wYear - 1980) << 9) | (st.wMonth << 5) | st.wDay);
    if (_wfopen_s(&z.f, out, L"wb") || !z.f)
        return 0;

    /* (the player's words first: what a reader looks for) */
    if (rtl)                            /* (GetVersionEx says 6.2 without a manifest) */
        rtl(&os);
    text_printf(&t, "Buffy the Vampire Slayer: Chaos Bleeds -- problem report\r\n\r\n");
    text_printf(&t, "What kind of problem: %s\r\nDoes it happen again: %s\r\n\r\nWhat happened:\r\n", a->kind, a->happens);
    text_add(&t, a->what, strlen(a->what));
    text_printf(&t, "\r\n\r\nJust before:\r\n");
    text_add(&t, a->before[0] ? a->before : "(not said)", a->before[0] ? strlen(a->before) : 10);
    text_printf(&t, "\r\n\r\nlauncher version: %ls\r\nsystem: %s, Windows %lu.%lu.%lu\r\nmade: %04d-%02d-%02d %02d:%02d:%02d\r\n",
                version, platform, os.dwMajorVersion, os.dwMinorVersion, os.dwBuildNumber, st.wYear, st.wMonth,
                st.wDay, st.wHour, st.wMinute, st.wSecond);
    text_printf(&t, "contents: the game's logs of this run and the two before (logs/), settings.txt "
                    "(buffy_settings.ini), mods.txt (the ticked mods and each mod's mod.ini, not its files), "
                    "saves_check.txt (how many saves and their sizes -- no save, no save name), captures/ (what "
                    "F4 or the left stick saved in the last day%s). IP addresses are x.x.x.x and the Windows "
                    "user name is *.\r\n", a->pictures ? ", with the screenshots" : ", without the screenshots");
    text_zip(&z, "report.txt", &t);

    for (i = 0; i < (int)(sizeof k_logs / sizeof k_logs[0]); i++) {
        swprintf_s(path, MAX_PATH, L"%s\\%s", game_dir, k_logs[i].file);
        if (add_text_file(&z, path, k_logs[i].name, k_logs[i].max))
            made->logs += k_logs[i].is_log;
    }
    swprintf_s(path, MAX_PATH, L"%s\\buffy_settings.ini", game_dir);
    add_text_file(&z, path, "settings.txt", 256u << 10);
    add_mods(&z, game_dir);
    add_saves_check(&z, game_dir);
    add_captures(&z, game_dir, a->pictures, made);
    zip_finish(&z);
    made->bytes = (unsigned long long)ftell(z.f);
    fclose(z.f);
    return 1;
}
