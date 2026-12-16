/* ── Report a problem, Suggest an idea, My reports ─────────────────────────
 *
 * Play tab. "Report a problem..." asks what happened (what kind of problem,
 * how often, what happened, what the player was doing before) and makes one
 * zip of it with the game's logs, settings, mod list and the captures the game
 * saved with F4 (report.c says exactly what). Send report sends it to the
 * port's maker (launcher_ports.inc); Save as a zip only saves it, for a GitHub
 * issue. "Suggest an idea..." is the same window with a title and the idea,
 * and no files. "My reports..." lists what was sent from this PC, with the
 * maker's answers and questions. Nothing is sent before a Send button is
 * pressed.
 *
 * Command line (tests; no window):
 *   --report <game folder> <answers file>        makes the zip. The answers
 *       file is UTF-8 lines kind= happens= what= before= pictures=0|1
 *       contact= suggestion=0|1.
 *   --report-send <game folder> <answers file>   sends it
 *   --report-status <game folder>                the receipts' states
 *   --report-answer <game folder> <id> <text>    an answer, or an addition
 * The last three only work with BUFFY_REPORT_SERVER on 127.0.0.1.
 * --capture report|idea|myreports <file.bmp> pictures the windows. */

#define ISSUES_URL L"https://github.com/KaikoClanworth1/buffy-chaos-bleeds-pc/issues/new"

enum { REP_KIND = 600, REP_AGAIN, REP_WHAT, REP_BEFORE, REP_PICS, REP_CONTACT, REP_STATUS, REP_SEND, REP_ZIP,
       MY_LIST, MY_TEXT, MY_ANSWER, MY_SEND, MY_REFRESH, MY_STATUS, MY_LABEL };

#define WM_REP_SENT   (WM_APP + 20)     /* lParam SendJob* */
#define WM_MY_STATES  (WM_APP + 21)     /* lParam MyJob* */
#define WM_MY_SENT    (WM_APP + 22)     /* lParam MyJob* */

static HWND s_rep_wnd;
static int  s_rep_done, s_rep_idea, s_rep_busy;

static const char *report_platform(void)
{
    return on_steam_deck() ? "Steam Deck" : is_wine() ? "Linux (Wine / Proton)" : "Windows";
}

static HWND rep_add(HWND w, const WCHAR *cls, const WCHAR *text, DWORD style, int x, int y, int cw, int ch, int id,
                    HFONT font)
{
    HWND c = CreateWindowExW(!wcscmp(cls, L"Edit") ? WS_EX_CLIENTEDGE : 0, cls, text, WS_CHILD | WS_VISIBLE | style,
                             S(x), S(y), S(cw), S(ch), w, (HMENU)(INT_PTR)id, s_inst, NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)(font ? font : s_font), TRUE);
    return c;
}

static void rep_text(HWND w, int id, char *out, int n)
{
    WCHAR t[3000];
    GetDlgItemTextW(w, id, t, 3000);
    if (!WideCharToMultiByte(CP_UTF8, 0, t, -1, out, n, NULL, NULL))
        out[n - 1] = 0;
}

/* The answers; 0 when something is missing (the status line says what). */
static int rep_read(HWND w, SendJob *j)
{
    const WCHAR *why;
    char *p;
    memset(j, 0, sizeof *j);
    j->suggestion = s_rep_idea;
    rep_text(w, REP_KIND, j->a.kind, sizeof j->a.kind);
    rep_text(w, REP_WHAT, j->a.what, sizeof j->a.what);
    rep_text(w, REP_CONTACT, j->contact, sizeof j->contact);
    if (!s_rep_idea) {
        rep_text(w, REP_AGAIN, j->a.happens, sizeof j->a.happens);
        rep_text(w, REP_BEFORE, j->a.before, sizeof j->a.before);
        j->a.pictures = IsDlgButtonChecked(w, REP_PICS) == BST_CHECKED;
    }
    for (p = j->a.kind; *p == ' '; p++)
        ;
    if (!*p) {
        SetDlgItemTextW(w, REP_STATUS, L"Please give the idea a title first.");
        SetFocus(GetDlgItem(w, REP_KIND));
        return 0;
    }
    if ((why = report_check(&j->a)) != NULL) {
        SetDlgItemTextW(w, REP_STATUS, s_rep_idea ? L"Please describe the idea first." : why);
        SetFocus(GetDlgItem(w, REP_WHAT));
        return 0;
    }
    return 1;
}

