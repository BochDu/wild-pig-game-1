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

static SDL_Rect pixel_rect(float sx, float sy, float x0, float y0, float x1, float y1)
{
    int left = (int)lroundf(x0 * sx), top = (int)lroundf(y0 * sy);
    return (SDL_Rect){left, top, (int)lroundf(x1 * sx) - left, (int)lroundf(y1 * sy) - top};
}

static void text(SDL_Renderer *r, int x, int y, const char *s, int scale, SDL_Color c)
{
    float sx, sy;
    SDL_RenderGetScale(r, &sx, &sy);
    SDL_RenderSetScale(r, 1, 1);
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    while (*s) {
        Uint32 code = next_utf8(&s);
        SDL_Rect pixels[128];
        int count = 0;
        if (code < 128) {
            for (int row = 0; row < 7; ++row) {
                Uint8 bits = row_bits(code, row);
                for (int col = 0; col < 5; ++col) {
                    if (bits & (16 >> col)) pixels[count++] = pixel_rect(sx, sy,
                        x + col * scale, y + row * scale, x + (col + 1) * scale, y + (row + 1) * scale);
                }
            }
        } else {
            const CjkGlyph *glyph = bsearch(&code, cjk_glyphs, SDL_arraysize(cjk_glyphs), sizeof *glyph, glyph_compare);
            if (!glyph) {
                missing_glyph = true;
                SDL_Rect box = pixel_rect(sx, sy, x + scale, y, x + 7 * scale, y + 7 * scale);
                SDL_RenderDrawRect(r, &box);
            } else {
                for (int row = 0; row < 16; ++row) {
                    Uint16 bits = glyph->rows[row];
                    for (int col = 0; col < 16;) {
                        int start = col++;
                        if (!(bits & (0x8000u >> start))) continue;
                        while (col < 16 && (bits & (0x8000u >> col))) ++col;
                        float cell = scale * .5f;
                        pixels[count++] = pixel_rect(sx, sy, x + start * cell, y + (row - 1) * cell,
                            x + col * cell, y + row * cell);
                    }
                }
            }
        }
        if (count > 0) SDL_RenderFillRects(r, pixels, count);
        x += advance(code, scale);
    }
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
    rect(r, x - width / 2, y, width, 25, (SDL_Color){15, 26, 22, 225});
    centered(r, x, y + 5, label, 2, accent);
    if (progress >= 0) meter(r, x - width / 2, y + 23, width, 3, progress, accent);
}

