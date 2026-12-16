/**
 * "Report a problem" (the launcher's Play tab, and --report): the player says
 * what happened and gets one zip to attach to a GitHub issue,
 * <game>\Reports\Buffy-report-<date>-<time>.zip:
 *
 *   report.txt           the player's answers, then the launcher's version,
 *                        Windows' version, the date and what the zip holds
 *   logs/                buffy_log.txt and the runs before it
 *                        (buffy_log_previous.txt, buffy_log_previous2.txt),
 *                        buffy_out.txt, xbox_kernel.log -- the end of each
 *   settings.txt         buffy_settings.ini
 *   mods.txt             the ticked mods (mods\.launcher\enabled.txt) and each
 *                        mod's mod.ini. Never a mod's files
 *   saves_check.txt      how many saves there are and each one's size. Never
 *                        a save, and not its name
 *   captures/<date>/     what the game saved with F4 or the left stick in the
 *                        last day (bug_reports\, newest three): report.txt,
 *                        log.txt and, when the player leaves the tick on,
 *                        the screenshots
 *
 * In every text file IP addresses become x.x.x.x and the Windows user name
 * becomes * (in C:\Users\<name>\ paths and on its own). The launcher sends
 * the zip when the player presses Send report (launcher_ports.inc), or only
 * saves it when they press Save as a zip.
 */
#pragma once

#include <windows.h>

enum { REPORT_KINDS = 9, REPORT_HAPPENS = 3 };
extern const WCHAR *const report_kinds[REPORT_KINDS];
extern const WCHAR *const report_happens[REPORT_HAPPENS];

typedef struct {
    char kind[240], happens[40];        /* UTF-8 */
    char what[6000], before[6000];
    int pictures;                       /* the captures' screenshots too */
} ReportAnswers;

typedef struct {
    int logs, captures, pictures;       /* how many went in */
    unsigned long long bytes;           /* the zip's size */
} ReportMade;

/* What is wrong with the answers, or NULL when the report can be made. */
const WCHAR *report_check(const ReportAnswers *a);

/* The captures of the last day (how many report_make would take, 3 at most). */
int report_recent_captures(const WCHAR *game_dir);

/* Writes the zip (its path in out). platform: "Windows", "Linux (Wine /
 * Proton)", "Steam Deck". 1, or 0 if it could not be written. */
int report_make(const WCHAR *game_dir, const WCHAR *version, const char *platform, const ReportAnswers *a,
                WCHAR *out, int outn, ReportMade *made);

/* The captures' screenshots of the last day, newest first: full paths, how
 * many (they are sent beside the zip, not in it). */
enum { REPORT_PICTURES = 5 };
int report_pictures(const WCHAR *game_dir, WCHAR out[REPORT_PICTURES][MAX_PATH]);

/* For a crash or a freeze (the kind's text says which): the log's line it is
 * known by, so the same one sent by several players is counted as one. 0: no
 * such line in the last two runs' logs. */
int report_signature(const WCHAR *game_dir, const char *kind, char *out, int outn);