static void rep_zip(HWND w)
{
    static SendJob j;
    ReportMade made;
    WCHAR zip[MAX_PATH], t[MAX_PATH + 600], arg[MAX_PATH + 16];
    if (!rep_read(w, &j))
        return;
    SetDlgItemTextW(w, REP_STATUS, L"Making the report...");
    UpdateWindow(w);
    if (!report_make(s_game_dir, PORT_VERSION, report_platform(), &j.a, zip, MAX_PATH, &made)) {
        SetDlgItemTextW(w, REP_STATUS, L"The report could not be written to the game folder's Reports folder.");
        return;
    }
    /* the zip, picked out in its folder */
    swprintf_s(arg, MAX_PATH + 16, L"/select,\"%s\"", zip);
    ShellExecuteW(NULL, L"open", L"explorer.exe", arg, NULL, SW_SHOWNORMAL);
    swprintf_s(t, MAX_PATH + 600,
               L"Your report is saved:\n%s\n(%.1f MB: %d log(s), %d capture(s) from the game, %d screenshot(s))\n\n"
               L"Nothing was sent. To report the problem, open a new issue on the port's GitHub page and drag this "
               L"zip into it.\n\nOpen the GitHub page now?",
               zip, (double)made.bytes / (1024.0 * 1024.0), made.logs, made.captures, made.pictures);
    if (MessageBoxW(w, t, L"Report a problem", MB_YESNO | MB_ICONINFORMATION) == IDYES)
        ShellExecuteW(NULL, L"open", ISSUES_URL, NULL, NULL, SW_SHOWNORMAL);
    DestroyWindow(w);
}

typedef struct {
    HWND w;
    SendJob j;
} SendCall;

static DWORD WINAPI send_thread(LPVOID arg)
{
    SendCall *c = (SendCall *)arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);     /* (the JPEG encoder) */
    send_run(&c->j);
    CoUninitialize();
    if (!PostMessageW(c->w, WM_REP_SENT, 0, (LPARAM)c))
        free(c);
    return 0;
}

static void rep_enable(HWND w, int on)
{
    static const int k_ids[] = { REP_KIND, REP_AGAIN, REP_WHAT, REP_BEFORE, REP_CONTACT, REP_SEND, REP_ZIP, IDCANCEL };
    int i;
    for (i = 0; i < (int)_countof(k_ids); i++)
        if (GetDlgItem(w, k_ids[i]))
            EnableWindow(GetDlgItem(w, k_ids[i]), on);
    s_rep_busy = !on;
}

static void rep_send(HWND w)
{
    SendCall *c = (SendCall *)malloc(sizeof *c);
    HANDLE h;
    if (!c)
        return;
    c->w = w;
    if (!rep_read(w, &c->j)) {
        free(c);
        return;
    }
    rep_enable(w, 0);
    SetDlgItemTextW(w, REP_STATUS, L"Sending...");
    h = CreateThread(NULL, 0, send_thread, c, 0, NULL);
    if (h) {
        CloseHandle(h);
    } else {
        free(c);
        rep_enable(w, 1);
    }
}

static void rep_sent(HWND w, SendCall *c)
{
    WCHAR t[900];
    rep_enable(w, 1);
    if (!c->j.ok) {                     /* (what the player wrote stays) */
        SetDlgItemTextW(w, REP_STATUS, c->j.why);
        SetDlgItemTextW(w, REP_SEND, L"Try again");
        free(c);
        return;
    }
    swprintf_s(t, 900, L"Thank you! Your %s was sent.%s%s%s\n\nMy reports, on the Play tab, shows the answer when there "
                       L"is one.%s",
               c->j.suggestion ? L"idea" : L"report",
               c->j.seen_before > 0 && !c->j.suggestion ? L"\n\nOthers reported this problem too." : L"",
               c->j.why[0] ? L"\n\n" : L"", c->j.why,
               c->j.suggestion ? L"" : L" A copy of what was sent is in the game folder's Reports folder.");
    SetDlgItemTextW(w, REP_STATUS, L"Sent.");
    MessageBoxW(w, t, c->j.suggestion ? L"Suggest an idea" : L"Report a problem", MB_OK | MB_ICONINFORMATION);
    free(c);
    DestroyWindow(w);
}

