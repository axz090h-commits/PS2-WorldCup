#include <tamtypes.h>
#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <libpad.h>
#include <gsKit.h>
#include <dmaKit.h>
#include <math.h>
#include <stdlib.h>

#define SCREEN_W 640
#define SCREEN_H 448
#define TEAM_SIZE 11

enum PlayMode { MODE_P1_VS_CPU = 0, MODE_P1_VS_P2 = 1, MODE_COOP_CPU = 2, MODE_CPU_VS_CPU = 3 };

enum GameState {
    STATE_TITLE,
    STATE_SETTINGS,
    STATE_TEAM_SELECT,
    STATE_MATCH,
    STATE_PENALTY,
    STATE_GAMEOVER,
    STATE_CHAMPION
};

// حالات الكرة في القوانين الحقيقية
enum BallRuleState {
    RULE_PLAYING,
    RULE_KICKOFF,
    RULE_THROW_IN,
    RULE_CORNER,
    RULE_GOAL_KICK,
    RULE_FOUL_CARD
};

typedef struct {
    u64 primaryColor;
    u64 secondaryColor;
    float speedBonus;
} Team;

typedef struct {
    float x, y;
    float baseX, baseY; // المركز التكتيكي في الملعب
    int role;           // 0: حارس، 1: دفاع، 2: وسط، 3: هجوم
    int yellowCards;
    int redCarded;      // 1 = مطرود خارج الملعب
    float stamina;      // طاقة الجري (0 إلى 100)
} Player;

static char padBuf1[256] __attribute__((aligned(64)));
static char padBuf2[256] __attribute__((aligned(64)));
struct padButtonStatus btn1, btn2;
u32 old_pad1 = 0, old_pad2 = 0;

void initPads() {
    SifInitRpc(0);
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:PADMAN", 0, NULL);
    padInit(0);
    padPortOpen(0, 0, padBuf1);
    padPortOpen(1, 0, padBuf2);
}

u32 readPad(int port, struct padButtonStatus *b, u32 *old_p, u32 *new_p) {
    int state = padGetState(port, 0);
    if (state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) {
        if (padRead(port, 0, b) != 0) {
            u32 pad = 0xffff ^ b->btns;
            *new_p = pad & ~(*old_p);
            *old_p = pad;
            return pad;
        }
    }
    *new_p = 0;
    return 0;
}

void drawDigit(GSGLOBAL *gs, int d, float x, float y, float s, u64 col) {
    const int segs[10][7] = {
        {1,1,1,1,1,1,0}, {0,1,1,0,0,0,0}, {1,1,0,1,1,0,1}, {1,1,1,1,0,0,1}, {0,1,1,0,0,1,1},
        {1,0,1,1,0,1,1}, {1,0,1,1,1,1,1}, {1,1,1,0,0,0,0}, {1,1,1,1,1,1,1}, {1,1,1,1,0,1,1}
    };
    if (d < 0 || d > 9) return;
    float t = 2.0f;
    if (segs[d][0]) gsKit_prim_quad(gs, x, y, x+s, y, x, y+t, x+s, y+t, 4, col);
    if (segs[d][1]) gsKit_prim_quad(gs, x+s-t, y, x+s, y, x+s-t, y+s, x+s, y+s, 4, col);
    if (segs[d][2]) gsKit_prim_quad(gs, x+s-t, y+s, x+s, y+s, x+s-t, y+s*2, x+s, y+s*2, 4, col);
    if (segs[d][3]) gsKit_prim_quad(gs, x, y+s*2-t, x+s, y+s*2-t, x, y+s*2, x+s, y+s*2, 4, col);
    if (segs[d][4]) gsKit_prim_quad(gs, x, y+s, x+t, y+s, x, y+s*2, x+t, y+s*2, 4, col);
    if (segs[d][5]) gsKit_prim_quad(gs, x, y, x+t, y, x, y+s, x+t, y+s, 4, col);
    if (segs[d][6]) gsKit_prim_quad(gs, x, y+s-t/2, x+s, y+s-t/2, x, y+s+t/2, x+s, y+s+t/2, 4, col);
}

void drawNumber(GSGLOBAL *gs, int num, float x, float y, float scale, u64 col) {
    if (num >= 100) {
        drawDigit(gs, (num / 100) % 10, x, y, scale, col);
        drawDigit(gs, (num / 10) % 10, x + scale + 3, y, scale, col);
        drawDigit(gs, num % 10, x + (scale + 3) * 2, y, scale, col);
    } else if (num >= 10) {
        drawDigit(gs, num / 10, x, y, scale, col);
        drawDigit(gs, num % 10, x + scale + 3, y, scale, col);
    } else {
        drawDigit(gs, num, x, y, scale, col);
    }
}

void drawCircle(GSGLOBAL *gs, float cx, float cy, float r, int z, u64 color) {
    int segments = 16;
    for (int i = 0; i < segments; i++) {
        float a1 = (2.0f * 3.14159f * i) / segments;
        float a2 = (2.0f * 3.14159f * (i + 1)) / segments;
        gsKit_prim_triangle(gs, cx, cy,
            cx + cosf(a1) * r, cy + sinf(a1) * r,
            cx + cosf(a2) * r, cy + sinf(a2) * r, z, color);
    }
}

