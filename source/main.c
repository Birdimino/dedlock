/*
 * DEADLOCK DS - Occult Noir Lane Shooter for Nintendo DS
 * Built with libnds (devkitARM / BlocksDS compatible)
 *
 * Top Screen:    256x192 16-bit software-rendered action lane (DMA double-buffered)
 * Bottom Screen: Interactive Touchscreen Curiosity Shop, Hero HUD & Lane Radar
 */

#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define SCREEN_W 256
#define SCREEN_H 192
#define LANE_W   768
#define LANE_TOP 28
#define LANE_BOT 168
#define ZIPLINE_Y 96

#define MAX_TROOPERS  16
#define MAX_BULLETS   40
#define MAX_ORBS      20
#define MAX_PARTICLES 32
#define MAX_SFX       4

#define TEAM_PLAYER 0
#define TEAM_ENEMY  1

/* RGB15 helper with alpha bit set */
static inline u16 col15(int r, int g, int b) {
    return (u16)(RGB15(r >> 3, g >> 3, b >> 3) | BIT(15));
}

/* Palette */
static u16 C_BG, C_ROAD, C_CURB, C_LINE, C_ZIP, C_ZIP_GLOW;
static u16 C_TEAL, C_TEAL_DK, C_AMBER, C_AMBER_DK;
static u16 C_WHITE, C_GRAY, C_DARK, C_RED, C_GREEN, C_PURPLE, C_GOLD;

/* Backbuffer in main RAM for tear-free VBlank DMA */
static u16 backbuf[SCREEN_W * SCREEN_H];
static int bg3_id;

/* Simple SFX manager using libnds PSG/Noise */
typedef struct {
    int id;
    int timer;
} SfxSlot;
static SfxSlot sfxSlots[MAX_SFX];

static void sfxInit(void) {
    soundEnable();
    for (int i = 0; i < MAX_SFX; i++) {
        sfxSlots[i].id = -1;
        sfxSlots[i].timer = 0;
    }
}

static void sfxPlayTone(DutyCycle duty, u16 freq, u8 vol, int frames) {
    for (int i = 0; i < MAX_SFX; i++) {
        if (sfxSlots[i].timer <= 0) {
            sfxSlots[i].id = soundPlayPSG(duty, freq, vol, 64);
            sfxSlots[i].timer = frames;
            return;
        }
    }
}

static void sfxPlayBang(u16 freq, u8 vol, int frames) {
    for (int i = 0; i < MAX_SFX; i++) {
        if (sfxSlots[i].timer <= 0) {
            sfxSlots[i].id = soundPlayNoise(freq, vol, 64);
            sfxSlots[i].timer = frames;
            return;
        }
    }
}

static void sfxUpdate(void) {
    for (int i = 0; i < MAX_SFX; i++) {
        if (sfxSlots[i].timer > 0) {
            sfxSlots[i].timer--;
            if (sfxSlots[i].timer == 0 && sfxSlots[i].id >= 0) {
                soundKill(sfxSlots[i].id);
                sfxSlots[i].id = -1;
            }
        }
    }
}

/* Drawing primitives */
static inline void putPx(int x, int y, u16 c) {
    if ((unsigned)x < SCREEN_W && (unsigned)y < SCREEN_H) {
        backbuf[y * SCREEN_W + x] = c;
    }
}

static void fillRect(int x, int y, int w, int h, u16 c) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > SCREEN_W ? SCREEN_W : x + w;
    int y1 = y + h > SCREEN_H ? SCREEN_H : y + h;
    for (int py = y0; py < y1; py++) {
        u16 *row = &backbuf[py * SCREEN_W + x0];
        for (int px = x0; px < x1; px++) {
            *row++ = c;
        }
    }
}

static void drawRectOutline(int x, int y, int w, int h, u16 c) {
    for (int i = 0; i < w; i++) {
        putPx(x + i, y, c);
        putPx(x + i, y + h - 1, c);
    }
    for (int i = 0; i < h; i++) {
        putPx(x, y + i, c);
        putPx(x + w - 1, y + i, c);
    }
}

static void fillCircle(int cx, int cy, int r, u16 c) {
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r2) {
                putPx(cx + dx, cy + dy, c);
            }
        }
    }
}