static void pig_card(SDL_Renderer *r, int x, int y, const Game *g, bool boss, SceneLanguage l, const char *ring_rule)
{
    char buf[96];
    const int left = x + 17, bar = 288, right = left + bar;
    const SDL_Color accent = boss ? copper : gold;
    const Pig *pig = boss ? &g->boss : &g->player;
    const float weight = boss ? g->boss_weight : g->weight;
    const float max_weight = boss ? BOSS_MAX_WEIGHT : GOAL_WEIGHT;
    const float pending = boss ? g->boss_pending : g->pending;
    const bool outer = g->phase == GAME_RUNNING && game_in_outer_ring(pig->pos);
    card(r, x, y + 22, 322, 154, accent);
    text(r, left, y + 32, boss ? tr(l,"对手","RIVAL") : tr(l,"主角","PLAYER"), 2, accent);
    if (!boss) {
        bool ready = pig->energy >= DASH_COST;
        const char *status = ready ? tr(l,"可以冲刺","CHARGE READY") : tr(l,"体力不够","LOW STAMINA");
        text(r, right - text_width(status, 2), y + 32, status, 2, ready ? muted : red);
    }
    rect(r, left, y + 51, bar, 1, edge);

    text(r, left, y + 57, tr(l,"体重","WEIGHT"), 2, muted);
    snprintf(buf, sizeof buf, tr(l,"%d / %d 斤","%d / %d JIN"), (int)weight, (int)max_weight);
    text(r, right - text_width(buf, 2), y + 57, buf, 2, white);
    meter(r, left, y + 77, bar, 7, weight / max_weight, accent);
    if (pending > 0) {
        int filled = (int)(bar * fminf(1, weight / max_weight));
        int total = (int)(bar * fminf(1, (weight + pending) / max_weight));
        if (total > filled) rect(r, left + filled, y + 77, total - filled, 7, green);
    }

    text(r, left, y + 93, tr(l,"体力","STAMINA"), 2, muted);
    snprintf(buf, sizeof buf, "%d / %d", (int)ceilf(pig->energy), (int)FULL_ENERGY);
    text(r, right - text_width(buf, 2), y + 93, buf, 2, white);
    SDL_Color stamina = pig->energy < DASH_COST ? red : green;
    meter(r, left, y + 112, bar, 7, pig->energy / FULL_ENERGY, stamina);
    if (!boss) rect(r, left + (int)(bar * DASH_COST / FULL_ENERGY), y + 110, 2, 11, white);

    if (pig->energy <= 0) text(r, left, y + 129, tr(l,"体力耗尽","NO STAMINA"), 2, red);
    else if (pending > 0) {
        snprintf(buf, sizeof buf, tr(l,"+%.1f 斤 / 每秒增 %.0f 斤","+%.1f JIN / %.0f PER S"), pending, DIGEST_RATE);
        text(r, left, y + 129, buf, 2, green);
    } else if (!boss && pig->energy < DASH_COST) text(r, left, y + 129, tr(l,"找点吃的","FIND FOOD"), 2, red);
    else if (g->duel) text(r, left, y + 129, tr(l,"决胜中","FINAL DUEL"), 2, accent);
    else if (weight >= max_weight) text(r, left, y + 129, tr(l,"体重已达上限","AT MAX WEIGHT"), 2, accent);
    else text(r, left, y + 129, boss ? tr(l,"抢食 / 长肉","EAT / GROW") : tr(l,"抢食 / 闪躲 / 长肉","EAT / DODGE / GROW"), 2, muted);

    if (outer) {
        rect(r, left, y + 149, bar, 21, (SDL_Color){79, 43, 37, 255});
        centered(r, (left + right) / 2, y + 153, ring_rule, 2, red);
    }
}

static void draw_hud(SDL_Renderer *r, const Game *g, int y, SceneLanguage l)
{
    char buf[96], ring_rule[96];
    snprintf(ring_rule, sizeof ring_rule, tr(l,"外圈：每秒减 %.0f 斤","OUTER RING: -%.0f JIN / S"), OUTER_WEIGHT_LOSS);
    pig_card(r, 28, y, g, false, l, ring_rule);
    pig_card(r, VIEW_WIDTH - 350, y, g, true, l, ring_rule);

    const char *goal = g->duel ? tr(l,"决胜：力竭或出场","DUEL: KO OR RING OUT") : tr(l,"长到 200 斤","GROW TO 200 JIN");
    centered(r, 640, y + 15, tr(l,"老树林","THE OLD GROVE"), 2, muted);
    centered(r, 640, y + 33, goal, 3, gold);
    int seconds = (int)g->time;
    snprintf(buf, sizeof buf, "%02d:%02d", seconds / 60, seconds % 60);
    centered(r, 640, y + 60, buf, 2, muted);
    centered(r, 640, y + 78, tr(l,"停稳回体力：4 点减 1 斤","REST: 4 STAMINA COSTS 1 JIN"), 2, muted);
    centered(r, 640, y + 96, ring_rule, 2, copper);
}

