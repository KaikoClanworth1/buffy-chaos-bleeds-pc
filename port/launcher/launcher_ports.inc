/* ── Kaiko's Ports: reports and suggestions sent to the port's maker ───────
 *
 * Included by buffy_launcher.c after launcher_update.inc (its JSON reading).
 * The server takes a problem report (text, one zip, pictures) or a suggestion
 * from this port, and answers with a receipt: an id and a secret. The receipts
 * are kept in <game folder>\Reports\sent.ini; with one the launcher can ask
 * for the report's state, show the maker's question or note, and answer it.
 * Nothing goes out before the player presses a Send button.
 *
 * (tests) BUFFY_REPORT_SERVER=http://127.0.0.1:<port>/<base> sends there
 * instead; any other address in it is ignored. The command-line runs
 * (launcher_report.inc) refuse to run without it.
 */

#define PORTS_SERVER  L"https://sho-ti.me/svr"
#define PORTS_ID      L"buffy-chaos-bleeds"
#define PORTS_ZIP_MAX   (15u << 20)
#define PORTS_IMAGE_MAX (5u << 20)

static int ports_is_test(void)
{
    WCHAR v[300];
    DWORD n = GetEnvironmentVariableW(L"BUFFY_REPORT_SERVER", v, 300);
    return n > 0 && n < 300 && !wcsncmp(v, L"http://127.0.0.1:", 17);
}

static void ports_url(WCHAR *out, int n, const WCHAR *route)
{
    WCHAR base[300] = PORTS_SERVER;
    if (ports_is_test())
        GetEnvironmentVariableW(L"BUFFY_REPORT_SERVER", base, 300);
    swprintf_s(out, n, L"%s/api/reports%s?port=" PORTS_ID, base, route);
}

/* ── a growing buffer: the request's body ──────────────────────────────── */

typedef struct {
    char *p;
    size_t n, cap;
    int bad;                            /* out of memory */
} PBuf;

static void pb_add(PBuf *b, const void *d, size_t n)
{
    if (b->bad)
        return;
    if (b->n + n + 1 > b->cap) {
        size_t cap = (b->n + n + 1) * 3 / 2 + 256;
        char *p = (char *)realloc(b->p, cap);
        if (!p) {
            b->bad = 1;
            return;
        }
        b->p = p;
        b->cap = cap;
    }
    memcpy(b->p + b->n, d, n);
    b->n += n;
    b->p[b->n] = 0;
}

static void pb_str(PBuf *b, const char *s) { pb_add(b, s, strlen(s)); }

/* "key": "value", with the comma before it when it is not the first. */
static void pb_json(PBuf *b, const char *key, const char *value)
{
    const unsigned char *p;
    if (b->n && b->p[b->n - 1] != '{')
        pb_str(b, ", ");
    pb_str(b, "\"");
    pb_str(b, key);
    pb_str(b, "\": \"");
    for (p = (const unsigned char *)value; *p; p++) {
        char t[8];
        if (*p == '"' || *p == '\\') {
            t[0] = '\\';
            t[1] = (char)*p;
            pb_add(b, t, 2);
        } else if (*p == '\r') {
            continue;                   /* (Windows' line ends: \n alone) */
        } else if (*p < 32) {
            sprintf_s(t, 8, "\\u%04x", *p);
            pb_str(b, t);
        } else {
            pb_add(b, p, 1);
        }
    }
    pb_str(b, "\"");
}

static void pb_part(PBuf *b, const char *edge, const char *name, const void *d, size_t n)
{
    char h[256];
    sprintf_s(h, sizeof h, "--%s\r\nContent-Disposition: form-data; name=\"%s\"; filename=\"%s\"\r\n\r\n", edge, name, name);
    pb_str(b, h);
    pb_add(b, d, n);
    pb_str(b, "\r\n");
}

static void pb_end(PBuf *b, const char *edge)
{
    pb_str(b, "--");
    pb_str(b, edge);
    pb_str(b, "--\r\n");
}