static void drawLine(int x0, int y0, int x1, int y1, u16 c) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (1) {
        putPx(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Game Entities */
typedef struct {
    const char *name;
    const char *role;
    int maxHp;
    int dmg;
    int fireRate;
    int maxAmmo;
    float speed;
    u16 color;
} HeroDef;

static const HeroDef HEROES[3] = {
    { "WRAITH",   "Card Assassin", 260, 14,  8, 18, 2.2f, 0 },
    { "VOLT",     "Arc Striker",   290, 18, 11, 14, 2.0f, 0 },
    { "GARGOYLE", "Stone Bruiser", 380, 22, 15, 10, 1.7f, 0 }
};

typedef struct {
    const char *name;
    const char *cat;
    int cost;
    int bonusDmg;
    int bonusHp;
    float bonusSpd;
    int bonusAmmo;
    int bought;
} ShopItem;

static ShopItem shopItems[6] = {
    { "Hi-Vel Mag",   "WPN", 250,  6,   0, 0.0f, 4, 0 },
    { "Hollow Point", "WPN", 500, 12,   0, 0.0f, 0, 0 },
    { "Extra Health", "VIT", 250,  0,  90, 0.0f, 0, 0 },
    { "Bullet Armor", "VIT", 500,  0, 160, 0.0f, 0, 0 },
    { "Sprint Boots", "SPR", 300,  0,   0, 0.5f, 0, 0 },
    { "Mystic Burst", "SPR", 550, 10,  40, 0.3f, 2, 0 }
};

typedef struct {
    float x, y;
    float fx, fy;
    int hp, maxHp;
    int ammo, maxAmmo;
    int reloadTimer;
    int fireCd;
    int abilityCd;
    int meleeCd;
    int dashTimer;
    int stamina;
    int staminaTimer;
    int onZipline;
    int souls;
    int kills;
    int deaths;
    int respawnTimer;
    int heroIdx;
    int bonusDmg;
    float bonusSpd;
    int team;
} Hero;

typedef struct {
    int active;
    int team;
    float x, y;
    int hp, maxHp;
    int fireCd;
} Trooper;

typedef struct {
    int active;
    int team;
    float x, y;
    float vx, vy;
    int dmg;
    int life;
    int isAbility;
} Bullet;

typedef struct {
    int active;
    int team; /* team that owns the orb (teal=player, amber=enemy) */
    float x, y;
    int value;
    int life;
} SoulOrb;

typedef struct {
    int active;
    float x, y, vx, vy;
    int life;
    u16 color;
} Particle;

typedef struct {
    int team;
    float x, y;
    int hp, maxHp;
    int isPatron;
    int fireCd;
    float targetX, targetY;
    int laserTimer;
} Structure;

/* Game State */
enum { STATE_TITLE = 0, STATE_PLAY = 1, STATE_WIN = 2, STATE_LOSE = 3 };
static int gameState = STATE_TITLE;
static int selectedHero = 0;
static int frameCount = 0;
static int waveTimer = 60;
static float camX = 0.0f;
static char statusMsg[40] = "Secure TEAL orbs, Deny AMBER!";
static int statusTimer = 180;

static Hero player;
static Hero rival;
static Trooper troopers[MAX_TROOPERS];
static Bullet bullets[MAX_BULLETS];
static SoulOrb orbs[MAX_ORBS];
static Particle particles[MAX_PARTICLES];
static Structure structs[4]; /* 0:P-Patron, 1:P-Guard, 2:E-Guard, 3:E-Patron */

static void setStatus(const char *msg) {
    strncpy(statusMsg, msg, sizeof(statusMsg) - 1);
    statusMsg[sizeof(statusMsg) - 1] = '\0';
    statusTimer = 150;
}

static void spawnParticles(float x, float y, u16 color, int count) {
    for (int n = 0; n < count; n++) {
        for (int i = 0; i < MAX_PARTICLES; i++) {
            if (!particles[i].active) {
                particles[i].active = 1;
                particles[i].x = x;
                particles[i].y = y;
                particles[i].vx = ((rand() % 21) - 10) * 0.25f;
                particles[i].vy = ((rand() % 21) - 10) * 0.25f;
                particles[i].life = 12 + (rand() % 12);
                particles[i].color = color;
                break;
            }
        }
    }
}

static void spawnBullet(int team, float x, float y, float vx, float vy, int dmg, int isAbility) {
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active) {
            bullets[i].active = 1;
            bullets[i].team = team;
            bullets[i].x = x;
            bullets[i].y = y;
            bullets[i].vx = vx;
            bullets[i].vy = vy;
            bullets[i].dmg = dmg;
            bullets[i].life = isAbility ? 45 : 34;
            bullets[i].isAbility = isAbility;
            return;
        }
    }
}

static void spawnOrb(int team, float x, float y, int value) {
    for (int i = 0; i < MAX_ORBS; i++) {
        if (!orbs[i].active) {
            orbs[i].active = 1;
            orbs[i].team = team;
            orbs[i].x = x;
            orbs[i].y = y;
            orbs[i].value = value;
            orbs[i].life = 150;
            return;
        }
    }
}

static void initHero(Hero *h, int team, int heroIdx) {
    memset(h, 0, sizeof(Hero));
    h->team = team;
    h->heroIdx = heroIdx;
    h->x = (team == TEAM_PLAYER) ? 72.0f : (LANE_W - 72.0f);
    h->y = ZIPLINE_Y;
    h->fx = (team == TEAM_PLAYER) ? 1.0f : -1.0f;
    h->fy = 0.0f;
    h->maxHp = HEROES[heroIdx].maxHp;
    h->hp = h->maxHp;
    h->maxAmmo = HEROES[heroIdx].maxAmmo;
    h->ammo = h->maxAmmo;
    h->stamina = 3;
    h->souls = 150;
}

static void startMatch(int heroIdx) {
    for (int i = 0; i < 6; i++) shopItems[i].bought = 0;
    memset(troopers, 0, sizeof(troopers));
    memset(bullets, 0, sizeof(bullets));
    memset(orbs, 0, sizeof(orbs));
    memset(particles, 0, sizeof(particles));

    initHero(&player, TEAM_PLAYER, heroIdx);
    initHero(&rival, TEAM_ENEMY, (heroIdx + 1) % 3);

    structs[0] = (Structure){ TEAM_PLAYER, 36,  ZIPLINE_Y, 900, 900, 1, 0, 0, 0, 0 };
    structs[1] = (Structure){ TEAM_PLAYER, 220, ZIPLINE_Y, 550, 550, 0, 0, 0, 0, 0 };
    structs[2] = (Structure){ TEAM_ENEMY,  LANE_W - 220, ZIPLINE_Y, 550, 550, 0, 0, 0, 0, 0 };
    structs[3] = (Structure){ TEAM_ENEMY,  LANE_W - 36,  ZIPLINE_Y, 900, 900, 1, 0, 0, 0, 0 };

    waveTimer = 45;
    camX = 0.0f;
    gameState = STATE_PLAY;
    setStatus("Push lane! R=Zipline, Tap Shop!");
    sfxPlayTone(DutyCycle_50, 523, 90, 8);
}

static void spawnWave(void) {
    for (int t = 0; t < 2; t++) {
        for (int k = 0; k < 3; k++) {
            for (int i = 0; i < MAX_TROOPERS; i++) {
                if (!troopers[i].active) {
                    troopers[i].active = 1;
                    troopers[i].team = t;
                    troopers[i].x = (t == TEAM_PLAYER) ? (60.0f + k * 14.0f) : (LANE_W - 60.0f - k * 14.0f);
                    troopers[i].y = ZIPLINE_Y - 22.0f + k * 22.0f;
                    troopers[i].maxHp = 65;
                    troopers[i].hp = 65;
                    troopers[i].fireCd = 20 + (rand() % 20);
                    break;
                }
            }
        }
    }
}

