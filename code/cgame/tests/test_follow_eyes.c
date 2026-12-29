// SPDX-License-Identifier: GPL-2.0-or-later
// Whose view a spectator's snapshots are (cg_followeyes.c): the followed player's own on foot and on a turret, whether
// made here or sent by a server of this code, but not from the camera behind them.
#include "cg_local.h"
#include "../../corepp/tiki.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "Line %d failed: %s\n", __LINE__, #c); return 1; } } while (0)

#define US     2
#define THEM   5
#define TURRET 100

enum { MODEL_PLAYER = 1, MODEL_TURRET };

cg_t               cg;
cgs_t              cgs;
clientGameImport_t cgi;
int                cg_protocol = PROTOCOL_MOH;

static cvar_t firstPerson;
cvar_t       *dm_playermodel; // for a player whose model is missing

static snapshot_t   snap;
static dtiki_t      tikis[MODEL_TURRET + 1];
static dtikianim_t  anims[MODEL_TURRET + 1];
static char        *classname[] = {"classname", "TurretGun"}, *viewOffset[] = {"viewOffset", "-40 0 10"};
static dtikicmd_t   turretCmds[] = {{.num_args = 2, .args = classname}, {.num_args = 2, .args = viewOffset}};
static char         sent[64]; // the last command to the server

const char *CG_ConfigString(int index)
{
    return index == CS_MODELS + MODEL_TURRET ? "models/statweapons/mg42_gun.tik" : "";
}

static cvar_t     *CvarGet(const char *name, const char *value, int flags) { return &firstPerson; }
static dtiki_t    *ModelTiki(qhandle_t model) { return model ? &tikis[model] : NULL; }
static const char *AnimName(dtiki_t *tiki, int anim) { return "idle"; }
static int         AnimNum(dtiki_t *tiki, const char *name) { return 0; }
static void        Send(const char *command) { Q_strncpyz(sent, command, sizeof(sent)); }

static void Start(qboolean throughEyes)
{
    memset(&cg, 0, sizeof(cg));
    cg.clientNum        = US;
    cg.snap             = &snap;
    firstPerson.integer = throughEyes;
    sent[0]             = 0;
    CG_FollowEyes_Init();
}

// a spectator's next snapshot, of number's playerstate
static void Snapshot(int number, int flags, int followed)
{
    const int time = snap.serverTime;

    memset(&snap, 0, sizeof(snap));
    snap.serverTime                       = time + 50;
    snap.ps.clientNum                     = number;
    snap.ps.pm_flags                      = PMF_SPECTATING | flags;
    snap.ps.stats[STAT_INFOCLIENT]        = followed;
    snap.ps.stats[STAT_INFOCLIENT_HEALTH] = 60;
}

static void AddEntity(int number, int type, int model, int flags)
{
    entityState_t *es = &snap.entities[snap.numEntities++];

    es->number     = number;
    es->eType      = type;
    es->modelindex = model;
    es->eFlags     = flags;
    es->parent     = ENTITYNUM_NONE;
    if (model == MODEL_TURRET) {
        es->frameInfo[0].weight = 1;
    }
}

static const playerState_t *Shown(void)
{
    CG_FollowEyes_Snapshot(&snap);
    return CG_FollowEyes_PlayerState();
}

int main(void)
{
    const playerState_t *ps;
    int                  i;

    cgi.Cvar_Get                 = CvarGet;
    cgi.R_Model_GetHandle        = ModelTiki;
    cgi.Anim_NameForNum          = AnimName;
    cgi.Anim_NumForName          = AnimNum;
    cgi.SendClientCommand        = Send;

    for (i = MODEL_PLAYER; i <= MODEL_TURRET; i++) {
        tikis[i].a        = &anims[i];
        cgs.model_draw[i] = i;
    }
    anims[MODEL_TURRET].num_server_initcmds = 2;
    anims[MODEL_TURRET].server_initcmds     = turretCmds;

    // through their eyes, made here: on foot, then on a turret, whose camera is their view
    Start(qtrue);
    Snapshot(US, PMF_CAMERA_VIEW, THEM);
    AddEntity(THEM, ET_PLAYER, MODEL_PLAYER, 0);
    ps = Shown();
    CHECK(ps && ps->clientNum == THEM && ps->stats[STAT_HEALTH] == 60 && !(ps->pm_flags & PMF_CAMERA_VIEW));
    Snapshot(US, PMF_CAMERA_VIEW, THEM);
    AddEntity(THEM, ET_PLAYER, MODEL_PLAYER, EF_PLAYER_ARTILLERY);
    AddEntity(TURRET, ET_GENERAL, MODEL_TURRET, 0);
    ps = Shown();
    CHECK(snap.ps.pm_flags & PMF_CAMERA_VIEW);
    CHECK(ps && ps->clientNum == THEM && ps->stats[STAT_HEALTH] == 60);
    CHECK(!sent[0]);

    // not sent for a moment, they are as they last were; followed again later, they aren't
    Snapshot(US, PMF_CAMERA_VIEW, THEM);
    CHECK(Shown() && snap.numEntities);
    Snapshot(US, 0, -1);
    CHECK(!Shown());
    Snapshot(US, PMF_CAMERA_VIEW, THEM);
    CHECK(!Shown() && !snap.numEntities);

    // a demo keeps them, its recorder may not see them for long
    Start(qfalse);
    cg.demoPlayback = qtrue;
    Snapshot(US, 0, -1);
    AddEntity(THEM, ET_PLAYER, MODEL_PLAYER, 0);
    CHECK(CG_FollowEyes_Player(&snap, THEM, NULL));
    Snapshot(US, 0, -1);
    CHECK(CG_FollowEyes_Player(&snap, THEM, NULL) && snap.numEntities == 1);

    // from behind the first player, unspawned on a stock server, which leaves our number at 0: not their own view
    Start(qfalse);
    Snapshot(0, PMF_CAMERA_VIEW, 0);
    AddEntity(0, ET_PLAYER, MODEL_PLAYER, 0);
    CHECK(!Shown() && !sent[0]);
    Snapshot(0, 0, -1);
    CHECK(!Shown() && !sent[0]);

    // a server of this code showing their own view is asked for the one set here, seen first on foot or on a turret
    for (i = 0; i < 2; i++) {
        Start(qtrue);
        Snapshot(THEM, i ? PMF_CAMERA_VIEW | PMF_TURRET : 0, THEM);
        CHECK(!Shown() && !strcmp(sent, "spectatemode 1"));
    }

    printf("Followed players' views: passed\n");
    return 0;
}