static void ports_edge(char out[48])    /* (random: it must not be in the data) */
{
    GUID g;
    if (FAILED(CoCreateGuid(&g)))
        memset(&g, 0x5A, sizeof g);
    sprintf_s(out, 48, "----buffy%08lx%04x%04x%02x%02x%02x%02x%02x%02x", g.Data1, g.Data2, g.Data3, g.Data4[2],
              g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
}

/* ── one POST ──────────────────────────────────────────────────────────── */

/* The answer's status (0: none) and its body (malloc'd, or NULL). */
static int ports_post(const WCHAR *url, const char *type, const void *body, size_t size, char **answer)
{
    URL_COMPONENTSW uc;
    WCHAR host[256], path[1024], ua[64], head[160];
    HINTERNET ses = NULL, con = NULL, req = NULL;
    DWORD status = 0, sl = sizeof status, got = 0;
    PBuf a = {0};
    char chunk[4096];
    *answer = NULL;
    memset(&uc, 0, sizeof uc);
    uc.dwStructSize = sizeof uc;
    uc.lpszHostName = host;
    uc.dwHostNameLength = _countof(host);
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = _countof(path);
    if (!WinHttpCrackUrl(url, 0, 0, &uc))
        return 0;
    swprintf_s(ua, 64, L"BuffyLauncher/%s", PORT_VERSION);
    swprintf_s(head, 160, L"Content-Type: %hs\r\n", type);
    ses = WinHttpOpen(ua, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (ses) {
        WinHttpSetTimeouts(ses, 10000, 15000, 120000, 120000);
        con = WinHttpConnect(ses, host, uc.nPort, 0);
    }
    if (con)
        req = WinHttpOpenRequest(con, L"POST", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                 uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (req && WinHttpSendRequest(req, head, (DWORD)-1L, (void *)body, (DWORD)size, (DWORD)size, 0)
            && WinHttpReceiveResponse(req, NULL)
            && WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                   WINHTTP_HEADER_NAME_BY_INDEX, &status, &sl, WINHTTP_NO_HEADER_INDEX)) {
        while (WinHttpReadData(req, chunk, sizeof chunk, &got) && got && a.n < (4u << 20))
            pb_add(&a, chunk, got);
        *answer = a.p;
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    if (ses) WinHttpCloseHandle(ses);
    return (int)status;
}

/* Is it {"ok": true, ...}? If not, why: the server's own words, or ours when
 * something in front of the server (or nothing) answered. */
static int ports_ok(int status, const char *answer, WCHAR *why, int n)
{
    const char *ok = answer ? js_get(answer, "ok") : NULL;
    why[0] = 0;
    if (status == 200 && ok && !strncmp(ok, "true", 4))
        return 1;
    if (ok)
        js_str(js_get(answer, "error"), why, n);
    if (why[0])
        return 0;
    if (!status)
        wcscpy_s(why, n, L"No connection to the report server. Check your internet and try again.");
    else if (status == 413)
        wcscpy_s(why, n, L"The report is too large for the server.");
    else
        swprintf_s(why, n, L"The report server had a problem (%d). Please try again later.", status);
    return 0;
}

/* ── receipts: Reports\sent.ini, a section for each report's id ────────── */

static void receipts_path(WCHAR *out)
{
    WCHAR dir[MAX_PATH];
    join(dir, s_game_dir, L"Reports");
    CreateDirectoryW(dir, NULL);
    join(out, dir, L"sent.ini");
}

static int receipt_add(const char *answer, const WCHAR *kind, const WCHAR *problem)
{
    WCHAR ini[MAX_PATH], id[80], secret[200], when[32];
    SYSTEMTIME t;
    HANDLE h;
    js_str(js_get(answer, "id"), id, 80);
    js_str(js_get(answer, "secret"), secret, 200);
    if (!id[0] || !secret[0])
        return 0;
    receipts_path(ini);
    /* (a new file begins with UTF-16's mark: without it an idea's title would
     * lose its accents) */
    h = CreateFileW(ini, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD w;
        WriteFile(h, "\xFF\xFE", 2, &w, NULL);
        CloseHandle(h);
    }
    GetLocalTime(&t);
    swprintf_s(when, 32, L"%04u-%02u-%02u %02u:%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    WritePrivateProfileStringW(id, L"kind", kind, ini);
    WritePrivateProfileStringW(id, L"problem", problem, ini);
    WritePrivateProfileStringW(id, L"sent", when, ini);
    return WritePrivateProfileStringW(id, L"secret", secret, ini) != 0;
}

typedef struct {
    char id[80], secret[200];
    int  suggestion, editable;
    WCHAR problem[220], sent[32];
    WCHAR state[24], question[1100], note[1100], version[40], date[16];
} Receipt;

enum { RECEIPTS_MAX = 100 };            /* (what one status call takes) */

static int receipt_newer(const void *a, const void *b)
{
    return wcscmp(((const Receipt *)b)->sent, ((const Receipt *)a)->sent);
}

/* The newest receipts, newest first (malloc'd). */
static Receipt *receipts_load(int *count)
{
    static WCHAR names[65536];
    WCHAR ini[MAX_PATH], t[200], *s;
    Receipt *r = NULL;
    int n = 0, cap = 0;
    *count = 0;
    receipts_path(ini);
    if (!GetPrivateProfileSectionNamesW(names, 65536, ini))
        return NULL;
    for (s = names; *s; s += wcslen(s) + 1) {
        if (wcslen(s) >= 80)
            continue;
        if (n == cap) {
            Receipt *g = (Receipt *)realloc(r, (size_t)(cap = cap ? cap * 2 : 16) * sizeof *r);
            if (!g)
                break;
            r = g;
        }
        memset(&r[n], 0, sizeof r[n]);
        WideCharToMultiByte(CP_UTF8, 0, s, -1, r[n].id, sizeof r[n].id, NULL, NULL);
        GetPrivateProfileStringW(s, L"secret", L"", t, 200, ini);
        WideCharToMultiByte(CP_UTF8, 0, t, -1, r[n].secret, sizeof r[n].secret, NULL, NULL);
        GetPrivateProfileStringW(s, L"kind", L"", t, 200, ini);
        r[n].suggestion = !wcscmp(t, L"suggestion");
        GetPrivateProfileStringW(s, L"problem", L"", r[n].problem, 220, ini);
        GetPrivateProfileStringW(s, L"sent", L"", r[n].sent, 32, ini);
        if (r[n].secret[0])
            n++;
    }
    if (n)
        qsort(r, (size_t)n, sizeof *r, receipt_newer);
    *count = n > RECEIPTS_MAX ? RECEIPTS_MAX : n;
    return r;
}

/* Their states, into r. 1 ok, else why. */
static int receipts_ask(Receipt *r, int n, WCHAR *why, int whyn)
{
    PBuf b = {0};
    WCHAR url[400], id[80];
    char *answer = NULL, aid[80];
    const char *list, *e;
    int i, k, ok, status;
    pb_str(&b, "{\"reports\": [");
    for (i = 0; i < n; i++) {
        pb_str(&b, i ? ", {" : "{");
        pb_json(&b, "id", r[i].id);
        pb_json(&b, "secret", r[i].secret);
        pb_str(&b, "}");
    }
    pb_str(&b, "]}");
    ports_url(url, 400, L"/status");
    status = b.bad ? 0 : ports_post(url, "application/json", b.p, b.n, &answer);
    ok = ports_ok(status, answer, why, whyn);
    if (ok) {
        list = js_get(answer, "reports");
        for (k = 0; (e = js_at(list, k)) != NULL; k++) {
            js_str(js_get(e, "id"), id, 80);
            WideCharToMultiByte(CP_UTF8, 0, id, -1, aid, sizeof aid, NULL, NULL);
            for (i = 0; i < n; i++)
                if (!strcmp(r[i].id, aid)) {
                    const char *ed = js_get(e, "editable");
                    js_str(js_get(e, "state"), r[i].state, 24);
                    js_str(js_get(e, "question"), r[i].question, 1100);
                    js_str(js_get(e, "note"), r[i].note, 1100);
                    js_str(js_get(e, "version"), r[i].version, 40);
                    js_str(js_get(e, "date"), r[i].date, 16);
                    r[i].editable = ed && !strncmp(ed, "true", 4);
                }
        }
    }
    free(answer);
    free(b.p);
    return ok;
}

static int receipt_can_answer(const Receipt *r)
{
    return !wcscmp(r->state, L"needs_info") || !wcscmp(r->state, L"replied");
}

/* What the state means, for the player. (A state this build does not know is
 * treated as received.) */
static void receipt_says(const Receipt *r, int brief, WCHAR *out, int n)
{
    const WCHAR *s = r->state, *w = NULL;
    if (!s[0])
        w = L"Sent";
    else if (!wcscmp(s, L"looking"))
        w = brief ? L"Being looked at" : L"We're looking at it.";
    else if (!wcscmp(s, L"needs_info"))
        w = brief ? L"Question for you" : L"We need more information:";
    else if (!wcscmp(s, L"replied"))
        w = brief ? L"Your answer was sent" : L"Your answer was sent. The question was:";
    else if (!wcscmp(s, L"planned"))
        w = brief ? L"Planned" : L"Planned.";
    else if (!wcscmp(s, L"not_planned"))
        w = brief ? L"Not planned" : L"Not planned.";
    else if (!wcscmp(s, L"done") || !wcscmp(s, L"duplicate"))
        w = brief ? L"Closed" : L"Closed.";
    else if (!wcscmp(s, L"unknown"))
        w = brief ? L"Deleted" : L"This report is no longer on the server.";
    if (!wcscmp(s, L"fixed")) {
        const WCHAR *d = r->suggestion ? L"Done" : L"Fixed";
        if (r->version[0])
            swprintf_s(out, n, L"%s in %s%s", d, r->version, brief ? L"" : L".");
        else
            swprintf_s(out, n, L"%s%s", d, brief ? L"" : L".");
    } else {
        wcscpy_s(out, n, w ? w : brief ? L"Received" : L"We have it.");
    }
    if (!brief && (r->question[0] || r->note[0])) {
        wcscat_s(out, n, L"\r\n\r\n");
        wcscat_s(out, n, receipt_can_answer(r) ? r->question : r->note);
    }
}

/* ── pictures: as they are, or as a JPEG when over the server's 5 MB ───── */

static void *file_whole(const WCHAR *path, size_t *size)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER sz;
    void *d = NULL;
    DWORD got;
    if (h == INVALID_HANDLE_VALUE)
        return NULL;
    if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < (256ll << 20) && (d = malloc((size_t)sz.QuadPart)) != NULL) {
        if (!ReadFile(h, d, (DWORD)sz.QuadPart, &got, NULL) || got != (DWORD)sz.QuadPart) {
            free(d);
            d = NULL;
        }
        *size = got;
    }
    CloseHandle(h);
    return d;
}

static void *picture_as_jpeg(const WCHAR *path, size_t *size)
{
    IWICImagingFactory *f = NULL;
    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *src = NULL;
    IWICBitmapSource *rgb = NULL;
    IWICBitmapEncoder *enc = NULL;
    IWICBitmapFrameEncode *fr = NULL;
    IStream *st = NULL;
    WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
    UINT w, h;
    void *out = NULL;
    if (SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&f))
        && SUCCEEDED(IWICImagingFactory_CreateDecoderFromFilename(f, path, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))
        && SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &src))
        && SUCCEEDED(WICConvertBitmapSource(&GUID_WICPixelFormat24bppBGR, (IWICBitmapSource *)src, &rgb))
        && SUCCEEDED(IWICBitmapSource_GetSize(rgb, &w, &h))
        && SUCCEEDED(CreateStreamOnHGlobal(NULL, TRUE, &st))
        && SUCCEEDED(IWICImagingFactory_CreateEncoder(f, &GUID_ContainerFormatJpeg, NULL, &enc))
        && SUCCEEDED(IWICBitmapEncoder_Initialize(enc, st, WICBitmapEncoderNoCache))
        && SUCCEEDED(IWICBitmapEncoder_CreateNewFrame(enc, &fr, NULL))
        && SUCCEEDED(IWICBitmapFrameEncode_Initialize(fr, NULL))
        && SUCCEEDED(IWICBitmapFrameEncode_SetSize(fr, w, h))
        && SUCCEEDED(IWICBitmapFrameEncode_SetPixelFormat(fr, &pf))
        && SUCCEEDED(IWICBitmapFrameEncode_WriteSource(fr, rgb, NULL))
        && SUCCEEDED(IWICBitmapFrameEncode_Commit(fr)) && SUCCEEDED(IWICBitmapEncoder_Commit(enc))) {
        STATSTG stat;
        HGLOBAL g;
        if (SUCCEEDED(IStream_Stat(st, &stat, STATFLAG_NONAME)) && SUCCEEDED(GetHGlobalFromStream(st, &g))) {
            void *p = GlobalLock(g);
            *size = (size_t)stat.cbSize.QuadPart;
            if (p && (out = malloc(*size + 1)) != NULL)
                memcpy(out, p, *size);
            GlobalUnlock(g);
        }
    }
    if (fr) IWICBitmapFrameEncode_Release(fr);
    if (enc) IWICBitmapEncoder_Release(enc);
    if (st) IStream_Release(st);
    if (rgb) IWICBitmapSource_Release(rgb);
    if (src) IWICBitmapFrameDecode_Release(src);
    if (dec) IWICBitmapDecoder_Release(dec);
    if (f) IWICImagingFactory_Release(f);
    return out;
}