static void buyShopItem(int idx) {
    if (idx < 0 || idx >= 6) return;
    ShopItem *it = &shopItems[idx];
    if (it->bought) {
        setStatus("Already owned!");
        return;
    }
    if (player.souls < it->cost) {
        setStatus("Not enough Souls!");
        sfxPlayTone(DutyCycle_25, 180, 80, 6);
        return;
    }
    player.souls -= it->cost;
    it->bought = 1;
    player.bonusDmg += it->bonusDmg;
    player.maxHp += it->bonusHp;
    player.hp += it->bonusHp;
    player.bonusSpd += it->bonusSpd;
    player.maxAmmo += it->bonusAmmo;
    player.ammo = player.maxAmmo;
    setStatus("Purchased Curiosity Item!");
    sfxPlayTone(DutyCycle_50, 880, 100, 8);
}

/* Auto-aim helper: prioritizes nearby Soul Orbs, then closest enemy in range */
static void computeAim(Hero *h, float *outDx, float *outDy) {
    float bestDist = 135.0f * 135.0f;
    float tx = h->x + h->fx * 60.0f;
    float ty = h->y + h->fy * 60.0f;
    int found = 0;

    /* Priority 1: Soul Orbs */
    for (int i = 0; i < MAX_ORBS; i++) {
        if (!orbs[i].active) continue;
        float dx = orbs[i].x - h->x;
        float dy = orbs[i].y - h->y;
        float d2 = dx * dx + dy * dy;
        if (d2 < bestDist) {
            bestDist = d2;
            tx = orbs[i].x;
            ty = orbs[i].y;
            found = 1;
        }
    }
    if (!found) {
        /* Priority 2: Rival hero */
        Hero *opp = (h->team == TEAM_PLAYER) ? &rival : &player;
        if (opp->respawnTimer == 0) {
            float dx = opp->x - h->x;
            float dy = opp->y - h->y;
            float d2 = dx * dx + dy * dy;
            if (d2 < bestDist) {
                bestDist = d2;
                tx = opp->x;
                ty = opp->y;
                found = 1;
            }
        }
        /* Priority 3: Enemy troopers */
        for (int i = 0; i < MAX_TROOPERS; i++) {
            if (!troopers[i].active || troopers[i].team == h->team) continue;
            float dx = troopers[i].x - h->x;
            float dy = troopers[i].y - h->y;
            float d2 = dx * dx + dy * dy;
            if (d2 < bestDist) {
                bestDist = d2;
                tx = troopers[i].x;
                ty = troopers[i].y;
                found = 1;
            }
        }
        /* Priority 4: Enemy structures */
        for (int i = 0; i < 4; i++) {
            if (structs[i].hp <= 0 || structs[i].team == h->team) continue;
            float dx = structs[i].x - h->x;
            float dy = structs[i].y - h->y;
            float d2 = dx * dx + dy * dy;
            if (d2 < bestDist) {
                bestDist = d2;
                tx = structs[i].x;
                ty = structs[i].y;
            }
        }
    }

    float dx = tx - h->x;
    float dy = ty - h->y;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 0.001f) { *outDx = h->fx; *outDy = h->fy; }
    else { *outDx = dx / len; *outDy = dy / len; }
}

static void damageHero(Hero *target, Hero *attacker, int dmg) {
    if (target->respawnTimer > 0) return;
    target->hp -= dmg;
    spawnParticles(target->x, target->y, C_RED, 3);
    if (target->hp <= 0) {
        target->hp = 0;
        target->deaths++;
        target->respawnTimer = 240;
        target->onZipline = 0;
        if (attacker) {
            attacker->kills++;
            attacker->souls += 150;
            spawnOrb(attacker->team, target->x, target->y - 6, 100);
        }
        spawnParticles(target->x, target->y, C_AMBER, 12);
        sfxPlayBang(320, 110, 12);
        if (target->team == TEAM_ENEMY) setStatus("RIVAL ELIMINATED! +150 Souls");
        else setStatus("ELIMINATED! Respawning...");
    }
}

static void performMelee(Hero *h) {
    if (h->meleeCd > 0) return;
    h->meleeCd = 28;
    h->onZipline = 0;
    spawnParticles(h->x + h->fx * 14, h->y + h->fy * 14, C_WHITE, 6);
    sfxPlayBang(700, 90, 5);

    /* Hit enemy troopers - melee kill AUTO-SECURES souls! */
    for (int i = 0; i < MAX_TROOPERS; i++) {
        if (!troopers[i].active || troopers[i].team == h->team) continue;
        float dx = troopers[i].x - h->x;
        float dy = troopers[i].y - h->y;
        if (dx * dx + dy * dy <= 28 * 28) {
            troopers[i].hp -= 45 + h->bonusDmg;
            if (troopers[i].hp <= 0) {
                troopers[i].active = 0;
                h->souls += 75;
                spawnParticles(troopers[i].x, troopers[i].y, C_TEAL, 8);
                if (h->team == TEAM_PLAYER) setStatus("MELEE AUTO-SECURE! +75");
            }
        }
    }
    /* Hit rival hero */
    Hero *opp = (h->team == TEAM_PLAYER) ? &rival : &player;
    if (opp->respawnTimer == 0) {
        float dx = opp->x - h->x;
        float dy = opp->y - h->y;
        if (dx * dx + dy * dy <= 28 * 28) {
            damageHero(opp, h, 42 + h->bonusDmg);
        }
    }
}

