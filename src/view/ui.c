#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "cjk_glyphs.inc"

static const Uint8 letters[26][7] = {
    {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {14,17,16,16,16,17,14},
    {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
    {14,17,16,23,17,17,15}, {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14},
    {7,2,2,2,18,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17}, {17,25,21,19,17,17,17}, {14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4}, {17,17,17,21,21,21,10}, {17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31}
};
static const Uint8 digits[10][7] = {
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14}, {14,17,17,15,1,1,14}
};
static const SDL_Color ink = {18, 28, 25, 255};
static const SDL_Color panel = {24, 40, 34, 247};
static const SDL_Color edge = {92, 111, 80, 255};
static const SDL_Color white = {251, 240, 203, 255};
static const SDL_Color muted = {166, 181, 145, 255};
static const SDL_Color gold = {245, 188, 99, 255};
static const SDL_Color green = {146, 212, 135, 255};
static const SDL_Color red = {248, 124, 101, 255};
static const SDL_Color copper = {224, 143, 105, 255};
static bool missing_glyph;

bool ui_font_complete(void) { return !missing_glyph; }

static const char *tr(SceneLanguage language, const char *zh, const char *en)
{
    return language == SCENE_ZH ? zh : en;
}

static void rect(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color c)
{
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_Rect box = {x, y, w, h};
    SDL_RenderFillRect(r, &box);
}

static Uint8 row_bits(Uint32 ch, int row)
{
    if (ch >= 'A' && ch <= 'Z') return letters[ch - 'A'][row];
    if (ch >= '0' && ch <= '9') return digits[ch - '0'][row];
    switch (ch) {
    case ':': return row == 2 || row == 5 ? 4 : 0;
    case '.': return row == 6 ? 4 : 0;
    case '-': return row == 3 ? 14 : 0;
    case '+': return row == 3 ? 14 : row == 2 || row == 4 ? 4 : 0;
    case '/': return (Uint8)(1u << (row * 5 / 7));
    case '!': return row != 5 ? 4 : 0;
    case '%': {
        static const Uint8 percent[7] = {24,25,2,4,8,19,3};
        return percent[row];
    }
    default: return 0;
    }
}

static Uint32 next_utf8(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    Uint32 code = *p++;
    unsigned more = 0;
    if (code >= 0xc2 && code <= 0xdf) { more = 1; code &= 31; }
    else if (code >= 0xe0 && code <= 0xef) { more = 2; code &= 15; }
    else if (code >= 0xf0 && code <= 0xf4) { more = 3; code &= 7; }
    else if (code >= 0x80) code = 0xfffd;
    while (more--) {
        if ((*p & 0xc0) != 0x80) { code = 0xfffd; break; }
        code = (code << 6) | (*p++ & 63);
    }
    *s = (const char *)p;
    return code;
}

static int advance(Uint32 code, int scale) { return (code < 128 ? 6 : 9) * scale; }

static int text_width(const char *s, int scale)
{
    int width = 0;
    while (*s) width += advance(next_utf8(&s), scale);
    return width > 0 ? width - scale : 0;
}

static int glyph_compare(const void *key, const void *entry)
{
    Uint32 wanted = *(const Uint32 *)key, found = ((const CjkGlyph *)entry)->code;
    return wanted < found ? -1 : wanted > found;
}

static SDL_Rect pixel_rect(int left, int top, int right, int bottom)
{
    return (SDL_Rect){left, top, right - left, bottom - top};
}

static void text(SDL_Renderer *r, int x, int y, const char *s, int scale, SDL_Color c)
{
    float sx, sy;
    SDL_RenderGetScale(r, &sx, &sy);
    SDL_RenderSetScale(r, 1, 1);
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_Rect pixels[1024];
    int count = 0, ascii_y[8], cjk_y[17];
    bool have_ascii_y = false, have_cjk_y = false;
    const float cell = scale * .5f;
    while (*s) {
        Uint32 code = next_utf8(&s);
        /* Reserve one entire glyph: 5x7 pixels, or at most eight runs per CJK row. */
        if (count + (code < 128 ? 35 : 128) > (int)SDL_arraysize(pixels)) {
            SDL_RenderFillRects(r, pixels, count);
            count = 0;
        }
        if (code < 128) {
            if (code != ' ') {
                int xs[6];
                for (int col = 0; col <= 5; ++col) xs[col] = (int)lroundf((x + col * scale) * sx);
                if (!have_ascii_y) {
                    for (int row = 0; row <= 7; ++row) ascii_y[row] = (int)lroundf((y + row * scale) * sy);
                    have_ascii_y = true;
                }
                for (int row = 0; row < 7; ++row) {
                    Uint8 bits = row_bits(code, row);
                    for (int col = 0; col < 5; ++col) {
                        if (bits & (16 >> col)) pixels[count++] = pixel_rect(xs[col], ascii_y[row], xs[col + 1], ascii_y[row + 1]);
                    }
                }
            }
        } else {
            const CjkGlyph *glyph = bsearch(&code, cjk_glyphs, SDL_arraysize(cjk_glyphs), sizeof *glyph, glyph_compare);
            if (!glyph) {
                missing_glyph = true;
                if (count) SDL_RenderFillRects(r, pixels, count);
                count = 0;
                SDL_Rect box = pixel_rect((int)lroundf((x + scale) * sx), (int)lroundf(y * sy),
                    (int)lroundf((x + 7 * scale) * sx), (int)lroundf((y + 7 * scale) * sy));
                SDL_RenderDrawRect(r, &box);
            } else {
                int xs[17];
                for (int col = 0; col <= 16; ++col) xs[col] = (int)lroundf((x + col * cell) * sx);
                if (!have_cjk_y) {
                    for (int row = 0; row <= 16; ++row) cjk_y[row] = (int)lroundf((y + (row - 1) * cell) * sy);
                    have_cjk_y = true;
                }
                for (int row = 0; row < 16; ++row) {
                    Uint16 bits = glyph->rows[row];
                    for (int col = 0; col < 16;) {
                        int start = col++;
                        if (!(bits & (0x8000u >> start))) continue;
                        while (col < 16 && (bits & (0x8000u >> col))) ++col;
                        pixels[count++] = pixel_rect(xs[start], cjk_y[row], xs[col], cjk_y[row + 1]);
                    }
                }
            }
        }
        x += advance(code, scale);
    }
    if (count) SDL_RenderFillRects(r, pixels, count);
    SDL_RenderSetScale(r, sx, sy);
}

static void centered(SDL_Renderer *r, int x, int y, const char *s, int scale, SDL_Color c)
{
    text(r, x - text_width(s, scale) / 2, y, s, scale, c);
}

static void card(SDL_Renderer *r, int x, int y, int w, int h, SDL_Color accent)
{
    rect(r, x + 4, y + 6, w, h, (SDL_Color){12, 22, 18, 135});
    rect(r, x, y, w, h, edge);
    rect(r, x + 1, y + 1, w - 2, h - 2, panel);
    rect(r, x, y, 3, h, accent);
}

static void meter(SDL_Renderer *r, int x, int y, int w, int h, float progress, SDL_Color c)
{
    int filled = (int)(w * fmaxf(0, fminf(1, progress)));
    rect(r, x, y, w, h, ink);
    rect(r, x, y, filled, h, c);
    if (filled > 0) rect(r, x, y, filled, 2, (SDL_Color){255, 250, 208, 65});
}

void ui_marker(SDL_Renderer *r, int x, int y, const char *label, SDL_Color accent, float progress)
{
    int width = text_width(label, 2) + 18;
    x = SDL_min(VIEW_WIDTH - width / 2 - 5, SDL_max(width / 2 + 5, x));
    rect(r, x - width / 2, y, width, 25, (SDL_Color){15, 26, 22, 225});
    centered(r, x, y + 5, label, 2, accent);
    if (progress >= 0) meter(r, x - width / 2, y + 23, width, 3, progress, accent);
}

static const SDL_Color teal = {133, 224, 196, 255};
enum { UI_CENTER = VIEW_WIDTH / 2, DOCK_TOP = VIEW_HEIGHT - 54, NOTICE_Y = DOCK_TOP - 34 };

typedef struct {
    const char *move, *dash, *combo, *pause, *restart, *language, *confirm, *resume;
} Keymap;

static const Keymap keyboard = {"WASD / ARROWS", "SPACE", "ENTER", "ESC", "R", "F2", "ENTER", "ENTER"};
static const Keymap xbox = {"L STICK / D-PAD", "A", "X", "START", "BACK", "Y", "A", "A / START"};

static SDL_Color impact_text(char *buf, size_t size, const Impact *impact, SceneLanguage l)
{
    if (impact->kind == IMPACT_COUNTER) {
        const char *label = impact->tree ? tr(l,"撞树破绽","TREE STAGGER") : tr(l,"撞石破绽","ROCK STAGGER");
        if (impact->weight_loss >= .05f)
            snprintf(buf, size, tr(l,"%s -%.1f 斤","%s -%.1f JIN"), label, impact->weight_loss);
        else snprintf(buf, size, "%s", label);
        return teal;
    }
    if (impact->kind == IMPACT_WALL) {
        snprintf(buf, size, "%s", tr(l,"撞上障碍","OBSTACLE HIT"));
        return copper;
    }
    if (impact->kind == IMPACT_BREAK) {
        snprintf(buf, size, "%s", impact->tree ? tr(l,"撞碎树木","TREE SHATTERED") : tr(l,"撞碎石头","ROCK SHATTERED"));
        return gold;
    }
    if (impact->opening_hit) {
        snprintf(buf, size, tr(l,"破绽 %u/%u -%.1f 体力","OPEN %u/%u -%.1f STAM"),
            impact->opening_hit, (unsigned)OPENING_HIT_LIMIT, impact->energy_loss);
        return impact->opening_hit >= 5 ? gold : teal;
    }
    if (impact->kind == IMPACT_MELEE) {
        snprintf(buf, size, tr(l,"近身顶击 %u/2 -%.1f 体力","TUSK %u/2 -%.1f STAMINA"), impact->combo, impact->energy_loss);
        return red;
    }
    if (impact->kind == IMPACT_COMBO || (impact->kind == IMPACT_DIVINE && impact->combo)) {
        const char *label = impact->kind == IMPACT_DIVINE ? tr(l,"猪王连击","ROYAL") : tr(l,"连击","COMBO");
        snprintf(buf, size, tr(l,"%s X%u -%.1f 体力","%s X%u -%.1f STAMINA"), label, impact->combo, impact->energy_loss);
        return impact->kind == IMPACT_DIVINE ? gold : teal;
    }
    bool graze = impact->kind == IMPACT_GRAZE, divine = impact->kind == IMPACT_DIVINE;
    const char *label = divine ? tr(l,"猪王冲撞","ROYAL RAM") : graze ? tr(l,"擦碰","GRAZE") : tr(l,"重撞","HEAVY HIT");
    snprintf(buf, size, graze ? tr(l,"%s -%.2f 体力","%s -%.2f STAMINA") : tr(l,"%s -%.1f 体力","%s -%.1f STAMINA"),
        label, impact->energy_loss);
    return graze || divine ? gold : red;
}

void ui_impact_marker(SDL_Renderer *r, int x, int y, const Impact *impact, SceneLanguage l)
{
    if (impact->time <= 0 || impact->kind == IMPACT_NONE) return;
    char label[96];
    SDL_Color accent = impact_text(label, sizeof label, impact, l);
    int lift = (int)lroundf(12 * (1 - impact->time / IMPACT_NOTICE_TIME));
    y = SDL_min(NOTICE_Y - 28, SDL_max(182, y - lift));
    ui_marker(r, x, y, label, accent, -1);
}

static void meter_loss(SDL_Renderer *r, int x, int y, int w, int h, float start, float lost, float time, SDL_Color tone)
{
    if (time <= 0 || lost <= 0) return;
    int first = (int)(w * fminf(1, start));
    int end = (int)(w * fminf(1, start + lost));
    tone.a = (Uint8)(190 * fminf(1, time * 3));
    if (end > first) rect(r, x + first, y, end - first, h, tone);
}

enum { HUD_CARD_WIDTH = 338, HUD_CARD_MARGIN = 28, HUD_CARD_PADDING = 17 };

/* The lower player-card row is independent of enemy warnings in the centre. */
static void bush_status(SDL_Renderer *r, int left, int y, int width, const Game *g, SceneLanguage l)
{
    char line[80];
    SDL_Color tone = green;
    float progress = -1;
    if (g->bush_index >= 0 && game_bush_exposed(g)) {
        snprintf(line, sizeof line, "%s", g->bush_rest_awarded ? tr(l,"喘息完成 / 已被发现","RESTED / SPOTTED") :
            tr(l,"已被发现 / 离开灌木","SPOTTED / LEAVE BUSH"));
        tone = copper;
    } else if (game_player_hidden(g)) {
        progress = g->bush_rest_time / BUSH_MAX_TIME;
        if (g->time >= OVERTIME_START) snprintf(line, sizeof line, "%s", tr(l,"隐蔽中 / 加时不回体力","HIDDEN / NO HEALING"));
        else snprintf(line, sizeof line, tr(l,"隐蔽 / 喘息 %.1f 秒","HIDDEN / REST %.1f S"), g->bush_rest_time);
    } else if (g->bush_cooldown > 0) {
        snprintf(line, sizeof line, tr(l,"灌木冷却 %.1f 秒","BUSH COOLDOWN %.1f S"), g->bush_cooldown);
        tone = muted;
    } else if (g->bush_index >= 0) {
        snprintf(line, sizeof line, "%s", tr(l,"灌木 / 停稳后隐蔽","BUSH / STOP TO HIDE"));
    } else return;
    rect(r, left, y, width, 21, ink);
    centered(r, left + width / 2, y + 3, line, 2, tone);
    if (progress >= 0) meter(r, left, y + 19, width, 2, progress, tone);
}

static void pig_card(SDL_Renderer *r, int x, int y, const Game *g, bool boss, SceneLanguage l, const char *ring_rule)
{
    char buf[96];
    const int left = x + HUD_CARD_PADDING, bar = HUD_CARD_WIDTH - 2 * HUD_CARD_PADDING, right = left + bar;
    const bool king = !boss && g->ascended;
    const bool raging = boss && g->phase == GAME_RUNNING && g->boss_rage_left > 0;
    const SDL_Color accent = raging ? red : boss ? copper : gold;
    const Pig *pig = boss ? &g->boss : &g->player;
    const Impact *hit = &pig->impact;
    const float weight = boss ? g->boss_weight : g->weight;
    const float capacity = game_max_energy(weight);
    const float max_weight = boss ? BOSS_MAX_WEIGHT : GOAL_WEIGHT;
    const float pending = boss ? g->boss_pending : g->pending;
    const bool outer = !king && g->phase == GAME_RUNNING && game_in_outer_ring(pig->pos);
    const bool unsafe = !king && !game_dash_safe(pig->energy);
    const bool low = !king && pig->energy <= LOW_ENERGY, critical = !king && pig->energy < DASH_COST;
    const bool open = !king && pig->counter_window > 0;
    card(r, x, y + 22, HUD_CARD_WIDTH, 154, !boss && critical ? red : accent);
    if (raging) {
        snprintf(buf, sizeof buf, tr(l,"二阶段 暴怒 %d秒","P2 RAGE %dS"), (int)ceilf(g->boss_rage_left));
        text(r, left, y + 32, buf, 2, red);
    } else text(r, left, y + 32, boss ? tr(l,"对手","RIVAL") : king ? tr(l,"猪王","BOAR KING") : tr(l,"主角","PLAYER"), 2, accent);
    const char *status = NULL;
    SDL_Color status_tone = muted;
    if (king) {
        status = tr(l,"无敌","INVULNERABLE");
        status_tone = gold;
    } else if (open) {
        snprintf(buf, sizeof buf, tr(l,"破绽 %.1f 秒","OPEN %.1f S"), pig->counter_window);
        status = buf;
        status_tone = boss ? teal : red;
    } else if (pig->stun > 0) {
        status = tr(l,"硬直中","STAGGERED");
        status_tone = copper;
    } else if (pig->dash_cooldown > 0) {
        snprintf(buf, sizeof buf, raging ? tr(l,"冷却 %.1f 秒","CD %.1f S") : tr(l,"冲刺冷却 %.1f 秒","DASH COOLDOWN %.1f S"), pig->dash_cooldown);
        status = buf;
    } else if (!boss) {
        status = critical ? tr(l,"体力告急 / 无法冲刺","CRITICAL / NO DASH") :
            unsafe ? tr(l,"体力不足 / 无法冲刺","LOW / NO DASH") : tr(l,"可以冲刺","CHARGE READY");
        status_tone = critical ? red : unsafe ? gold : muted;
    }
    if (status) text(r, right - text_width(status, 2), y + 32, status, 2, status_tone);
    if (open) meter(r, left, y + 51, bar, 3, pig->counter_window / TERRAIN_OPENING_TIME, status_tone);
    else rect(r, left, y + 51, bar, 1, edge);

    text(r, left, y + 57, tr(l,"体重","WEIGHT"), 2, muted);
    snprintf(buf, sizeof buf, tr(l,"%d 斤","%d JIN"), (int)weight);
    text(r, right - text_width(buf, 2), y + 57, buf, 2, white);
    meter(r, left, y + 77, bar, 7, weight / max_weight, accent);
    if (pending > 0) {
        int filled = (int)(bar * fminf(1, weight / max_weight));
        int total = (int)(bar * fminf(1, (weight + pending) / max_weight));
        if (total > filled) rect(r, left + filled, y + 77, total - filled, 7, green);
    }

    meter_loss(r, left, y + 77, bar, 7, weight / max_weight, hit->weight_loss / max_weight, hit->time, teal);

    const char *stamina_label = tr(l,"体力","STAMINA");
    SDL_Color stamina = critical ? red : low ? gold : green;
    text(r, left, y + 93, stamina_label, 2, low ? stamina : muted);
    int shown = pig->energy > 0 ? SDL_max(1, (int)pig->energy) : 0;
    snprintf(buf, sizeof buf, "%d / %d", shown, (int)capacity);
    const int value_x = right - text_width(buf, 2);
    text(r, value_x, y + 93, buf, 2, low ? stamina : white);
    int stamina_center = (left + text_width(stamina_label, 2) + value_x) / 2;
    if (king) centered(r, stamina_center, y + 93, tr(l,"体力锁定","NO COST"), 2, gold);
    else if (pig->dash_notice > 0) {
        snprintf(buf, sizeof buf, tr(l,"冲刺 -%.0f","DASH -%.0f"), pig->dash_spent);
        centered(r, stamina_center, y + 93, buf, 2, gold);
    }
    meter(r, left, y + 112, bar, 9, pig->energy / capacity, stamina);
    float lost = hit->time > 0 ? hit->energy_loss : 0;
    meter_loss(r, left, y + 112, bar, 9, pig->energy / capacity, lost / capacity, hit->time,
        hit->kind == IMPACT_GRAZE || hit->kind == IMPACT_DIVINE ? gold : red);
    meter_loss(r, left, y + 112, bar, 9, (pig->energy + lost) / capacity,
        pig->dash_spent / capacity, pig->dash_notice, gold);
    if (!boss && !king) {
        rect(r, left + (int)(bar * DASH_COST / capacity), y + 110, 2, 13, white);
        rect(r, left + (int)(bar * UNSAFE_ENERGY / capacity), y + 110, 2, 13, copper);
    }

    if (boss && g->boss_mode == BOSS_MELEE_WINDUP) {
        const char *strike = g->boss_melee_swing == 2 ? tr(l,"第二顶 / 侧闪","SECOND TUSK / SIDESTEP") :
            tr(l,"近身蓄力 / 侧闪","TUSK WINDUP / SIDESTEP");
        text(r, left, y + 129, strike, 2, gold);
    } else if (hit->time > 0 && hit->kind != IMPACT_NONE) {
        SDL_Color tone = impact_text(buf, sizeof buf, hit, l);
        text(r, left, y + 129, buf, 2, tone);
    } else if (king) text(r, left, y + 129, tr(l,"冲刺可撞碎树石","DASH TO BREAK OBSTACLES"), 2, gold);
    else if (pig->energy <= 0) text(r, left, y + 129, tr(l,"体力耗尽","NO STAMINA"), 2, red);
    else if (!boss && unsafe) {
        snprintf(buf, sizeof buf, tr(l,"冲刺至少需 %.0f 体力","NEED %.0f STAMINA TO DASH"), UNSAFE_ENERGY);
        text(r, left, y + 129, buf, 2, gold);
    } else if (pending > 0) {
        snprintf(buf, sizeof buf, tr(l,"+%.1f 斤 / 每秒增 %.2f 斤","+%.1f JIN / %.2f PER S"), pending, DIGEST_RATE);
        text(r, left, y + 129, buf, 2, green);
    } else if (boss) {
        const char *intent;
        switch (g->boss_mode) {
        case BOSS_FORAGE: intent = tr(l,"寻找食物","FORAGING"); break;
        case BOSS_EAT: intent = tr(l,"进食中","EATING"); break;
        case BOSS_PRESS: intent = tr(l,"追击中","IN PURSUIT"); break;
        case BOSS_CHALLENGE: intent = tr(l,"刨地 / 准备冲撞","PAWING / ABOUT TO CHARGE"); break;
        case BOSS_AIM: intent = tr(l,"瞄准 / 准备冲撞","AIMING / ABOUT TO CHARGE"); break;
        case BOSS_DASH: intent = tr(l,"正在冲撞","CHARGING"); break;
        case BOSS_PIVOT: intent = tr(l,"转身 / 准备回冲","TURNING FOR RETURN RAM"); break;
        case BOSS_RECOVER: default: intent = tr(l,"收势中","RECOVERING"); break;
        }
        text(r, left, y + 129, intent, 2, raging ? red : muted);
    } else if (weight >= max_weight) text(r, left, y + 129, tr(l,"体重已达上限","AT MAX WEIGHT"), 2, accent);
    else text(r, left, y + 129, tr(l,"抢食 / 闪躲 / 长肉","EAT / DODGE / GROW"), 2, muted);

    if (outer) {
        rect(r, left, y + 149, bar, 21, (SDL_Color){79, 43, 37, 255});
        centered(r, (left + right) / 2, y + 153, ring_rule, 2, red);
    } else if (!boss && !king && g->phase == GAME_RUNNING) bush_status(r, left, y + 149, bar, g, l);
}

static bool dropped_apple_ready(const Game *g)
{
    for (int i = FOOD_COUNT; i < FOOD_SLOT_COUNT; ++i)
        if (g->food[i].ripe && g->food[i].kind == APPLE) return true;
    return false;
}

static void draw_hud(SDL_Renderer *r, const Game *g, int y, SceneLanguage l, const Keymap *keys)
{
    char buf[112], ring_rule[96];
    const char *combo_key = keys->combo;
    snprintf(ring_rule, sizeof ring_rule, tr(l,"外圈：每秒减 %.0f 斤","OUTER: -%.0f JIN/S"), OUTER_WEIGHT_LOSS);
    pig_card(r, HUD_CARD_MARGIN, y, g, false, l, ring_rule);
    pig_card(r, VIEW_WIDTH - HUD_CARD_MARGIN - HUD_CARD_WIDTH, y, g, true, l, ring_rule);

    bool running = g->phase == GAME_RUNNING;
    bool ordinary = running && !g->ascended;
    bool lethal = ordinary && game_charge_lethal(g);
    bool unsafe = ordinary && !game_dash_safe(g->player.energy);
    bool rival_open = ordinary && !lethal && g->boss.counter_window > 0;
    const int width = 520, left = UI_CENTER - width / 2, divider = left + 296;
    int height = !running ? 88 : rival_open ? 142 : 114;
    rect(r, left, y + 12, width, height, (SDL_Color){18, 29, 24, 235});
    rect(r, left, y + 12, width, 2, edge);
    const char *goal = g->ascended ? tr(l,"猪王降临","BOAR KING") : tr(l,"耗尽对手体力","DRAIN RIVAL STAMINA");
    centered(r, UI_CENTER, y + 22, goal, 3, gold);
    bool overtime = g->time >= OVERTIME_START;
    int seconds = (int)(overtime ? g->time - OVERTIME_START : g->time);
    snprintf(buf, sizeof buf, overtime ? tr(l,"加时 +%02d:%02d","OVERTIME +%02d:%02d") : tr(l,"已用 %02d:%02d","TIME %02d:%02d"),
        seconds / 60, seconds % 60);
    centered(r, UI_CENTER, y + 52, buf, 2, overtime ? red : muted);
    rect(r, left + 12, y + 72, width - 24, 1, edge);
    if (overtime) {
        snprintf(buf, sizeof buf, g->ascended ? tr(l,"无法回体力 / 对手每秒减 %g 体力","NO HEALING / RIVAL LOSES %g STAMINA/S") :
            tr(l,"无法回体力 / 双方每秒减 %g 体力","NO HEALING / BOTH LOSE %g STAMINA/S"), OVERTIME_DRAIN);
        centered(r, UI_CENTER, y + 78, buf, 2, red);
    } else if (g->ascended) {
        centered(r, UI_CENTER, y + 78, tr(l,"冲刺可转向、撞碎树石","STEER AND SMASH OBSTACLES WHILE DASHING"), 2, gold);
    } else {
        snprintf(buf, sizeof buf, tr(l,"停稳：+%g 体力 / -1 斤","REST: +%g STAM / -1 JIN"), 1 / RECOVERY_WEIGHT_COST);
        centered(r, (left + divider) / 2, y + 78, buf, 2, muted);
        rect(r, divider, y + 78, 1, 16, edge);
        centered(r, (divider + left + width) / 2, y + 78, ring_rule, 2, copper);
    }
    if (!running) return;
    if (lethal) {
        ui_marker(r, UI_CENTER, y + 97, tr(l,"重撞可能出局！快侧闪","HEAVY HIT MAY KO! DODGE SIDEWAYS"), red, -1);
    } else if (rival_open) {
        TraceResult status = game_follow_up_status(g);
        if (!g->opening_hits)
            snprintf(buf, sizeof buf, tr(l,"破绽 %.1f 秒 / 首击多扣 %.0f 体力","OPEN %.1f S / FIRST HIT +%.0f DAMAGE"),
                g->boss.counter_window, OPENING_FIRST_BONUS);
        else snprintf(buf, sizeof buf, tr(l,"破绽 %u/%u / 剩 %.1f 秒","OPEN %u/%u / %.1f S LEFT"),
            g->opening_hits, (unsigned)OPENING_HIT_LIMIT, g->boss.counter_window);
        ui_marker(r, UI_CENTER, y + 97, buf, gold, g->boss.counter_window / BOSS_HARD_OPENING_TIME);
        if (status == TRY_OK)
            snprintf(buf, sizeof buf, tr(l,"破绽反击！点按 %s","COUNTERSTRIKE! TAP %s"), combo_key);
        else if (status == TRY_COOLDOWN)
            snprintf(buf, sizeof buf, tr(l,"追击冷却：%.2f 秒后再按 %s","NEXT HIT IN %.2f S. THEN TAP %s"), g->opening_tap_cooldown, combo_key);
        else snprintf(buf, sizeof buf, "%s", status == TRY_BLOCKED ? tr(l,"有障碍，绕到对手身边","BLOCKED. GO AROUND THE OBSTACLE") :
            status == TRY_STUNNED ? tr(l,"还没站稳，先等一下","STUNNED. WAIT FOR YOUR FOOTING") :
            tr(l,"还够不到，靠近对手","OUT OF REACH. MOVE CLOSER"));
        centered(r, UI_CENTER, y + 130, buf, 2, status == TRY_OK ? teal : copper);
    } else if (g->boss_mode == BOSS_MELEE_WINDUP) {
        ui_marker(r, UI_CENTER, y + 97, tr(l,"近身顶击！侧移出扇形","TUSK SWEEP! STEP OUT OF THE FAN"), gold, -1);
    } else if (unsafe) {
        ui_marker(r, UI_CENTER, y + 97, overtime ? tr(l,"无法冲刺，引对手撞树石","NO DASH. BAIT THE RIVAL INTO OBSTACLES") :
            tr(l,"危险：先回体力，别撞","UNSAFE: REST BEFORE RAMMING"), red, -1);
    } else if (ordinary && g->player.counter_window > 0) {
        ui_marker(r, UI_CENTER, y + 97, tr(l,"破绽未消，先拉开距离","YOU ARE OPEN. MAKE SPACE."), red,
            g->player.counter_window / TERRAIN_OPENING_TIME);
    } else if (g->ascended) {
        snprintf(buf, sizeof buf, tr(l,"近身点按 %s，%.2f 秒内连续命中","TAP %s NEARBY. %.2f S BETWEEN HITS"),
            combo_key, COMBO_TAP_WINDOW);
        centered(r, UI_CENTER, y + 102, buf, 2, white);
    } else if (dropped_apple_ready(g)) {
        centered(r, UI_CENTER, y + 102, tr(l,"地上有苹果，靠近停下进食","FALLEN APPLE: STOP BESIDE IT TO EAT"), 2, green);
    } else {
        centered(r, UI_CENTER, y + 102, tr(l,"靠近食物停下进食 / 引对手撞树石","STOP TO EAT / BAIT INTO TREES OR ROCKS"), 2, teal);
    }
}

static void primary_prompt(SDL_Renderer *r, int y, const char *key, const char *label, SDL_Color accent)
{
    int cap = text_width(key, 2) + 18;
    int width = cap + text_width(label, 3) + 36;
    int left = UI_CENTER - width / 2;
    rect(r, left + 2, y + 3, width, 38, ink);
    rect(r, left, y, width, 38, accent);
    rect(r, left + 10, y + 6, cap, 26, ink);
    centered(r, left + 10 + cap / 2, y + 12, key, 2, white);
    text(r, left + cap + 22, y + 8, label, 3, ink);
}

typedef struct { const char *key, *label; bool dim; } Shortcut;

static void shortcut_bar(SDL_Renderer *r, const Game *g, bool paused, bool celebrating, SceneLanguage l, const Keymap *keys)
{
    const bool is_xbox = keys == &xbox;
    Shortcut items[6];
    int count = 0;
    if (g->phase == GAME_READY) {
        items[count++] = (Shortcut){keys->confirm, tr(l,"开始","START"), false};
        items[count++] = (Shortcut){keys->language, tr(l,"ENGLISH","中文"), false};
        if (!is_xbox) items[count++] = (Shortcut){"ESC", tr(l,"退出","QUIT"), false};
    } else if (g->phase == GAME_RUNNING && paused && !is_xbox) {
        items[count++] = (Shortcut){"ESC", tr(l,"返回主界面","BACK TO MENU"), false};
    } else if (g->phase == GAME_RUNNING && !paused) {
        const char *combo = g->ascended ? tr(l,"近身连击","COMBO") : tr(l,"破绽反击","COUNTERSTRIKE");
        items[count++] = (Shortcut){keys->move, tr(l,"移动","MOVE"), false};
        items[count++] = (Shortcut){keys->dash, tr(l,"冲刺","DASH"), !g->ascended &&
            (g->player.dash_cooldown > 0 || !game_dash_safe(g->player.energy))};
        items[count++] = (Shortcut){keys->combo, combo, g->ascended && game_follow_up_status(g) != TRY_OK};
        items[count++] = (Shortcut){keys->pause, tr(l,"暂停","PAUSE"), false};
    } else if (celebrating) {
        items[count++] = (Shortcut){NULL, tr(l,"获胜！","VICTORY!"), false};
    }
    if (g->phase != GAME_READY) items[count++] = (Shortcut){keys->restart, tr(l,"新一局","NEW RUN"), false};

    const char *device = is_xbox ? "XBOX" : tr(l,"键鼠","KEYS");
    const int margin = 26, y = DOCK_TOP + 13, gap = 18;
    int device_width = text_width(device, 2) + 20;
    int start = margin + device_width + 22;
    int width = (count - 1) * gap;
    for (int i = 0; i < count; ++i)
        width += (items[i].key ? text_width(items[i].key, 2) + 24 : 0) + text_width(items[i].label, 2);
    int x = start + SDL_max(0, (VIEW_WIDTH - margin - start - width) / 2);
    rect(r, 0, DOCK_TOP, VIEW_WIDTH, VIEW_HEIGHT - DOCK_TOP, (SDL_Color){17, 29, 24, 251});
    rect(r, 0, DOCK_TOP, VIEW_WIDTH, 1, edge);
    rect(r, margin, y, device_width, 28, ink);
    rect(r, margin, y + 26, device_width, 2, is_xbox ? green : gold);
    centered(r, margin + device_width / 2, y + 6, device, 2, is_xbox ? green : gold);
    rect(r, start - 11, y + 3, 1, 22, edge);
    for (int i = 0; i < count; ++i) {
        const Shortcut *item = &items[i];
        if (item->key) {
            SDL_Color fill = item->dim ? ink : (SDL_Color){66, 79, 58, 255};
            SDL_Color fg = (is_xbox && item->dim) ? muted : gold;
            if (!item->dim && is_xbox && !item->key[1]) {
                fill = item->key[0] == 'A' ? green : item->key[0] == 'X' ? teal : gold;
                fg = ink;
            }
            int cap = text_width(item->key, 2) + 16;
            rect(r, x, y, cap, 28, fill);
            centered(r, x + cap / 2, y + 6, item->key, 2, fg);
            x += cap + 8;
        }
        text(r, x, y + 6, item->label, 2, (is_xbox && item->dim) ? muted : item->key ? white : gold);
        x += text_width(item->label, 2) + gap;
    }
}

static void message(SDL_Renderer *r, const Game *g, SceneLanguage l)
{
    const Impact *hit = &g->boss.impact;
    if (!g->ascended && hit->time > 0 && (hit->opening_hit == 5 || hit->opening_hit == OPENING_HIT_LIMIT)) {
        const char *label = hit->opening_hit == 5 ? tr(l,"五击 / 5:10","FIVE HITS / 5 OF 10") :
            tr(l,"十击达成 / 10:10","TEN HITS / 10 OF 10");
        ui_marker(r, UI_CENTER, NOTICE_Y, label, gold, -1);
        return;
    }
    if (g->ascended && g->combo_notice > 0 && g->combo_count > 0) {
        char buf[96];
        snprintf(buf, sizeof buf, tr(l,"猪王连击 X%u","ROYAL COMBO X%u"), g->combo_count);
        SDL_Color tone = g->combo_window <= 0 ? muted : g->ascended || g->combo_count >= 3 ? gold : teal;
        ui_marker(r, UI_CENTER, NOTICE_Y, buf, tone, g->combo_window / COMBO_TAP_WINDOW);
        return;
    }
    bool grazed = g->player.impact.kind == IMPACT_GRAZE;
    const char *lines[] = {
        [EVENT_ATE] = tr(l,"吃到了！先躲开。","MEAL SECURED. KEEP MOVING!"),
        [EVENT_GREW] = tr(l,"长肉了！现在更站得住。","HEAVIER. HOLD YOUR GROUND."),
        [EVENT_HIT] = g->player.impact.kind == IMPACT_MELEE ? tr(l,"被近身顶中！侧移出扇形。","TUSK HIT! STEP OUT OF THE FAN.") : grazed ? tr(l,"擦碰只扣少量体力。","A GRAZE COSTS LITTLE STAMINA.") : tr(l,"重撞！看地上的冲锋预警。","HEAVY HIT! WATCH THE CHARGE LINE."),
        [EVENT_SPILLED] = tr(l,"被重撞，吃的丢了！","HIT! MEAL LOST."),
        [EVENT_RIVAL_HIT] = tr(l,"顶中了！趁机找食物。","GOOD HIT! MAKE ROOM TO EAT."),
        [EVENT_DENIED] = tr(l,"体力不够。","NOT ENOUGH STAMINA."),
        [EVENT_UNSAFE] = tr(l,"体力不足，无法冲刺。","TOO LITTLE STAMINA TO DASH."),
        [EVENT_CLASH] = tr(l,"正面相撞，拉开距离！","HEAD-ON CLASH! MAKE SPACE.")
    };
    if (g->event_time <= 0 || (unsigned)g->event >= SDL_arraysize(lines) || !lines[g->event]) return;
    SDL_Color tone = g->event == EVENT_HIT || g->event == EVENT_SPILLED || g->event == EVENT_DENIED ||
        g->event == EVENT_UNSAFE ? red : gold;
    ui_marker(r, UI_CENTER, NOTICE_Y, lines[g->event], tone, -1);
}

static void menu(SDL_Renderer *r, const SceneView *view, float exit, SceneLanguage l)
{
    int top = 16 - (int)lroundf(165 * exit);
    card(r, UI_CENTER - 260, top, 520, 124, gold);
    centered(r, UI_CENTER, top + 17, tr(l,"老树林 / 一场逆袭","THE OLD GROVE / ONE ARENA"), 2, gold);
    centered(r, UI_CENTER, top + 45, tr(l,"野猪冲撞","BOAR RAM"), 7, white);
    rect(r, UI_CENTER - 101, top + 108, 202, 2, edge);

    int y = 552 + (int)lroundf(174 * exit);
    float pulse = .5f + .5f * sinf(view->time * 2.8f);
    SDL_Color button = {245, (Uint8)(188 + 12 * pulse), (Uint8)(99 + 12 * pulse), 255};
    rect(r, UI_CENTER - 154 + 3, y + 5, 308, 82, ink);
    rect(r, UI_CENTER - 154, y, 308, 82, button);
    centered(r, UI_CENTER, y + 20, tr(l,"开始","START"), 6, ink);
}

static void result_stats(SDL_Renderer *r, const Game *g, int y, SceneLanguage l)
{
    char value[4][24];
    int seconds = (int)g->time;
    snprintf(value[0], sizeof value[0], "%02d:%02d", seconds / 60, seconds % 60);
    snprintf(value[1], sizeof value[1], tr(l,"%d 斤","%d JIN"), (int)g->weight);
    snprintf(value[2], sizeof value[2], "%d", g->meals);
    snprintf(value[3], sizeof value[3], "%d", g->hits);
    const char *labels[] = {tr(l,"已用","TIME"), tr(l,"体重","WEIGHT"), tr(l,"进食","MEALS"), tr(l,"被撞","HITS")};
    const int cell = 146, gap = 10, left = UI_CENTER - (4 * cell + 3 * gap) / 2;
    for (int i = 0; i < 4; ++i) {
        int x = left + i * (cell + gap);
        rect(r, x, y, cell, 66, ink);
        centered(r, x + cell / 2, y + 9, labels[i], 2, muted);
        centered(r, x + cell / 2, y + 32, value[i], 3, white);
    }
}

typedef struct { const char *title, *first, *second; } RuleText;
static const RuleText pause_rules[][2] = {
    { {"破绽连击", "重撞 3 秒，中等撞击 5 秒，打满 10 下结束。", "每下至少隔 0.24 秒，不要按住不放。"},
      {"OPENING COMBO", "HARD CRASH: 3 S. MODERATE: 5 S. HIT 10 ENDS IT.", "WAIT AT LEAST 0.24 S BETWEEN TAPS."} },
    { {"草丛喘息", "在草丛里安稳待满 2 秒，回少量体力。", "久留会被发现。反复进出不能多回体力。"},
      {"BUSH REST", "REST UNDISTURBED FOR 2 S TO REGAIN A LITTLE STAMINA.", "STAY TOO LONG AND GET SPOTTED. REENTRY GIVES NO EXTRA HEAL."} },
    { {"引它撞树", "站在树或石头前，引对手冲锋。", "等它冲来再侧移，趁它撞出破绽靠近追击。"},
      {"BAIT A CRASH", "LINE UP WITH A TREE OR ROCK. BAIT A CHARGE.", "SIDESTEP AS IT CHARGES. CLOSE IN AFTER THE CRASH."} },
    { {"树上苹果", "撞有果的树，苹果就会掉下。", "吃掉苹果后，树上还会再长。"},
      {"TREE APPLES", "RAM A FRUITING TREE TO DROP ITS APPLE.", "EAT THE APPLE SO ANOTHER CAN GROW."} },
    { {"体重与体力", "体重越大，体力上限越高。", "耗尽对手体力即可获胜。"},
      {"WEIGHT AND STAMINA", "MORE WEIGHT RAISES YOUR MAX STAMINA.", "EXHAUST THE RIVAL TO WIN."} },
};
_Static_assert(SDL_arraysize(pause_rules) >= 2, "Pause rules must allow a different next tip");
unsigned ui_pause_rule_count(void) { return SDL_arraysize(pause_rules); }

static void pause_card(SDL_Renderer *r, const SceneView *view, SceneLanguage l, const Keymap *keys)
{
    const RuleText *tip = &pause_rules[view->pause_rule % ui_pause_rule_count()][l];
    int top = 208;
    rect(r, 0, 0, VIEW_WIDTH, VIEW_HEIGHT, (SDL_Color){10, 20, 16, 156});
    card(r, UI_CENTER - 388, top, 776, 288, gold);
    centered(r, UI_CENTER, top + 20, tr(l,"已暂停","PAUSED"), 5, white);
    rect(r, UI_CENTER - 367, top + 80, 734, 116, ink);
    centered(r, UI_CENTER, top + 91, tip->title, 3, gold);
    centered(r, UI_CENTER, top + 136, tip->first, 2, white);
    centered(r, UI_CENTER, top + 163, tip->second, 2, white);
    primary_prompt(r, top + 219, keys->resume, tr(l,"继续","RESUME"), gold);
}

static void result_overlay(SDL_Renderer *r, const Game *g, SceneLanguage l, const Keymap *keys)
{
    bool won = g->phase == GAME_WON, exhausted = g->end == END_EXHAUSTED;
    const char *title = won ? tr(l,"夺回树林","GROVE WON") : exhausted ? tr(l,"体力耗尽","NO STAMINA") : tr(l,"被顶出场","PUSHED OUT");
    const char *kicker = won ? tr(l,"胜利","VICTORY") : tr(l,"大野猪守住了空地","THE RIVAL KEEPS THE GROVE");
    const char *line;
    if (won) line = tr(l,"对手体力耗尽，获胜！","RIVAL OUT OF STAMINA. YOU WIN!");
    else if (exhausted && g->time >= OVERTIME_START) line = tr(l,"加时中体力耗尽。","YOU RAN OUT OF STAMINA IN OVERTIME.");
    else if (exhausted) line = g->player.impact.kind == IMPACT_GRAZE ?
        tr(l,"擦碰耗尽了最后的体力。","A GRAZE TOOK YOUR LAST STAMINA.") :
        tr(l,"重撞耗尽了最后的体力。","A HEAVY HIT TOOK YOUR LAST STAMINA.");
    else line = tr(l,"引它冲锋，趁它收势时偷吃。","BAIT A CHARGE. EAT WHILE IT RECOVERS.");
    SDL_Color accent = won ? gold : red;
    int top = 179;
    rect(r, 0, 0, VIEW_WIDTH, VIEW_HEIGHT, (SDL_Color){10, 20, 16, 156});
    card(r, UI_CENTER - 360, top, 720, 350, accent);
    centered(r, UI_CENTER, top + 24, kicker, 2, accent);
    centered(r, UI_CENTER, top + 56, title, 7, white);
    rect(r, UI_CENTER - 132, top + 122, 264, 2, edge);
    centered(r, UI_CENTER, top + 144, line, 2, white);
    result_stats(r, g, top + 179, l);
    primary_prompt(r, top + 267, keys->confirm, tr(l,"返回主界面","BACK TO MENU"), accent);
}

void ui_draw(SDL_Renderer *r, const Game *g, const SceneView *view, bool paused, SceneLanguage l)
{
    const Keymap *keys = view->input == SCENE_XBOX ? &xbox : &keyboard;
    if (g->phase == GAME_READY) {
        menu(r, view, 0, l);
        shortcut_bar(r, g, false, false, l, keys);
        return;
    }
    bool running = g->phase == GAME_RUNNING;
    bool celebrating = g->phase == GAME_WON && view->victory_time < SCENE_VICTORY_TIME;
    float exit = running && !paused ? 1 - view->intro_remaining / SCENE_INTRO_TIME : 1;
    exit = fminf(1, fmaxf(0, exit));
    exit = exit * exit * (3 - 2 * exit);
    if (celebrating) {
        float flash = 1 - view->victory_time / (SCENE_VICTORY_TIME * .2f);
        if (flash > 0) rect(r, 0, 0, VIEW_WIDTH, VIEW_HEIGHT,
            (SDL_Color){gold.r, gold.g, gold.b, (Uint8)(80 * fminf(1, flash))});
    }
    if (running && !g->ascended && g->player.energy <= LOW_ENERGY) {
        SDL_Color rim = g->player.energy < DASH_COST ? red : gold;
        rim.a = g->player.energy < DASH_COST ? 112 : 64;
        rect(r, 0, 0, 7, VIEW_HEIGHT, rim);
        rect(r, VIEW_WIDTH - 7, 0, 7, VIEW_HEIGHT, rim);
    }
    draw_hud(r, g, (int)lroundf(-182 * (1 - exit)), l, keys);
    if (exit < 1) menu(r, view, exit, l);
    if (running && !paused) message(r, g, l);
    if (paused) pause_card(r, view, l, keys);
    else if (!celebrating && !running) result_overlay(r, g, l, keys);
    shortcut_bar(r, g, paused, celebrating, l, keys);
}
