/**
 * Recomp Achievements (RecompLauncher): what the player has done, told to the
 * launcher that started the game. Outside RecompLauncher the library does
 * nothing at all (third_party/rl_achievements; its LICENSE is there).
 *
 * The game keeps a record of each story level in its save: XMemcardManager
 * (0x26E638) has, at +4, how many levels are finished, and from +0x10 twelve
 * bytes a level -- +8 the secrets found, a bit each (which bits a level has:
 * the table at 0x19EEBC). The level-complete screen writes it
 * (XMemcardManager::SetNewRatingInfo, 0x5E5A0, with the level being played),
 * and loading a save fills it in whole. So the record is read once a frame,
 * and what is new in it is an event:
 *
 *   level_01 .. level_12   the level is finished
 *   secret_found           a secret found, as it is found
 *   secrets_level          every secret of one level
 *   secrets_all            every secret of every level
 *   rating_top             the highest Slayer rating on a level
 *   rating_top_all         ... on every level
 *
 * "Earned now" is a change for the level being played; anything else (a save
 * loaded, the saves read at start-up) is reported as had before, which the
 * launcher keeps but does not rank. The list of achievements itself is on
 * recomplauncher.com, not here: it names these events.
 *
 * Also sent: what the player is doing ("Cemetery"), the total Slayer rating
 * for a leaderboard, and that mods or test switches are on (unlocks are then
 * kept as casual).
 *
 * (tests) RL_ACH_TEST=1 or =<list.json>, started without the launcher: the
 * library writes every message to rl_achievements_test.log.
 * BUFFY_TEST_ACH=<secs>: that long into a level, the level-complete record is
 * written as the game does it, with every secret.
 */
#include "recomp/gen/recomp_types.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "rl_achievements.h"

int xbox_GuestReadable(uint32_t va, uint32_t bytes);
int buffy_mods_any_enabled(void);
void XMemcardManager_GetRating_0005E180(void);
void XMemcardManager_SetNewRatingInfo_0005E5A0(void);

#define MGR             0x26E638u           /* XMemcardManager */
#define SECRET_MASKS    0x19EEBCu           /* a dword a level: its secrets' bits */
#define CHAPTERS        0x19CA00u           /* the levels' scene hashes, in order */
#define SCENE_HASH      0x1B7FACu           /* the scene being played */
#define FRONTEND_HASH   0x1B7F68u           /* the front end's (menus) */
#define LIVE_SECRETS    0x26D854u           /* this level's secrets so far (level-complete's argument) */
#define XAPP            0x26D868u
#define LEVELS          12
#define RATING_TOP      17                  /* (GetSlayerRatingText's highest step) */

static const char *const k_level[LEVELS] = {
    "Magic Box", "Cemetery", "Blood Factory", "Magic Box Revisited", "Downtown Sunnydale", "Sunnydale Hospital",
    "High School", "Old Quarry", "The Initiative", "Sunnydale Mall", "Sunnydale Zoo", "The First's Lair",
};

static int s_on;
static int s_done = -1;                     /* levels finished, as last seen (-1: not yet) */
static uint8_t s_secrets[LEVELS], s_top[LEVELS];
static int s_secret_live, s_secrets_level, s_secrets_all, s_top_any, s_top_all;
static int32_t s_board = -1;

/* The library reads the console's memory through this (rules a list may
 * carry, the launcher's memory viewer): the game's own addresses. */
static uint32_t read_memory(uint32_t address, uint8_t *buffer, uint32_t n, void *ud)
{
    (void)ud;
    if (address < 0x10000u || !n || !xbox_GuestReadable(address, n))
        return 0;
    memcpy(buffer, (const void *)XBOX_PTR(address), n);
    return n;
}

/* The story level being played: 0 .. 11, or -1 (menus, multiplayer). */
static int level_playing(void)
{
    uint32_t scene = MEM32(SCENE_HASH), app = MEM32(XAPP);
    int i;
    if (!scene || scene == MEM32(FRONTEND_HASH) || (app && MEM32(app + 0x234) == 3))
        return -1;
    for (i = 0; i < LEVELS; i++)
        if (MEM32(CHAPTERS + (uint32_t)i * 4) == scene)
            return i;
    return -1;
}