static void updateHeroTimers(Hero *h) {
    if (h->respawnTimer > 0) {
        h->respawnTimer--;
        if (h->respawnTimer == 0) {
            h->hp = h->maxHp;
            h->ammo = h->maxAmmo;
            h->x = (h->team == TEAM_PLAYER) ? 68.0f : (LANE_W - 68.0f);
            h->y = ZIPLINE_Y;
        }
        return;
    }
    /* Fountain heal near Patron */
    float baseX = (h->team == TEAM_PLAYER) ? 45.0f : (LANE_W - 45.0f);
    if (fabsf(h->x - baseX) < 42.0f && h->hp < h->maxHp && (frameCount % 6 == 0)) {
        h->hp += 4;
        if (h->hp > h->maxHp) h->hp = h->maxHp;
    }
    if (h->fireCd > 0) h->fireCd--;
    if (h->abilityCd > 0) h->abilityCd--;
    if (h->meleeCd > 0) h->meleeCd--;
    if (h->dashTimer > 0) h->dashTimer--;
    if (h->reloadTimer > 0) {
        h->reloadTimer--;
        if (h->reloadTimer == 0) h->ammo = h->maxAmmo;
    }
    if (h->stamina < 3) {
        h->staminaTimer++;
        if (h->staminaTimer >= 120) {
            h->stamina++;
            h->staminaTimer = 0;
        }
    }
}

static void updatePlayer(u32 keysDown, u32 keysHeld) {
    updateHeroTimers(&player);
    if (player.respawnTimer > 0) return;

    /* Zipline toggle (R) */
    if (keysDown & KEY_R) {
        if (player.onZipline) {
            player.onZipline = 0;
        } else if (fabsf(player.y - ZIPLINE_Y) < 26.0f) {
            player.onZipline = 1;
            player.y = ZIPLINE_Y;
            setStatus("Riding Overhead Zipline!");
            sfxPlayTone(DutyCycle_50, 660, 80, 6);
        }
    }

    float spd = HEROES[player.heroIdx].speed + player.bonusSpd;
    if (player.dashTimer > 0) spd *= 2.4f;

    float mx = 0, my = 0;
    if (keysHeld & KEY_LEFT)  mx -= 1.0f;
    if (keysHeld & KEY_RIGHT) mx += 1.0f;
    if (keysHeld & KEY_UP)    my -= 1.0f;
    if (keysHeld & KEY_DOWN)  my += 1.0f;

    if (player.onZipline) {
        player.y = ZIPLINE_Y;
        float zdir = (mx < 0) ? -1.0f : 1.0f;
        player.x += zdir * 4.4f;
        player.fx = zdir;
        player.fy = 0;
        if (keysDown & (KEY_UP | KEY_DOWN | KEY_B)) player.onZipline = 0;
    } else {
        if (mx != 0 || my != 0) {
            float len = sqrtf(mx * mx + my * my);
            mx /= len; my /= len;
            player.fx = mx; player.fy = my;
            player.x += mx * spd;
            player.y += my * spd;
        }
    }

    if (player.x < 16) player.x = 16;
    if (player.x > LANE_W - 16) player.x = LANE_W - 16;
    if (player.y < LANE_TOP) player.y = LANE_TOP;
    if (player.y > LANE_BOT) player.y = LANE_BOT;

    /* Dash (B) */
    if ((keysDown & KEY_B) && player.stamina > 0 && player.dashTimer == 0) {
        player.stamina--;
        player.dashTimer = 10;
        sfxPlayTone(DutyCycle_25, 320, 75, 5);
    }

    /* Reload (L) */
    if ((keysDown & KEY_L) && player.reloadTimer == 0 && player.ammo < player.maxAmmo) {
        player.reloadTimer = 45;
        setStatus("Reloading...");
    }

    /* Shoot (A) */
    if ((keysHeld & KEY_A) && player.fireCd == 0 && player.reloadTimer == 0) {
        player.onZipline = 0;
        if (player.ammo > 0) {
            float ax, ay;
            computeAim(&player, &ax, &ay);
            player.fx = ax; player.fy = ay;
            spawnBullet(TEAM_PLAYER, player.x + ax * 8, player.y + ay * 8,
                        ax * 5.2f, ay * 5.2f, HEROES[player.heroIdx].dmg + player.bonusDmg, 0);
            player.ammo--;
            player.fireCd = HEROES[player.heroIdx].fireRate;
            sfxPlayTone(DutyCycle_25, 900 + (rand() % 180), 65, 3);
            if (player.ammo == 0) player.reloadTimer = 45;
        }
    }

    /* Ability (X) */
    if ((keysDown & KEY_X) && player.abilityCd == 0) {
        player.onZipline = 0;
        player.abilityCd = 240;
        float ax, ay;
        computeAim(&player, &ax, &ay);
        int dmg = 26 + player.bonusDmg;
        for (int k = -1; k <= 1; k++) {
            float ang = atan2f(ay, ax) + k * 0.22f;
            spawnBullet(TEAM_PLAYER, player.x, player.y, cosf(ang) * 5.5f, sinf(ang) * 5.5f, dmg, 1);
        }
        setStatus("OCCULT ABILITY CAST!");
        sfxPlayTone(DutyCycle_50, 740, 100, 10);
    }

    /* Melee (Y) */
    if (keysDown & KEY_Y) {
        performMelee(&player);
    }
}

static void updateRivalAI(void) {
    updateHeroTimers(&rival);
    if (rival.respawnTimer > 0) return;

    /* Simple AI: retreat if low HP, else push lane and fight */
    float targetX = player.x + 85.0f;
    float targetY = ZIPLINE_Y;
    if (rival.hp < rival.maxHp / 3) {
        targetX = LANE_W - 50.0f;
    } else if (targetX < 180.0f) {
        targetX = 180.0f;
    }

    float dx = targetX - rival.x;
    float dy = targetY - rival.y;
    float dist = sqrtf(dx * dx + dy * dy);
    float spd = HEROES[rival.heroIdx].speed * 0.85f;
    if (dist > 10.0f) {
        rival.x += (dx / dist) * spd;
        rival.y += (dy / dist) * spd;
        rival.fx = dx / dist;
        rival.fy = dy / dist;
    }
    if (rival.x < 16) rival.x = 16;
    if (rival.x > LANE_W - 16) rival.x = LANE_W - 16;

    /* AI Shooting */
    if (rival.fireCd == 0 && rival.reloadTimer == 0) {
        float ax, ay;
        computeAim(&rival, &ax, &ay);
        float pdist = fabsf(player.x - rival.x);
        if (pdist < 160.0f || (frameCount % 30 == 0)) {
            spawnBullet(TEAM_ENEMY, rival.x + ax * 8, rival.y + ay * 8,
                        ax * 4.5f, ay * 4.5f, HEROES[rival.heroIdx].dmg, 0);
            rival.fireCd = HEROES[rival.heroIdx].fireRate + 8;
        }
    }
}