/* ── sending ───────────────────────────────────────────────────────────── */

typedef struct {
    ReportAnswers a;                    /* (a suggestion: kind is its title, what the idea) */
    char contact[200];
    int suggestion;
    /* what came of it */
    int ok, pictures;
    int seen_before;
    WCHAR id[80], why[400];
    WCHAR zip[MAX_PATH];                /* the copy kept in Reports */
} SendJob;

static const char *report_platform(void);

/* The report (or the idea), start to finish; on a worker thread. */
static void send_run(SendJob *j)
{
    PBuf json = {0}, body = {0};
    char edge[48], type[96], text[320], *answer = NULL;
    WCHAR url[400], problem[220];
    OSVERSIONINFOW os = { sizeof os };
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW *);
    RtlGetVersionFn rtl = (RtlGetVersionFn)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    int status;
    j->ok = 0;
    j->why[0] = 0;
    if (rtl)
        rtl(&os);
    ports_edge(edge);
    pb_str(&json, "{");
    pb_json(&json, "app", "launcher");
    sprintf_s(text, sizeof text, "%ls", PORT_VERSION);
    pb_json(&json, "version", text);
    pb_json(&json, "platform", report_platform());
    sprintf_s(text, sizeof text, "%lu.%lu.%lu", os.dwMajorVersion, os.dwMinorVersion, os.dwBuildNumber);
    pb_json(&json, "os", text);
    pb_json(&json, "kind", j->suggestion ? "suggestion" : "report");
    pb_json(&json, "problem", j->a.kind);
    pb_json(&json, "what", j->a.what);
    if (!j->suggestion) {
        pb_json(&json, "happens", j->a.happens);
        if (j->a.before[0])
            pb_json(&json, "before", j->a.before);
        if (report_signature(s_game_dir, j->a.kind, text, sizeof text))
            pb_json(&json, "signature", text);
    }
    if (j->contact[0])
        pb_json(&json, "contact", j->contact);
    pb_str(&json, "}");
    pb_part(&body, edge, "report", json.p, json.n);

    if (!j->suggestion) {
        ReportMade made;
        ReportAnswers a = j->a;
        size_t size = 0;
        void *d;
        a.pictures = 0;                 /* (they go as pictures of their own) */
        if (!report_make(s_game_dir, PORT_VERSION, report_platform(), &a, j->zip, MAX_PATH, &made)
            || !(d = file_whole(j->zip, &size))) {
            wcscpy_s(j->why, 400, L"The report could not be written to the game folder's Reports folder.");
            goto done;
        }
        if (size <= PORTS_ZIP_MAX)
            pb_part(&body, edge, "zip", d, size);
        free(d);
        if (size > PORTS_ZIP_MAX) {
            wcscpy_s(j->why, 400, L"The logs are too large to send. Use Save as a zip instead.");
            goto done;
        }
        if (j->a.pictures) {
            WCHAR pic[REPORT_PICTURES][MAX_PATH];
            int n = report_pictures(s_game_dir, pic), i;
            for (i = 0; i < n; i++) {
                char name[16];
                d = file_whole(pic[i], &size);
                if (d && size > PORTS_IMAGE_MAX) {
                    free(d);
                    d = picture_as_jpeg(pic[i], &size);
                }
                if (d && size <= PORTS_IMAGE_MAX) {
                    sprintf_s(name, sizeof name, "image%d", j->pictures++);
                    pb_part(&body, edge, name, d, size);
                }
                free(d);
            }
        }
    }
    pb_end(&body, edge);
    if (json.bad || body.bad) {
        wcscpy_s(j->why, 400, L"Out of memory.");
        goto done;
    }
    sprintf_s(type, sizeof type, "multipart/form-data; boundary=%s", edge);
    ports_url(url, 400, L"");
    status = ports_post(url, type, body.p, body.n, &answer);
    j->ok = ports_ok(status, answer, j->why, 400);
    if (j->ok) {
        const char *seen = js_get(answer, "seen_before");
        MultiByteToWideChar(CP_UTF8, 0, j->a.kind, -1, problem, 220);
        js_str(js_get(answer, "id"), j->id, 80);
        j->seen_before = seen ? atoi(seen) : 0;
        if (!receipt_add(answer, j->suggestion ? L"suggestion" : L"report", problem))
            wcscpy_s(j->why, 400, L"It was sent, but its receipt could not be saved, so its answer can't be shown here.");
    }