static void event(const char *name, int now)
{
    if (now)
        rl_ach_event(name);
    else
        rl_ach_event_earlier(name);
}

/* int XMemcardManager::GetRating(int level, const record *) -- cdecl */
static int level_rating(int level)
{
    uint32_t esp0 = g_esp, regs[6] = { g_eax, g_ecx, g_edx, g_ebx, g_esi, g_edi };
    int r;
    g_esp -= 4; MEM32(g_esp) = MGR + 0x10 + (uint32_t)level * 12;
    g_esp -= 4; MEM32(g_esp) = (uint32_t)level;
    g_esp -= 4; MEM32(g_esp) = 0;                        /* return address */
    XMemcardManager_GetRating_0005E180();
    r = (int)g_eax;
    g_esp = esp0;
    g_eax = regs[0]; g_ecx = regs[1]; g_edx = regs[2]; g_ebx = regs[3]; g_esi = regs[4]; g_edi = regs[5];
    return r;
}

/* Once, at start-up (main.c), after the settings and the mods are read. */
void buffy_achievements_start(void)
{
#ifdef BUFFY_VERSION
    rl_ach_set_info("buffy-chaos-bleeds-pc", BUFFY_VERSION);
#else
    rl_ach_set_info("buffy-chaos-bleeds-pc", "");
#endif
    rl_ach_init("xbox", read_memory, NULL);     /* (0: no launcher; every call is then a no-op) */
    s_on = 1;
    /* What changes the game: unlocks with them are kept, not ranked. */
    if (buffy_mods_any_enabled())
        rl_ach_casual("mods");
    {
        static const char *const k_tests[] = { "BUFFY_TEST_LEVEL", "BUFFY_COOP_GOD", "BUFFY_TEST_TELEPORT",
            "BUFFY_TEST_GIVE_P1", "BUFFY_COOP_GIVE_P2", "BUFFY_TEST_P1_EQUIP", "BUFFY_TEST_WEAK", "BUFFY_TEST_ACH",
            "BUFFY_PAD_SCRIPT", "BUFFY_NO_HEAP_PATCH" };
        int i;
        for (i = 0; i < (int)(sizeof k_tests / sizeof k_tests[0]); i++)
            if (getenv(k_tests[i])) {
                rl_ach_casual("debug");
                break;
            }
    }
}

/* What the player is doing, for their profile: sent when it changes. */
static void presence(int playing)
{
    static int last = -2;
    uint32_t app = MEM32(XAPP);
    int now = playing >= 0 ? playing : (app && MEM32(app + 0x234) == 3
                                        && MEM32(SCENE_HASH) != MEM32(FRONTEND_HASH)) ? 100 : -1;
    if (now == last)
        return;
    last = now;
    rl_ach_presence(now == 100 ? "Multiplayer" : now >= 0 ? k_level[now] : "In the menus");
}

/* (testing) the level-complete screen's call, for the level being played */
static void test_finish(int playing)
{
    static DWORD t0;
    static int done;
    const char *e = getenv("BUFFY_TEST_ACH");
    uint32_t esp0, regs[6];
    if (!e || done || playing < 0)
        return;
    if (!t0)
        t0 = GetTickCount();
    if (GetTickCount() - t0 < (DWORD)atoi(e) * 1000u)
        return;
    done = 1;
    esp0 = g_esp;
    regs[0] = g_eax; regs[1] = g_ecx; regs[2] = g_edx; regs[3] = g_ebx; regs[4] = g_esi; regs[5] = g_edi;
    g_esp -= 4; MEM32(g_esp) = 0;                                        /* continues */
    g_esp -= 4; MEM32(g_esp) = MEM32(SECRET_MASKS + (uint32_t)playing * 4) & 0x3F;  /* secrets */
    g_esp -= 4; MEM32(g_esp) = 60;                                       /* time */
    g_esp -= 4; MEM32(g_esp) = 100;                                      /* monsters */
    g_esp -= 4; MEM32(g_esp) = (uint32_t)playing;
    g_esp -= 4; MEM32(g_esp) = 0;
    g_ecx = MGR;
    XMemcardManager_SetNewRatingInfo_0005E5A0();
    g_esp = esp0;
    g_eax = regs[0]; g_ecx = regs[1]; g_edx = regs[2]; g_ebx = regs[3]; g_esi = regs[4]; g_edi = regs[5];
    fprintf(stderr, "[ACH] (test) level %d recorded as finished\n", playing + 1);
}