void drawStar(GSGLOBAL *gs, float cx, float cy, float r, int z, u64 color) {
    for (int i = 0; i < 5; i++) {
        float a1 = (i * 72.0f - 90.0f) * 3.14159f / 180.0f;
        float a2 = ((i + 2) * 72.0f - 90.0f) * 3.14159f / 180.0f;
        float a3 = ((i + 1) * 72.0f - 90.0f) * 3.14159f / 180.0f;
        gsKit_prim_triangle(gs, cx, cy, cx + cosf(a1)*r, cy + sinf(a1)*r, cx + cosf(a2)*r, cy + sinf(a2)*r, z, color);
        gsKit_prim_triangle(gs, cx, cy, cx + cosf(a1)*r, cy + sinf(a1)*r, cx + cosf(a3)*(r*0.4f), cy + sinf(a3)*(r*0.4f), z, color);
    }
}

// تهيئة تشكيلة 4-3-3 الواقعية لـ 11 لاعب
void setupFormation(Player *team, int sideLeft) {
    // sideLeft = 1 (يلعب على اليسار)، 0 (يلعب على اليمين)
    float dir = sideLeft ? 1.0f : -1.0f;
    float baseStart = sideLeft ? 50.0f : 590.0f;

    // 0: حارس المرمى
    team[0] = (Player){ baseStart, 235, baseStart, 235, 0, 0, 0, 100.0f };
    // 1-4: خط الدفاع (4 مدافعين)
    float defX = baseStart + dir * 75.0f;
    team[1] = (Player){ defX, 95,  defX, 95,  1, 0, 0, 100.0f };
    team[2] = (Player){ defX, 185, defX, 185, 1, 0, 0, 100.0f };
    team[3] = (Player){ defX, 285, defX, 285, 1, 0, 0, 100.0f };
    team[4] = (Player){ defX, 375, defX, 375, 1, 0, 0, 100.0f };
    // 5-7: خط الوسط (3 لاعبين)
    float midX = baseStart + dir * 165.0f;
    team[5] = (Player){ midX, 120, midX, 120, 2, 0, 0, 100.0f };
    team[6] = (Player){ midX, 235, midX, 235, 2, 0, 0, 100.0f };
    team[7] = (Player){ midX, 350, midX, 350, 2, 0, 0, 100.0f };
    // 8-10: خط الهجوم (3 مهاجمين)
    float fwdX = baseStart + dir * 235.0f;
    team[8]  = (Player){ fwdX, 110, fwdX, 110, 3, 0, 0, 100.0f };
    team[9]  = (Player){ fwdX, 235, fwdX, 235, 3, 0, 0, 100.0f };
    team[10] = (Player){ fwdX, 360, fwdX, 360, 3, 0, 0, 100.0f };
}

void resetToKickoff(Player *t1, Player *t2, int sideLeft1, float *bX, float *bY, float *bVX, float *bVY) {
    *bX = 320.0f; *bY = 235.0f; *bVX = 0.0f; *bVY = 0.0f;
    for (int i = 0; i < TEAM_SIZE; i++) {
        if (!t1[i].redCarded) { t1[i].x = t1[i].baseX; t1[i].y = t1[i].baseY; }
        if (!t2[i].redCarded) { t2[i].x = t2[i].baseX; t2[i].y = t2[i].baseY; }
    }
    // وضع المهاجم رقم 9 على نقطة السنتر
    if (!t1[9].redCarded) { t1[9].x = sideLeft1 ? 312.0f : 328.0f; t1[9].y = 235.0f; }
}

void drawPlayerSprite(GSGLOBAL *gs, Player p, u64 shirt, u64 shorts, int indicatorType, int danceFrame) {
    if (p.redCarded) return; // اللاعب المطرود لا يظهر في الملعب

    u64 shadow = GS_SETREG_RGBAQ(0x00, 0x00, 0x00, 0x40, 0x00);
    u64 skin   = GS_SETREG_RGBAQ(0xFF, 0xCC, 0x99, 0x80, 0x00);

    float jumpOffset = (danceFrame > 0) ? fabsf(sinf(danceFrame * 0.25f)) * 14.0f : 0.0f;
    float swayOffset = (danceFrame > 0) ? cosf(danceFrame * 0.25f) * 5.0f : 0.0f;

    if (indicatorType == 1) drawCircle(gs, p.x, p.y + 8, 11, 2, GS_SETREG_RGBAQ(0xFF, 0xEA, 0x00, 0x80, 0x00));
    if (indicatorType == 2) drawCircle(gs, p.x, p.y + 8, 11, 2, GS_SETREG_RGBAQ(0x00, 0xE5, 0xFF, 0x80, 0x00));

    drawCircle(gs, p.x, p.y + 8, 7, 2, shadow);

    float py = p.y - jumpOffset;
    float px = p.x + swayOffset;

    if (danceFrame > 0) {
        gsKit_prim_line(gs, px-5, py-3, px-11, py-11 - sinf(danceFrame*0.3f)*4, 3, skin);
        gsKit_prim_line(gs, px+5, py-3, px+11, py-11 + sinf(danceFrame*0.3f)*4, 3, skin);
    }

    // حجم مدمج واقعي يناسب وجود 22 لاعباً في الملعب
    gsKit_prim_quad(gs, px-4, py+1, px+4, py+1, px-4, py+6, px+4, py+6, 3, shorts);
    gsKit_prim_quad(gs, px-5, py-5, px+5, py-5, px-5, py+1, px+5, py+1, 3, shirt);
    drawCircle(gs, px, py - 8, 3.8f, 4, skin);
}