static void updateWorld(void) {
    frameCount++;
    if (statusTimer > 0) statusTimer--;

    waveTimer--;
    if (waveTimer <= 0) {
        spawnWave();
        waveTimer = 420;
    }

    /* Update Troopers */
    for (int i = 0; i < MAX_TROOPERS; i++) {
        Trooper *t = &troopers[i];
        if (!t->active) continue;
        if (t->fireCd > 0) t->fireCd--;

        float dir = (t->team == TEAM_PLAYER) ? 1.0f : -1.0f;
        int engaged = 0;

        /* Find nearest enemy trooper or structure in range */
        for (int j = 0; j < MAX_TROOPERS; j++) {
            if (!troopers[j].active || troopers[j].team == t->team) continue;
            float dx = troopers[j].x - t->x;
            float dy = troopers[j].y - t->y;
            if (dx * dx + dy * dy < 68 * 68) {
                engaged = 1;
                if (t->fireCd == 0) {
                    float d = sqrtf(dx * dx + dy * dy) + 0.01f;
                    spawnBullet(t->team, t->x, t->y, (dx / d) * 3.8f, (dy / d) * 3.8f, 9, 0);
                    t->fireCd = 38;
                }
                break;
            }
        }
        if (!engaged) {
            for (int s = 0; s < 4; s++) {
                if (structs[s].hp <= 0 || structs[s].team == t->team) continue;
                float dx = structs[s].x - t->x;
                float dy = structs[s].y - t->y;
                if (dx * dx + dy * dy < 72 * 72) {
                    engaged = 1;
                    if (t->fireCd == 0) {
                        float d = sqrtf(dx * dx + dy * dy) + 0.01f;
                        spawnBullet(t->team, t->x, t->y, (dx / d) * 3.8f, (dy / d) * 3.8f, 10, 0);
                        t->fireCd = 40;
                    }
                    break;
                }
            }
        }
        if (!engaged) {
            t->x += dir * 0.75f;
        }
    }

    /* Update Structures (Guardians & Patrons) */
    for (int s = 0; s < 4; s++) {
        Structure *st = &structs[s];
        if (st->hp <= 0) continue;
        if (st->fireCd > 0) st->fireCd--;
        if (st->laserTimer > 0) st->laserTimer--;

        if (st->fireCd == 0) {
            /* Target enemy troopers first, then enemy hero */
            int hit = 0;
            for (int i = 0; i < MAX_TROOPERS; i++) {
                if (!troopers[i].active || troopers[i].team == st->team) continue;
                float dx = troopers[i].x - st->x;
                float dy = troopers[i].y - st->y;
                if (dx * dx + dy * dy < 95 * 95) {
                    troopers[i].hp -= 24;
                    st->targetX = troopers[i].x;
                    st->targetY = troopers[i].y;
                    st->laserTimer = 10;
                    st->fireCd = 45;
                    if (troopers[i].hp <= 0) {
                        troopers[i].active = 0;
                        spawnOrb(st->team, troopers[i].x, troopers[i].y - 5, 45);
                    }
                    hit = 1;
                    break;
                }
            }
            if (!hit) {
                Hero *opp = (st->team == TEAM_PLAYER) ? &rival : &player;
                if (opp->respawnTimer == 0) {
                    float dx = opp->x - st->x;
                    float dy = opp->y - st->y;
                    if (dx * dx + dy * dy < 95 * 95) {
                        damageHero(opp, NULL, 22);
                        st->targetX = opp->x;
                        st->targetY = opp->y;
                        st->laserTimer = 10;
                        st->fireCd = 45;
                    }
                }
            }
        }
    }

    /* Update Soul Orbs */
    for (int i = 0; i < MAX_ORBS; i++) {
        if (!orbs[i].active) continue;
        orbs[i].y -= 0.12f;
        orbs[i].life--;
        if (orbs[i].life <= 0) {
            /* Auto-grant to owner if uncontested */
            if (orbs[i].team == TEAM_PLAYER) player.souls += orbs[i].value / 2;
            else rival.souls += orbs[i].value / 2;
            orbs[i].active = 0;
        }
    }

    /* Update Bullets & Collisions */
    for (int i = 0; i < MAX_BULLETS; i++) {
        Bullet *b = &bullets[i];
        if (!b->active) continue;
        b->x += b->vx;
        b->y += b->vy;
        b->life--;
        if (b->life <= 0 || b->x < 0 || b->x > LANE_W) {
            b->active = 0;
            continue;
        }

        /* Hit Soul Orbs (Secure / Deny!) */
        int hit = 0;
        for (int o = 0; o < MAX_ORBS; o++) {
            if (!orbs[o].active) continue;
            float dx = orbs[o].x - b->x;
            float dy = orbs[o].y - b->y;
            if (dx * dx + dy * dy < 11 * 11) {
                if (b->team == TEAM_PLAYER) {
                    player.souls += orbs[o].value;
                    if (orbs[o].team == TEAM_PLAYER) {
                        setStatus("SOUL SECURED! +50");
                        sfxPlayTone(DutyCycle_50, 1046, 95, 6);
                    } else {
                        setStatus("SOUL DENIED! +50");
                        sfxPlayTone(DutyCycle_50, 1318, 105, 8);
                    }
                } else {
                    rival.souls += orbs[o].value;
                }
                spawnParticles(orbs[o].x, orbs[o].y, (b->team == TEAM_PLAYER) ? C_TEAL : C_AMBER, 8);
                orbs[o].active = 0;
                b->active = 0;
                hit = 1;
                break;
            }
        }
        if (hit) continue;

        /* Hit Enemy Troopers */
        for (int t = 0; t < MAX_TROOPERS; t++) {
            if (!troopers[t].active || troopers[t].team == b->team) continue;
            float dx = troopers[t].x - b->x;
            float dy = troopers[t].y - b->y;
            if (dx * dx + dy * dy < 10 * 10) {
                troopers[t].hp -= b->dmg;
                b->active = 0;
                if (troopers[t].hp <= 0) {
                    troopers[t].active = 0;
                    spawnOrb(b->team, troopers[t].x, troopers[t].y - 6, 50);
                    spawnParticles(troopers[t].x, troopers[t].y, C_GOLD, 6);
                }
                hit = 1;
                break;
            }
        }
        if (hit) continue;

        /* Hit Enemy Hero */
        Hero *opp = (b->team == TEAM_PLAYER) ? &rival : &player;
        Hero *atk = (b->team == TEAM_PLAYER) ? &player : &rival;
        if (opp->respawnTimer == 0) {
            float dx = opp->x - b->x;
            float dy = opp->y - b->y;
            if (dx * dx + dy * dy < 12 * 12) {
                damageHero(opp, atk, b->dmg);
                b->active = 0;
                continue;
            }
        }

        /* Hit Enemy Structures */
        for (int s = 0; s < 4; s++) {
            if (structs[s].hp <= 0 || structs[s].team == b->team) continue;
            float dx = structs[s].x - b->x;
            float dy = structs[s].y - b->y;
            if (dx * dx + dy * dy < 18 * 18) {
                structs[s].hp -= b->dmg;
                spawnParticles(b->x, b->y, C_AMBER, 4);
                b->active = 0;
                if (structs[s].hp <= 0) {
                    structs[s].hp = 0;
                    spawnParticles(structs[s].x, structs[s].y, C_GOLD, 16);
                    sfxPlayBang(220, 120, 16);
                    if (structs[s].isPatron) {
                        gameState = (structs[s].team == TEAM_ENEMY) ? STATE_WIN : STATE_LOSE;
                    } else {
                        setStatus(structs[s].team == TEAM_ENEMY ? "ENEMY GUARDIAN DESTROYED!" : "ALLY GUARDIAN LOST!");
                    }
                }
                break;
            }
        }
    }

    /* Update Particles */
    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (!particles[i].active) continue;
        particles[i].x += particles[i].vx;
        particles[i].y += particles[i].vy;
        particles[i].life--;
        if (particles[i].life <= 0) particles[i].active = 0;
    }

    /* Smooth Camera */
    float desiredCam = player.x - SCREEN_W * 0.45f;
    if (desiredCam < 0) desiredCam = 0;
    if (desiredCam > LANE_W - SCREEN_W) desiredCam = LANE_W - SCREEN_W;
    camX += (desiredCam - camX) * 0.15f;
}