/* Once a frame, on the game thread (buffy_frame.c). */
void buffy_achievements_frame(void)
{
    int playing, done, i, loaded = 0, all_secrets = 1, all_top = 1, changed = 0;
    char name[24];

    if (!s_on)
        return;
    rl_ach_frame();
    playing = level_playing();
    presence(playing);
    test_finish(playing);

    /* a secret, as it is found (the level's record has it when the level ends) */
    if (playing >= 0 && !s_secret_live && (MEM32(LIVE_SECRETS) & MEM32(SECRET_MASKS + (uint32_t)playing * 4) & 0x3F)) {
        s_secret_live = 1;
        rl_ach_event("secret_found");
    }

    done = MEM8(MGR + 4);
    if (done > LEVELS)
        done = LEVELS;
    if (s_done < 0) {                       /* the first look: nothing here is new */
        s_done = 0;
        loaded = 1;
    }
    if (done < s_done) {                    /* a new game, or another save: start again from it */
        s_done = 0;
        memset(s_secrets, 0, sizeof s_secrets);
        memset(s_top, 0, sizeof s_top);
        /* (what another save had may be earned again here, and then counts) */
        s_secrets_level = s_secrets_all = s_top_any = s_top_all = 0;
        loaded = 1;
    }
    for (i = s_done; i < done; i++) {
        int now = !loaded && i == playing;
        if (!now && !loaded) {
            loaded = 1;
            rl_ach_save_loaded();
        }
        sprintf_s(name, sizeof name, "level_%02d", i + 1);
        event(name, now);
        changed = 1;
    }
    s_done = done;
    for (i = 0; i < LEVELS; i++) {
        uint8_t mask = (uint8_t)(MEM32(SECRET_MASKS + (uint32_t)i * 4) & 0x3F);
        uint8_t have = i < done ? (uint8_t)(MEM8(MGR + 0x10 + (uint32_t)i * 12 + 8) & mask) : 0;
        int now = !loaded && i == playing;
        if (have != s_secrets[i]) {
            changed = 1;
            if (have && !s_secret_live) {
                s_secret_live = 1;
                event("secret_found", now);
            }
            if (mask && have == mask && !s_secrets_level) {
                s_secrets_level = 1;
                event("secrets_level", now);
            }
            s_secrets[i] = have;
        }
        if (!mask || have != mask)
            all_secrets = 0;
    }
    if (all_secrets && !s_secrets_all) {
        s_secrets_all = 1;
        event("secrets_all", !loaded && playing >= 0);
    }
    if (changed || s_board < 0) {
        /* the ratings: asked of the game, when a record has changed */
        int32_t total = 0;
        for (i = 0; i < LEVELS; i++) {
            int r = i < done ? level_rating(i) : 0, top = r >= RATING_TOP;
            total += r > 0 ? r : 0;
            if (top && !s_top[i] && !s_top_any) {
                s_top_any = 1;
                event("rating_top", !loaded && i == playing);
            }
            s_top[i] = (uint8_t)top;
            if (!top)
                all_top = 0;
        }
        if (all_top && !s_top_all) {
            s_top_all = 1;
            event("rating_top_all", !loaded && playing >= 0);
        }
        if (total != s_board) {
            s_board = total;
            if (total > 0 && !loaded)
                rl_ach_lboard(1, total);    /* board 1: total Slayer rating */
        }
    }
}

void buffy_achievements_stop(void)
{
    if (s_on)
        rl_ach_shutdown();
    s_on = 0;
}