static LRESULT CALLBACK rep_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_COMMAND:
        if (s_rep_busy)
            return 0;
        if (LOWORD(wp) == REP_SEND)
            rep_send(w);
        else if (LOWORD(wp) == REP_ZIP)
            rep_zip(w);
        else if (LOWORD(wp) == IDCANCEL)
            DestroyWindow(w);
        return 0;
    case WM_REP_SENT:
        rep_sent(w, (SendCall *)lp);
        return 0;
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wp, GetSysColor(COLOR_WINDOW));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CLOSE:
        if (!s_rep_busy)                /* (while it sends, the window waits for the answer) */
            DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        s_rep_wnd = NULL;
        s_rep_done = 1;
        s_rep_busy = 0;
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

/* A window of ours over the launcher's, not shown yet. */
static HWND rep_open(const WCHAR *cls, WNDPROC proc, const WCHAR *title, int cw, int ch)
{
    WNDCLASSEXW wc;
    RECT r, pr;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = proc;
    wc.hInstance = s_inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = cls;
    RegisterClassExW(&wc);              /* (again: it fails, and the first one stays) */
    r.left = 0; r.top = 0; r.right = S(cw); r.bottom = S(ch);
    AdjustWindowRectExForDpi(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME, (UINT)s_dpi);
    GetWindowRect(s_wnd, &pr);
    return CreateWindowExW(WS_EX_DLGMODALFRAME, cls, title, WS_POPUP | WS_CAPTION | WS_SYSMENU, pr.left + S(40),
                           pr.top + S(30), r.right - r.left, r.bottom - r.top, s_wnd, NULL, s_inst, NULL);
}