static void renderTopScreen(void) {
    /* Occult noir street background */
    fillRect(0, 0, SCREEN_W, SCREEN_H, C_BG);

    if (gameState == STATE_TITLE) {
        /* Stylized DS Title Splash on Top Screen */
        fillRect(16, 20, 224, 152, C_DARK);
        drawRectOutline(16, 20, 224, 152, C_TEAL);
        drawRectOutline(20, 24, 216, 144, C_AMBER);
        /* Decorative Occult Emblem */
        fillCircle(128, 76, 30, C_TEAL_DK);
        fillCircle(128, 76, 22, C_DARK);
        fillCircle(128, 76, 12, C_AMBER);
        drawLine(64, 76, 192, 76, C_TEAL);
        drawLine(128, 34, 128, 118, C_TEAL);
        /* Hero silhouette bar */
        for (int i = 0; i < 3; i++) {
            int bx = 56 + i * 56;
            u16 border = (i == selectedHero) ? C_GOLD : C_GRAY;
            fillRect(bx, 124, 36, 32, C_ROAD);
            drawRectOutline(bx, 124, 36, 32, border);
            fillCircle(bx + 18, 140, 8, (i == 0) ? C_PURPLE : (i == 1 ? C_TEAL : C_AMBER));
        }
        return;
    }

    int cx = (int)camX;

    /* Cobblestone lane & curbs */
    fillRect(0, LANE_TOP - 6, SCREEN_W, (LANE_BOT - LANE_TOP) + 12, C_CURB);
    fillRect(0, LANE_TOP, SCREEN_W, LANE_BOT - LANE_TOP, C_ROAD);

    /* Dashed lane markings & occult street lamps */
    for (int wx = 0; wx < LANE_W; wx += 32) {
        int sx = wx - cx;
        if (sx >= -16 && sx < SCREEN_W) {
            fillRect(sx, ZIPLINE_Y - 1, 14, 2, C_LINE);
            fillCircle(sx + 6, LANE_TOP - 12, 3, C_AMBER_DK);
            fillCircle(sx + 6, LANE_BOT + 12, 3, C_TEAL_DK);
        }
    }

    /* Overhead Zipline rail */
    fillRect(0, ZIPLINE_Y - 16, SCREEN_W, 2, C_ZIP);
    if ((frameCount / 6) % 2 == 0) {
        for (int wx = (frameCount * 2) % 32; wx < LANE_W; wx += 32) {
            int sx = wx - cx;
            if (sx >= 0 && sx < SCREEN_W - 4) fillRect(sx, ZIPLINE_Y - 16, 4, 2, C_ZIP_GLOW);
        }
    }

    /* Structures (Guardians & Patrons) */
    for (int s = 0; s < 4; s++) {
        Structure *st = &structs[s];
        if (st->hp <= 0) continue;
        int sx = (int)st->x - cx;
        int sy = (int)st->y;
        if (sx < -24 || sx > SCREEN_W + 24) continue;
        u16 mainC = (st->team == TEAM_PLAYER) ? C_TEAL : C_AMBER;
        u16 darkC = (st->team == TEAM_PLAYER) ? C_TEAL_DK : C_AMBER_DK;
        int rad = st->isPatron ? 16 : 11;
        fillCircle(sx, sy, rad, darkC);
        fillCircle(sx, sy, rad - 4, mainC);
        /* HP Bar */
        int bw = st->isPatron ? 32 : 24;
        int fill = (st->hp * bw) / st->maxHp;
        fillRect(sx - bw / 2, sy - rad - 7, bw, 4, C_DARK);
        fillRect(sx - bw / 2, sy - rad - 7, fill, 4, mainC);
        /* Laser telegraph */
        if (st->laserTimer > 0) {
            drawLine(sx, sy, (int)st->targetX - cx, (int)st->targetY, C_WHITE);
        }
    }

    /* Troopers */
    for (int i = 0; i < MAX_TROOPERS; i++) {
        if (!troopers[i].active) continue;
        int sx = (int)troopers[i].x - cx;
        int sy = (int)troopers[i].y;
        if (sx < -8 || sx > SCREEN_W + 8) continue;
        u16 c = (troopers[i].team == TEAM_PLAYER) ? C_TEAL : C_AMBER;
        fillRect(sx - 4, sy - 4, 8, 8, c);
        drawRectOutline(sx - 4, sy - 4, 8, 8, C_DARK);
        int fill = (troopers[i].hp * 10) / troopers[i].maxHp;
        fillRect(sx - 5, sy - 8, 10, 2, C_DARK);
        fillRect(sx - 5, sy - 8, fill, 2, C_GREEN);
    }

    /* Rival Hero */
    if (rival.respawnTimer == 0) {
        int sx = (int)rival.x - cx;
        int sy = (int)rival.y;
        if (sx >= -12 && sx <= SCREEN_W + 12) {
            fillCircle(sx, sy, 8, C_AMBER_DK);
            fillCircle(sx, sy, 5, C_AMBER);
            int fill = (rival.hp * 18) / rival.maxHp;
            fillRect(sx - 9, sy - 13, 18, 3, C_DARK);
            fillRect(sx - 9, sy - 13, fill, 3, C_RED);
        }
    }

    /* Player Hero */
    if (player.respawnTimer == 0) {
        int sx = (int)player.x - cx;
        int sy = (int)player.y;
        if (player.onZipline) {
            drawLine(sx, sy - 16, sx, sy, C_ZIP_GLOW);
        }
        u16 hc = (player.heroIdx == 0) ? C_PURPLE : (player.heroIdx == 1 ? C_TEAL : C_GOLD);
        fillCircle(sx, sy, 8, C_WHITE);
        fillCircle(sx, sy, 6, hc);
        /* Facing indicator */
        putPx(sx + (int)(player.fx * 9), sy + (int)(player.fy * 9), C_GOLD);
        int fill = (player.hp * 20) / player.maxHp;
        fillRect(sx - 10, sy - 14, 20, 3, C_DARK);
        fillRect(sx - 10, sy - 14, fill, 3, C_GREEN);
    }

    /* Soul Orbs (Floating!) */
    for (int i = 0; i < MAX_ORBS; i++) {
        if (!orbs[i].active) continue;
        int sx = (int)orbs[i].x - cx;
        int sy = (int)orbs[i].y;
        if (sx < -8 || sx > SCREEN_W + 8) continue;
        u16 oc = (orbs[i].team == TEAM_PLAYER) ? C_TEAL : C_AMBER;
        fillCircle(sx, sy, 5, oc);
        fillCircle(sx, sy, 2, C_WHITE);
    }

    /* Bullets */
    for (int i = 0; i < MAX_BULLETS; i++) {
        if (!bullets[i].active) continue;
        int sx = (int)bullets[i].x - cx;
        int sy = (int)bullets[i].y;
        if (sx < -4 || sx > SCREEN_W + 4) continue;
        u16 bc = bullets[i].isAbility ? C_PURPLE : ((bullets[i].team == TEAM_PLAYER) ? C_TEAL : C_AMBER);
        fillRect(sx - 2, sy - 2, bullets[i].isAbility ? 5 : 4, bullets[i].isAbility ? 5 : 4, bc);
    }

    /* Particles */
    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (!particles[i].active) continue;
        putPx((int)particles[i].x - cx, (int)particles[i].y, particles[i].color);
    }

    /* Top HUD strip: Patron HP bars */
    fillRect(0, 0, SCREEN_W, 12, C_DARK);
    int pFill = (structs[0].hp * 90) / structs[0].maxHp;
    int eFill = (structs[3].hp * 90) / structs[3].maxHp;
    fillRect(6, 3, 90, 6, C_GRAY);
    fillRect(6, 3, pFill, 6, C_TEAL);
    fillRect(SCREEN_W - 96, 3, 90, 6, C_GRAY);
    fillRect(SCREEN_W - 96 + (90 - eFill), 3, eFill, 6, C_AMBER);
}