static void controls(SDL_Renderer *r, int y, SceneLanguage l)
{
    const struct { const char *key, *label; } keys[] = {
        {"WASD",tr(l,"移动","MOVE")}, {"SPACE",tr(l,"冲刺","CHARGE")},
        {NULL,tr(l,"靠近食物停下进食","STOP NEAR FOOD TO EAT")}, {"ESC",tr(l,"暂停","PAUSE")},
        {"F2",tr(l,"ENGLISH","中文")}
    };
    int width = 0;
    for (unsigned i = 0; i < SDL_arraysize(keys); ++i)
        width += (keys[i].key ? text_width(keys[i].key, 2) + 24 : 0) + text_width(keys[i].label, 2) + (i > 0 ? 28 : 0);
    int x = (VIEW_WIDTH - width) / 2;
    for (unsigned i = 0; i < SDL_arraysize(keys); ++i) {
        if (keys[i].key) {
            int key_width = text_width(keys[i].key, 2) + 16;
            rect(r, x, y, key_width, 26, (SDL_Color){66, 79, 58, 255});
            centered(r, x + key_width / 2, y + 6, keys[i].key, 2, gold);
            x += key_width + 8;
        }
        text(r, x, y + 6, keys[i].label, 2, keys[i].key ? white : gold);
        x += text_width(keys[i].label, 2) + 28;
    }
}

static void message(SDL_Renderer *r, const Game *g, SceneLanguage l)
{
    const char *lines[] = {
        "", tr(l,"吃到了！先躲开。","MEAL SECURED. KEEP MOVING!"), tr(l,"长肉了！现在更站得住。","HEAVIER. HOLD YOUR GROUND."),
        tr(l,"被撞了！看地上的冲锋预警。","HIT! WATCH THE CHARGE LINE."), tr(l,"吃的丢了！","MEAL LOST!"),
        g->duel ? tr(l,"顶中了！继续消耗对手体力。","GOOD HIT! DRAIN THE RIVAL'S STAMINA.") : tr(l,"顶中了！试着把它往边缘赶。","GOOD HIT! AIM FOR THE EDGE."),
        tr(l,"200 斤了！决胜开始。","200 JIN! FINAL DUEL BEGINS."),
        tr(l,"体力不够。","NOT ENOUGH STAMINA."), tr(l,"顶了个平手！","EVEN CLASH! YOU HELD YOUR GROUND.")
    };
    if (g->event_time <= 0 || g->event == EVENT_NONE) return;
    SDL_Color tone = g->event == EVENT_HIT || g->event == EVENT_SPILLED || g->event == EVENT_DENIED ? red : gold;
    ui_marker(r, 640, 640, lines[g->event], tone, -1);
}

static void menu(SDL_Renderer *r, const SceneView *view, float exit, SceneLanguage l)
{
    /* Keep both boars and the arena visible, including during the start animation. */
    int top = 16 - (int)lroundf(165 * exit), bottom = 584 + (int)lroundf(150 * exit);
    card(r, 380, top, 520, 132, gold);
    centered(r, 640, top + 14, tr(l,"老树林 / 一场逆袭","THE OLD GROVE / ONE ARENA"), 2, gold);
    centered(r, 640, top + 43, tr(l,"野猪抢饭","WILD BOAR"), 7, white);
    rect(r, 507, top + 119, 266, 2, edge);

    card(r, 212, bottom, 856, 80, gold);
    centered(r, 640, bottom + 5, tr(l,"从 55 斤长到 200 斤。体型越大，吃得越快。","GROW FROM 55 TO 200 JIN. BIGGER BOARS EAT FASTER."), 2, white);
    centered(r, 640, bottom + 24, tr(l,"决胜时耗尽对手体力或把它顶出场。","WIN THE DUEL BY KO OR RING OUT."), 2, muted);
    const char *key = tr(l,"ENTER 或移动键 / 开始","ENTER OR MOVE / START");
    int width = text_width(key, 2) + 48;
    float pulse = .5f + .5f * sinf(view->time * 2.8f);
    SDL_Color button = {245, (Uint8)(188 + 22 * pulse), (Uint8)(99 + 28 * pulse), 255};
    rect(r, 640 - width / 2, bottom + 44, width, 30, button);
    centered(r, 640, bottom + 52, key, 2, ink);
}