/* The launcher waits for the window. */
static void rep_modal(HWND w, int *done)
{
    MSG msg;
    EnableWindow(s_wnd, FALSE);
    while (!*done && GetMessageW(&msg, NULL, 0, 0) > 0) {
        /* (Enter in the text boxes is a new line, not Send) */
        if (!IsDialogMessageW(w, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(s_wnd, TRUE);
    SetForegroundWindow(s_wnd);
}

static int rep_ready(void)
{
    if (is_game_folder(s_game_dir))
        return 1;
    set_text(ID_PLAY_STATUS, L"Install the game first (Install tab): reports are kept in the game folder.");
    return 0;
}

/* Report a problem, or (idea) Suggest an idea. */
static void report_window(int modal, int idea)
{
    HWND w, c;
    WCHAR t[200];
    int i, caps, y;
    const DWORD multi = ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP;
    if (s_rep_wnd) {
        SetForegroundWindow(s_rep_wnd);
        return;
    }
    if (!rep_ready())
        return;
    w = rep_open(L"BuffyReport", rep_proc, idea ? L"Suggest an idea" : L"Report a problem", 520, idea ? 432 : 634);
    if (!w)
        return;
    s_rep_wnd = w;
    s_rep_done = 0;
    s_rep_idea = idea;
    s_rep_busy = 0;

    if (idea) {
        rep_add(w, L"Static", L"Suggest an idea", 0, 20, 14, 480, 30, 0, s_big);
        rep_add(w, L"Static", L"Something you would like the port to have or do better? Please write in English, "
                              L"without web addresses.", SS_NOPREFIX, 20, 48, 480, 38, 0, NULL);
        rep_add(w, L"Static", L"The idea in a few words", 0, 20, 92, 480, 20, 0, NULL);
        c = rep_add(w, L"Edit", L"", ES_AUTOHSCROLL | WS_TABSTOP, 20, 112, 480, 26, REP_KIND, NULL);
        SendMessageW(c, EM_LIMITTEXT, 80, 0);
        rep_add(w, L"Static", L"The idea", 0, 20, 148, 480, 20, 0, NULL);
        c = rep_add(w, L"Edit", L"", multi, 20, 168, 480, 110, REP_WHAT, NULL);
        SendMessageW(c, EM_LIMITTEXT, 1500, 0);
        y = 290;
    } else {
        rep_add(w, L"Static", L"Report a problem", 0, 20, 14, 480, 30, 0, s_big);
        rep_add(w, L"Static", L"Tell us what went wrong, in English. If you can, make it happen once more first and "
                              L"press F4 (or click the left stick) when it does: that saves a screenshot and where the "
                              L"game was.", SS_NOPREFIX, 20, 48, 480, 52, 0, NULL);
        rep_add(w, L"Static", L"What kind of problem?", 0, 20, 112, 170, 20, 0, NULL);
        c = rep_add(w, L"ComboBox", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 196, 108, 304, 300, REP_KIND, NULL);
        for (i = 0; i < REPORT_KINDS; i++)
            SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)report_kinds[i]);
        SendMessageW(c, CB_SETCURSEL, 0, 0);
        rep_add(w, L"Static", L"Does it happen again?", 0, 20, 146, 170, 20, 0, NULL);
        c = rep_add(w, L"ComboBox", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 196, 142, 304, 200, REP_AGAIN, NULL);
        for (i = 0; i < REPORT_HAPPENS; i++)
            SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)report_happens[i]);
        SendMessageW(c, CB_SETCURSEL, 0, 0);
        rep_add(w, L"Static", L"What happened?", 0, 20, 180, 480, 20, 0, NULL);
        c = rep_add(w, L"Edit", L"", multi, 20, 200, 480, 86, REP_WHAT, NULL);
        SendMessageW(c, EM_LIMITTEXT, 1500, 0);
        rep_add(w, L"Static", L"What were you doing just before? (level, character, co-op or one player, mods)",
                SS_NOPREFIX, 20, 296, 480, 20, 0, NULL);
        c = rep_add(w, L"Edit", L"", multi, 20, 316, 480, 70, REP_BEFORE, NULL);
        SendMessageW(c, EM_LIMITTEXT, 1500, 0);
        caps = report_recent_captures(s_game_dir);
        if (caps)
            swprintf_s(t, 200, L"Include the screenshots of the %d capture%s the game saved in the last day (F4 / left stick)",
                       caps, caps == 1 ? L"" : L"s");
        else
            wcscpy_s(t, 200, L"No captures from the game in the last day (F4 or the left stick saves one)");
        c = rep_add(w, L"Button", t, BS_AUTOCHECKBOX | WS_TABSTOP, 20, 398, 480, 22, REP_PICS, NULL);
        SendMessageW(c, BM_SETCHECK, caps ? BST_CHECKED : BST_UNCHECKED, 0);
        EnableWindow(c, caps > 0);
        y = 432;
    }
    rep_add(w, L"Static", L"Contact (optional)", 0, 20, y + 4, 130, 20, 0, NULL);
    c = rep_add(w, L"Edit", L"", ES_AUTOHSCROLL | WS_TABSTOP, 156, y, 344, 26, REP_CONTACT, NULL);
    SendMessageW(c, EM_LIMITTEXT, 60, 0);
    SendMessageW(c, EM_SETCUEBANNER, TRUE, (LPARAM)L"a Discord name, only the port's maker sees it");
    if (idea) {
        rep_add(w, L"Static", L"Send idea sends what you wrote here, the launcher's version and your Windows version.",
                SS_NOPREFIX, 20, y + 36, 480, 20, 0, NULL);
        y += 60;
    } else {
        rep_add(w, L"Static", L"Send report sends the port's maker your answers, the game's logs of the last three runs, "
                              L"the last day's captures, your settings, the list of your mods, how many saves you have "
                              L"and their sizes, and your Windows version. Never a save or a save's name, and your "
                              L"Windows user name is taken out. Save as a zip sends nothing.",
                SS_NOPREFIX, 20, y + 34, 480, 72, 0, NULL);
        y += 108;
    }
    rep_add(w, L"Static", L"", SS_LEFT | SS_NOPREFIX, 20, y, 480, 38, REP_STATUS, NULL);
    if (!idea)
        rep_add(w, L"Button", L"Save as a zip", WS_TABSTOP, 20, y + 46, 120, 32, REP_ZIP, NULL);
    rep_add(w, L"Button", idea ? L"Send idea" : L"Send report", BS_DEFPUSHBUTTON | WS_TABSTOP, 290, y + 46, 120, 32,
            REP_SEND, NULL);
    rep_add(w, L"Button", L"Cancel", WS_TABSTOP, 420, y + 46, 80, 32, IDCANCEL, NULL);

    if (!modal) {                       /* (a test's picture: off the screen, the focus left alone) */
        SetWindowPos(w, NULL, -20000, -20000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else {
        ShowWindow(w, SW_SHOW);
        SetFocus(GetDlgItem(w, idea ? REP_KIND : REP_WHAT));
        rep_modal(w, &s_rep_done);
    }
}

/* ── My reports ────────────────────────────────────────────────────────── */

typedef struct {
    HWND w;
    int ok, n, sel;                     /* sel: the receipt answered */
    Receipt *r;
    char text[6100];
    WCHAR why[400];
} MyJob;

static HWND     s_my_wnd;
static int      s_my_done, s_my_busy, s_my_n;
static Receipt *s_my;

static DWORD WINAPI my_thread(LPVOID arg)
{
    MyJob *j = (MyJob *)arg;
    UINT m = j->sel >= 0 ? WM_MY_SENT : WM_MY_STATES;
    if (j->sel >= 0)
        j->ok = receipt_send_text(&j->r[j->sel], j->text, j->why, 400);
    else
        j->ok = receipts_ask(j->r, j->n, j->why, 400);
    if (!PostMessageW(j->w, m, 0, (LPARAM)j)) {
        free(j->r);
        free(j);
    }
    return 0;
}

static int my_selected(void)
{
    int i = (int)SendDlgItemMessageW(s_my_wnd, MY_LIST, LB_GETCURSEL, 0, 0);
    return i >= 0 && i < s_my_n ? i : -1;
}

static void my_show(void)
{
    int i = my_selected(), can;
    WCHAR t[3000], s[2400];
    if (i < 0) {
        SetDlgItemTextW(s_my_wnd, MY_TEXT, s_my_n ? L"" : L"Nothing was sent from this game folder yet.");
        can = 0;
    } else {
        receipt_says(&s_my[i], 0, s, 2400);
        swprintf_s(t, 3000, L"%s: %s\r\nSent %s\r\n\r\n%s", s_my[i].suggestion ? L"Idea" : L"Problem", s_my[i].problem,
                   s_my[i].sent, s);
        SetDlgItemTextW(s_my_wnd, MY_TEXT, t);
        can = receipt_can_answer(&s_my[i]) ? 1 : s_my[i].editable ? 2 : 0;
    }
    SetDlgItemTextW(s_my_wnd, MY_LABEL, can == 1 ? L"Your answer" : can == 2 ? L"Something to add?" : L"");
    SetDlgItemTextW(s_my_wnd, MY_SEND, can == 2 ? L"Send addition" : L"Send answer");
    EnableWindow(GetDlgItem(s_my_wnd, MY_ANSWER), can && !s_my_busy);
    EnableWindow(GetDlgItem(s_my_wnd, MY_SEND), can && !s_my_busy);
    EnableWindow(GetDlgItem(s_my_wnd, MY_REFRESH), s_my_n && !s_my_busy);
}

static void my_fill(void)
{
    HWND l = GetDlgItem(s_my_wnd, MY_LIST);
    int i, sel = my_selected();
    SendMessageW(l, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < s_my_n; i++) {
        WCHAR t[400], s[120];
        receipt_says(&s_my[i], 1, s, 120);
        swprintf_s(t, 400, L"%.10s   %s   -   %s", s_my[i].sent, s, s_my[i].problem);
        SendMessageW(l, LB_ADDSTRING, 0, (LPARAM)t);
    }
    if (s_my_n)
        SendMessageW(l, LB_SETCURSEL, (WPARAM)(sel < 0 ? 0 : sel), 0);
    my_show();
}

/* Ask for the states (sel -1), or send the text for one. */
static void my_start(int sel)
{
    MyJob *j;
    HANDLE h;
    if (s_my_busy || !s_my_n || !(j = (MyJob *)calloc(1, sizeof *j)))
        return;
    j->w = s_my_wnd;
    j->n = s_my_n;
    j->sel = sel;
    j->r = (Receipt *)malloc((size_t)s_my_n * sizeof *j->r);
    if (j->r) {
        memcpy(j->r, s_my, (size_t)s_my_n * sizeof *j->r);
        if (sel >= 0) {
            const char *p;
            rep_text(s_my_wnd, MY_ANSWER, j->text, sizeof j->text);
            for (p = j->text; *p == ' ' || *p == '\r' || *p == '\n'; p++)
                ;
            if (!*p) {
                SetDlgItemTextW(s_my_wnd, MY_STATUS, L"Please write something first.");
                free(j->r);
                free(j);
                return;
            }
        }
        h = CreateThread(NULL, 0, my_thread, j, 0, NULL);
        if (h) {
            CloseHandle(h);
            s_my_busy = 1;
            SetDlgItemTextW(s_my_wnd, MY_STATUS, sel >= 0 ? L"Sending..." : L"Looking for answers...");
            my_show();
            return;
        }
    }
    free(j->r);
    free(j);
}

static LRESULT CALLBACK my_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(wp) == MY_LIST && HIWORD(wp) == LBN_SELCHANGE) {
            SetDlgItemTextW(w, MY_ANSWER, L"");
            my_show();
        } else if (LOWORD(wp) == MY_REFRESH) {
            my_start(-1);
        } else if (LOWORD(wp) == MY_SEND && my_selected() >= 0) {
            my_start(my_selected());
        } else if (LOWORD(wp) == IDCANCEL) {
            DestroyWindow(w);
        }
        return 0;
    case WM_MY_STATES:
    case WM_MY_SENT: {
        MyJob *j = (MyJob *)lp;
        s_my_busy = 0;
        if (!j->ok) {
            SetDlgItemTextW(w, MY_STATUS, j->why);
        } else if (m == WM_MY_SENT) {
            SetDlgItemTextW(w, MY_ANSWER, L"");
            my_start(-1);               /* (its new state) */
        } else {
            memcpy(s_my, j->r, (size_t)s_my_n * sizeof *s_my);
            SetDlgItemTextW(w, MY_STATUS, L"");
            my_fill();
        }
        my_show();
        free(j->r);
        free(j);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wp, GetSysColor(COLOR_WINDOW));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CLOSE:
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        s_my_wnd = NULL;
        s_my_done = 1;
        s_my_busy = 0;
        free(s_my);
        s_my = NULL;
        s_my_n = 0;
        return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static void my_reports_window(int modal)
{
    HWND w, c;
    if (s_my_wnd || !rep_ready())
        return;
    w = rep_open(L"BuffyMyReports", my_proc, L"My reports", 560, 560);
    if (!w)
        return;
    s_my_wnd = w;
    s_my_done = 0;
    s_my_busy = 0;
    rep_add(w, L"Static", L"My reports", 0, 20, 14, 400, 30, 0, s_big);
    rep_add(w, L"Static", L"What you sent from this game folder, and what came of it.", 0, 20, 48, 520, 20, 0, NULL);
    rep_add(w, L"ListBox", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_VSCROLL | WS_BORDER | WS_TABSTOP, 20, 74, 520, 130,
            MY_LIST, NULL);
    rep_add(w, L"Edit", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL, 20, 214, 520, 136, MY_TEXT, NULL);
    rep_add(w, L"Static", L"", 0, 20, 360, 400, 20, MY_LABEL, NULL);
    c = rep_add(w, L"Edit", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP, 20, 380, 520, 80,
                MY_ANSWER, NULL);
    SendMessageW(c, EM_LIMITTEXT, 1900, 0);
    rep_add(w, L"Static", L"", SS_NOPREFIX, 20, 468, 520, 36, MY_STATUS, NULL);
    rep_add(w, L"Button", L"Check again", WS_TABSTOP, 20, 512, 110, 32, MY_REFRESH, NULL);
    rep_add(w, L"Button", L"Send answer", WS_TABSTOP, 320, 512, 130, 32, MY_SEND, NULL);
    rep_add(w, L"Button", L"Close", WS_TABSTOP, 460, 512, 80, 32, IDCANCEL, NULL);
    s_my = receipts_load(&s_my_n);
    my_fill();
    my_start(-1);
    if (!modal) {
        SetWindowPos(w, NULL, -20000, -20000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else {
        ShowWindow(w, SW_SHOW);
        SetFocus(GetDlgItem(w, MY_LIST));
        rep_modal(w, &s_my_done);
    }
}

/* ── the command-line runs (tests) ─────────────────────────────────────── */

static int answers_read(const WCHAR *file, SendJob *j)
{
    FILE *f;
    char line[6100];
    const WCHAR *why;
    memset(j, 0, sizeof *j);
    j->a.pictures = 1;
    if (_wfopen_s(&f, file, L"rb") || !f) {
        fwprintf(stderr, L"no answers file %s\n", file);
        return 0;
    }
    while (fgets(line, sizeof line, f)) {
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\n' || line[l - 1] == '\r'))
            line[--l] = 0;
        if (!strncmp(line, "kind=", 5)) strncpy_s(j->a.kind, sizeof j->a.kind, line + 5, _TRUNCATE);
        else if (!strncmp(line, "happens=", 8)) strncpy_s(j->a.happens, sizeof j->a.happens, line + 8, _TRUNCATE);
        else if (!strncmp(line, "what=", 5)) strncpy_s(j->a.what, sizeof j->a.what, line + 5, _TRUNCATE);
        else if (!strncmp(line, "before=", 7)) strncpy_s(j->a.before, sizeof j->a.before, line + 7, _TRUNCATE);
        else if (!strncmp(line, "contact=", 8)) strncpy_s(j->contact, sizeof j->contact, line + 8, _TRUNCATE);
        else if (!strncmp(line, "pictures=", 9)) j->a.pictures = atoi(line + 9);
        else if (!strncmp(line, "suggestion=", 11)) j->suggestion = atoi(line + 11);
    }
    fclose(f);
    if ((why = report_check(&j->a)) != NULL) {
        fwprintf(stderr, L"%s\n", why);
        return 0;
    }
    return 1;
}

/* Exit code 0 made / sent, 1 not, 2 refused (not a test server). */
static int report_run(const WCHAR *how, const WCHAR *game_dir, const WCHAR *arg, const WCHAR *text)
{
    static SendJob j;
    WCHAR why[400];
    wcscpy_s(s_game_dir, MAX_PATH, game_dir);
    if (!wcscmp(how, L"--report")) {
        ReportMade made;
        WCHAR zip[MAX_PATH];
        if (!answers_read(arg, &j))
            return 1;
        if (!report_make(game_dir, PORT_VERSION, report_platform(), &j.a, zip, MAX_PATH, &made)) {
            fwprintf(stderr, L"the report could not be written\n");
            return 1;
        }
        fwprintf(stderr, L"report: %s (%llu bytes, %d logs, %d captures, %d pictures)\n", zip, made.bytes, made.logs,
                 made.captures, made.pictures);
        return 0;
    }
    if (!ports_is_test()) {
        fwprintf(stderr, L"BUFFY_REPORT_SERVER must be a server on 127.0.0.1: nothing was sent\n");
        return 2;
    }
    if (!wcscmp(how, L"--report-send")) {
        if (!answers_read(arg, &j))
            return 1;
        send_run(&j);
        if (!j.ok) {
            fwprintf(stderr, L"not sent: %s\n", j.why);
            return 1;
        }
        fwprintf(stderr, L"sent: %s (%d pictures, seen before %d)\n", j.id, j.pictures, j.seen_before);
        return 0;
    } else {
        int n = 0, i, ok;
        Receipt *r = receipts_load(&n);
        ok = n && receipts_ask(r, n, why, 400);
        if (!ok) {
            fwprintf(stderr, L"%s\n", n ? why : L"no receipts");
        } else if (!wcscmp(how, L"--report-status")) {
            for (i = 0; i < n; i++) {
                static WCHAR s[2400];
                receipt_says(&r[i], 0, s, 2400);
                fwprintf(stderr, L"%hs %s | %s | %s\n", r[i].id, r[i].state, r[i].problem, s);
            }
        } else {
            static char t[6000];
            WCHAR id[80];
            WideCharToMultiByte(CP_UTF8, 0, text, -1, t, sizeof t, NULL, NULL);
            for (i = 0, ok = 0; i < n; i++) {
                MultiByteToWideChar(CP_UTF8, 0, r[i].id, -1, id, 80);
                if (!wcscmp(id, arg)) {
                    ok = receipt_send_text(&r[i], t, why, 400);
                    fwprintf(stderr, L"%s\n", ok ? L"answered" : why);
                }
            }
        }
        free(r);
        return ok ? 0 : 1;
    }
}