static void renderBottomScreen(void) {
    consoleClear();
    if (gameState == STATE_TITLE) {
        iprintf("\x1b[1;7H=== DEADLOCK DS ===\n");
        iprintf("\x1b[3;3HOccult Noir Lane Shooter\n");
        iprintf("\x1b[5;2HSelect Hero (LEFT/RIGHT):\n");
        for (int i = 0; i < 3; i++) {
            iprintf("\x1b[%d;3H%s %-9s HP:%d DMG:%d\n",
                    7 + i * 2, (i == selectedHero) ? ">>" : "  ",
                    HEROES[i].name, HEROES[i].maxHp, HEROES[i].dmg);
        }
        iprintf("\x1b[14;2HControls:\n");
        iprintf("\x1b[15;2HD-Pad:Move  A:Shoot  B:Dash\n");
        iprintf("\x1b[16;2HX:Ability   Y:Melee  L:Reload\n");
        iprintf("\x1b[17;2HR:Zipline   Stylus:Buy Shop\n");
        iprintf("\x1b[20;4HPress [START] or [A]!\n");
        return;
    }

    if (gameState == STATE_WIN || gameState == STATE_LOSE) {
        iprintf("\x1b[5;7H%s\n", (gameState == STATE_WIN) ? "*** VICTORY ***" : "*** DEFEAT ***");
        iprintf("\x1b[8;4HHero:   %s\n", HEROES[player.heroIdx].name);
        iprintf("\x1b[10;4HSouls:  %d\n", player.souls);
        iprintf("\x1b[12;4HK / D:  %d / %d\n", player.kills, player.deaths);
        iprintf("\x1b[16;3HPress [START] to play again\n");
        return;
    }

    /* Live Hero HUD */
    iprintf("\x1b[0;0H%-8s HP:%3d/%3d  SOULS:%4d",
            HEROES[player.heroIdx].name, player.hp, player.maxHp, player.souls);
    iprintf("\x1b[1;0HAMMO:%2d/%2d  STAM:%d/3  AB:%s",
            player.ammo, player.maxAmmo, player.stamina,
            (player.abilityCd == 0) ? "RDY" : "CD ");

    /* Tactical Lane Radar Bar */
    char radar[29];
    memset(radar, '-', 28);
    radar[28] = '\0';
    if (structs[0].hp > 0) radar[0] = 'P';
    if (structs[1].hp > 0) radar[8] = 'G';
    if (structs[2].hp > 0) radar[19] = 'g';
    if (structs[3].hp > 0) radar[27] = 'p';
    int px = (int)((player.x / LANE_W) * 27.0f);
    int rx = (int)((rival.x / LANE_W) * 27.0f);
    if (rx >= 0 && rx < 28 && rival.respawnTimer == 0) radar[rx] = 'E';
    if (px >= 0 && px < 28 && player.respawnTimer == 0) radar[px] = '@';
    iprintf("\x1b[3;0HLANE:[%s]", radar);

    /* Status Ticker */
    iprintf("\x1b[5;0H> %-29s", statusMsg);

    /* Touchscreen Curiosity Shop (rows 7..18, 2 rows per item for easy stylus tap) */
    iprintf("\x1b[7;0H--- CURIOSITY SHOP (TAP) ---");
    for (int i = 0; i < 6; i++) {
        int row = 9 + i * 2;
        if (shopItems[i].bought) {
            iprintf("\x1b[%d;0H[%s] %-13s [OWNED]", row, shopItems[i].cat, shopItems[i].name);
        } else {
            iprintf("\x1b[%d;0H[%s] %-13s %3d S", row, shopItems[i].cat, shopItems[i].name, shopItems[i].cost);
        }
    }
    iprintf("\x1b[22;0HK:%d D:%d | R:Zip Y:Melee X:Abil", player.kills, player.deaths);
}