int main(int argc, char *argv[]) {
    initPads();

    GSGLOBAL *gsGlobal = gsKit_init_global();
    gsGlobal->Mode = GS_MODE_NTSC;
    gsGlobal->Interlace = GS_INTERLACED;
    gsGlobal->Field = GS_FIELD;
    gsGlobal->Width = SCREEN_W;
    gsGlobal->Height = SCREEN_H;

    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC, D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    gsKit_init_screen(gsGlobal);
    gsKit_mode_switch(gsGlobal, GS_ONESHOT);

    Team teams[6] = {
        { GS_SETREG_RGBAQ(0xCE, 0x11, 0x26, 0x80, 0x00), GS_SETREG_RGBAQ(0xFF, 0xFF, 0xFF, 0x80, 0x00), 0.25f }, // مصر
        { GS_SETREG_RGBAQ(0xFF, 0xDF, 0x00, 0x80, 0x00), GS_SETREG_RGBAQ(0x00, 0x27, 0x76, 0x80, 0x00), 0.45f }, // البرازيل
        { GS_SETREG_RGBAQ(0x74, 0xAC, 0xDF, 0x80, 0x00), GS_SETREG_RGBAQ(0x11, 0x11, 0x11, 0x80, 0x00), 0.45f }, // الأرجنتين
        { GS_SETREG_RGBAQ(0x00, 0x23, 0x95, 0x80, 0x00), GS_SETREG_RGBAQ(0xFF, 0xFF, 0xFF, 0x80, 0x00), 0.35f }, // فرنسا
        { GS_SETREG_RGBAQ(0xFF, 0xFF, 0xFF, 0x80, 0x00), GS_SETREG_RGBAQ(0x11, 0x11, 0x11, 0x80, 0x00), 0.35f }, // ألمانيا
        { GS_SETREG_RGBAQ(0x00, 0x66, 0x00, 0x80, 0x00), GS_SETREG_RGBAQ(0xCE, 0x11, 0x26, 0x80, 0x00), 0.25f }  // المغرب
    };

    u64 StadiumDark = GS_SETREG_RGBAQ(0x12, 0x18, 0x24, 0x80, 0x00);
    u64 GrassLight  = GS_SETREG_RGBAQ(0x2E, 0x8B, 0x3C, 0x80, 0x00);
    u64 GrassDark   = GS_SETREG_RGBAQ(0x24, 0x73, 0x30, 0x80, 0x00);
    u64 LineWhite   = GS_SETREG_RGBAQ(0xFF, 0xFF, 0xFF, 0x80, 0x00);
    u64 FloodLight  = GS_SETREG_RGBAQ(0xFF, 0xFF, 0xCC, 0x20, 0x00);
    u64 GoldCol     = GS_SETREG_RGBAQ(0xFF, 0xD7, 0x00, 0x80, 0x00);
    u64 RedCardCol  = GS_SETREG_RGBAQ(0xFF, 0x1E, 0x1E, 0x80, 0x00);
    u64 P1Color     = GS_SETREG_RGBAQ(0x00, 0xA8, 0xFF, 0x80, 0x00);
    u64 P2Color     = GS_SETREG_RGBAQ(0xFF, 0x3B, 0x30, 0x80, 0x00);
    u64 CpuColor    = GS_SETREG_RGBAQ(0x8E, 0x8E, 0x93, 0x80, 0x00);

    enum GameState state = STATE_TITLE;
    enum PlayMode playMode = MODE_P1_VS_CPU;
    enum BallRuleState ruleState = RULE_KICKOFF;

    int settingsRow = 0, halfMinutes = 1, ballStyle = 0;
    int team1Idx = 0, team2Idx = 1;
    int wcMatchNum = 1, groupPoints = 0;

    int score1 = 0, score2 = 0;
    int currentHalf = 1; // 1: شوط أول، 2: شوط ثاني، 3: إضافي أول، 4: إضافي ثاني
    int sideLeft1 = 1;   // تبديل الملاعب بين الشوطين!
    int halfTicks = 0, maxHalfTicks = 2700; // 45 دقيقة كرة قدم

    int goalDanceTimer = 0, scoringTeam = 0;
    int refereeTimer = 0, shownCardColor = 0; // 1 = أصفر، 2 = أحمر
    int lastTouchTeam = 1; // لمعرفة صاحب رمية التماس أو الركنية