done:
    if (!j->ok && j->zip[0]) {          /* (nothing was sent: no copy of it; another try makes a new one) */
        DeleteFileW(j->zip);
        j->zip[0] = 0;
    }
    free(answer);
    free(json.p);
    free(body.p);
}

/* An answer to the maker's question, or more to a report that is still open. */
static int receipt_send_text(const Receipt *r, const char *text, WCHAR *why, int whyn)
{
    PBuf json = {0}, body = {0};
    char edge[48], type[96], *answer = NULL;
    WCHAR url[400];
    int reply = receipt_can_answer(r), ok, status;
    ports_edge(edge);
    pb_str(&json, "{");
    pb_json(&json, "id", r->id);
    pb_json(&json, "secret", r->secret);
    pb_json(&json, reply ? "text" : "what", text);
    pb_str(&json, "}");
    pb_part(&body, edge, "report", json.p, json.n);
    pb_end(&body, edge);
    sprintf_s(type, sizeof type, "multipart/form-data; boundary=%s", edge);
    ports_url(url, 400, reply ? L"/reply" : L"/edit");
    status = body.bad ? 0 : ports_post(url, type, body.p, body.n, &answer);
    ok = ports_ok(status, answer, why, whyn);
    free(answer);
    free(json.p);
    free(body.p);
    return ok;
}