int main(void) {
    /* Initialize Colors */
    C_BG       = col15(14, 16, 24);
    C_ROAD     = col15(28, 30, 40);
    C_CURB     = col15(48, 50, 62);
    C_LINE     = col15(82, 74, 58);
    C_ZIP      = col15(95, 110, 130);
    C_ZIP_GLOW = col15(140, 240, 230);
    C_TEAL     = col15(40, 225, 200);
    C_TEAL_DK  = col15(16, 96, 88);
    C_AMBER    = col15(240, 145, 40);
    C_AMBER_DK = col15(120, 64, 18);
    C_WHITE    = col15(245, 245, 250);
    C_GRAY     = col15(90, 92, 105);
    C_DARK     = col15(10, 12, 18);
    C_RED      = col15(235, 65, 65);
    C_GREEN    = col15(70, 230, 110);
    C_PURPLE   = col15(190, 95, 245);
    C_GOLD     = col15(250, 215, 70);

    /* Top Screen: 16-bit 256x256 bitmap background */
    videoSetMode(MODE_5_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    bg3_id = bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);

    /* Bottom Screen: Sub console for interactive HUD & Shop */
    consoleDemoInit();
    sfxInit();

    int uiRefresh = 0;

    while (1) {
        scanKeys();
        u32 kd = keysDown();
        u32 kh = keysHeld();
        touchPosition touch;
        touchRead(&touch);

        if (gameState == STATE_TITLE) {
            if (kd & KEY_LEFT)  { selectedHero = (selectedHero + 2) % 3; uiRefresh = 1; }
            if (kd & KEY_RIGHT) { selectedHero = (selectedHero + 1) % 3; uiRefresh = 1; }
            if (kd & (KEY_START | KEY_A)) {
                startMatch(selectedHero);
                uiRefresh = 1;
            }
        } else if (gameState == STATE_PLAY) {
            updatePlayer(kd, kh);
            updateRivalAI();
            updateWorld();

            /* Stylus tap on Curiosity Shop rows (rows 9..20 -> y = 72..168) */
            if (kd & KEY_TOUCH) {
                int row = touch.py / 8;
                if (row >= 9 && row <= 20) {
                    int idx = (row - 9) / 2;
                    buyShopItem(idx);
                    uiRefresh = 1;
                }
            }
            if ((frameCount % 6) == 0) uiRefresh = 1;
        } else {
            if (kd & (KEY_START | KEY_A)) {
                gameState = STATE_TITLE;
                uiRefresh = 1;
            }
        }

        sfxUpdate();
        renderTopScreen();

        /* Flush backbuffer & DMA to VRAM during VBlank */
        DC_FlushRange(backbuf, sizeof(backbuf));
        swiWaitForVBlank();
        dmaCopy(backbuf, bgGetGfxPtr(bg3_id), sizeof(backbuf));

        if (uiRefresh || frameCount == 1) {
            renderBottomScreen();
            uiRefresh = 0;
        }
    }
    return 0;
}