static void overlay(SDL_Renderer *r, const Game *g, bool paused, SceneLanguage l)
{
    const char *title, *kicker, *line1, *line2, *key;
    SDL_Color accent = gold;
    char stats[96];
    if (paused) {
        title = tr(l,"已暂停","PAUSED"); kicker = tr(l,"歇一口气","TAKE A BREATH");
        line1 = tr(l,"你的食物还在等你。","YOUR MEAL CAN WAIT.");
        line2 = tr(l,"也可以按 R 重开。","R TO START A NEW RUN.");
        key = tr(l,"ENTER 或 ESC / 继续","ENTER OR ESC / RESUME");
    } else {
        bool won = g->phase == GAME_WON, draw = g->phase == GAME_DRAW;
        bool exhausted = g->end == END_EXHAUSTED;
        title = draw ? tr(l,"平局","DRAW") : won ? tr(l,"夺回树林","GROVE WON") : exhausted ? tr(l,"体力耗尽","NO STAMINA") : tr(l,"被顶出场","PUSHED OUT");
        kicker = draw ? tr(l,"势均力敌","EVENLY MATCHED") : won ? tr(l,"200 斤的逆袭","THE 200 JIN COMEBACK") : tr(l,"大野猪守住了空地","THE RIVAL KEEPS THE GROVE");
        if (draw) line1 = exhausted ? tr(l,"双方体力同时耗尽。","BOTH RAN OUT OF STAMINA.") : tr(l,"双方同时出场。","BOTH WERE PUSHED OUT.");
        else if (won) line1 = exhausted ? tr(l,"对手体力耗尽，决胜成功！","RIVAL OUT OF STAMINA. YOU WIN!") : tr(l,"对手被顶出场，决胜成功！","RIVAL PUSHED OUT. YOU WIN!");
        else line1 = exhausted ? tr(l,"留意体力，进食补充体力。","WATCH STAMINA. EAT TO RECOVER.") : tr(l,"引它冲锋，趁它收势时偷吃。","BAIT A CHARGE. EAT WHILE IT RECOVERS.");
        snprintf(stats, sizeof stats, tr(l,"%d 斤 / 进食 %d 次 / 被撞 %d 次","%d JIN / %d MEALS / %d HITS"), (int)g->weight, g->meals, g->hits);
        line2 = stats; key = tr(l,"ENTER / 返回主界面","ENTER / BACK TO MENU"); accent = draw ? gold : won ? green : red;
    }
    rect(r, 0, 0, VIEW_WIDTH, VIEW_HEIGHT, (SDL_Color){10, 20, 16, 145});
    card(r, 274, 177, 732, 339, accent);
    centered(r, 640, 207, kicker, 2, accent);
    centered(r, 640, 247, title, 7, white);
    rect(r, 507, 321, 266, 2, edge);
    centered(r, 640, 343, line1, 2, white);
    centered(r, 640, 374, line2, 2, muted);
    int width = text_width(key, 2) + 48;
    rect(r, 640 - width / 2, 432, width, 44, accent);
    centered(r, 640, 447, key, 2, ink);
    controls(r, 683, l);
}

void ui_draw(SDL_Renderer *r, const Game *g, const SceneView *view, bool paused, SceneLanguage l)
{
    if (g->phase == GAME_READY) {
        menu(r, view, 0, l);
        controls(r, 683, l);
        return;
    }
    float exit = g->phase == GAME_RUNNING && !paused ? 1 - view->intro_remaining / SCENE_INTRO_TIME : 1;
    exit = fminf(1, fmaxf(0, exit));
    exit = exit * exit * (3 - 2 * exit);
    draw_hud(r, g, (int)lroundf(-182 * (1 - exit)), l);
    if (exit < 1) menu(r, view, exit, l);
    message(r, g, l);
    rect(r, 0, 670, VIEW_WIDTH, 50, (SDL_Color){17, 29, 24, exit < 1 ? 255 : 245});
    if (g->phase != GAME_RUNNING || paused) overlay(r, g, paused, l);
    else controls(r, 683, l);
}
