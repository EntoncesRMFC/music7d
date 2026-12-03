#include <dryos.h>
#include <bmp.h>
#include <menu.h>
#include <propvalues.h>
#include <string.h>
#include "now_playing.h"

extern int display_idle(void);
extern int menu_redraw_blocked;

/* Leave the bottom row of Canon's shooting information visible. */
enum { PANEL_X = 480, PANEL_W = 228, PANEL_BOTTOM = 438 };
static int height;
static uint8_t *backing, *painted_surface, *painted_raw;
static char previous_title[96], previous_detail[128];

static uint8_t *panel_row(uint8_t *surface, int y)
{
    return surface + (PANEL_BOTTOM - height + y) * BMPPITCH + PANEL_X;
}

/* Preserve any pixels Canon or another ML overlay has repainted since our last frame. */
static int restore_panel(void)
{
    uint8_t *surface = painted_surface;
    painted_surface = NULL;
    if (!surface || ml_shutdown_requested) return 0;
    if (display_is_on()) {
        if (surface != bmp_vram_real() && surface != bmp_vram_idle()) return 0;
    } else if (!painted_raw || bmp_vram_raw() != painted_raw) {
        return 0;
    }
    for (int y = 0; y < height; y++) {
        uint8_t *row = panel_row(surface, y);
        uint8_t *under = backing + y * PANEL_W;
        uint8_t *paint = under + height * PANEL_W;
        for (int x = 0; x < PANEL_W; x++)
            if (row[x] == paint[x]) row[x] = under[x];
    }
    return 1;
}

static void clip_line(int font, char *text)
{
    for (char *p = text; *p; p++)
        if ((unsigned char)*p < 32 || (unsigned char)*p > 126) *p = '?';
    text[bmp_strlen_clipped(font, text, PANEL_W - 16)] = 0;
}

static void paint_panel(uint8_t *surface, const char *title, const char *artist, int seconds, int paused)
{
    int title_h = fontspec_height(FONT_MONO_20);
    if (!backing) {
        height = title_h + fontspec_height(FONT_SMALL) + 8;
        if (height <= 8 || height > PANEL_BOTTOM) return;
        backing = malloc(2 * height * PANEL_W);
        if (!backing) return;
    }
    char name[sizeof(previous_title)], detail[sizeof(previous_detail)];
    snprintf(name, sizeof(name), "%s", title);
    snprintf(detail, sizeof(detail), "%s%02d:%02d  %s", paused ? "II " : "",
             seconds / 60, seconds % 60, artist);
    clip_line(FONT_MONO_20, name);
    clip_line(FONT_SMALL, detail);
    int dirty = !painted_surface || strcmp(name, previous_title) || strcmp(detail, previous_detail);
    for (int y = 0; y < height; y++) {
        uint8_t *row = panel_row(surface, y);
        uint8_t *under = backing + y * PANEL_W;
        uint8_t *paint = under + height * PANEL_W;
        if (!painted_surface) memcpy(under, row, PANEL_W);
        else if (memcmp(row, paint, PANEL_W)) {
            dirty = 1;
            for (int x = 0; x < PANEL_W; x++)
                if (row[x] != paint[x]) under[x] = row[x];
        }
    }
    if (!dirty) return;
    int top = PANEL_BOTTOM - height;
    bmp_fill(COLOR_ALMOST_BLACK, PANEL_X, top, PANEL_W, height);
    bmp_fill(COLOR_ORANGE, PANEL_X, top, 3, height);
    bmp_printf(FONT(FONT_MONO_20, COLOR_WHITE, COLOR_ALMOST_BLACK), PANEL_X + 8, top + 3, "%s", name);
    bmp_printf(FONT(FONT_SMALL, COLOR_ALMOST_WHITE, COLOR_ALMOST_BLACK), PANEL_X + 8, top + 5 + title_h, "%s", detail);
    for (int y = 0; y < height; y++)
        memcpy(backing + (height + y) * PANEL_W, panel_row(surface, y), PANEL_W);
    strcpy(previous_title, name);
    strcpy(previous_detail, detail);
    painted_surface = surface;
    painted_raw = bmp_vram_raw();
}

void now_playing_update(const char *title, const char *artist, int seconds, int paused)
{
    if (ml_shutdown_requested) return;
    if (!painted_surface && (!display_is_on() || gui_menu_shown() || menu_redraw_blocked)) return;
    int refresh = 0;
    BMP_LOCK(
        if (RECORDING || !display_is_on() || gui_menu_shown() || menu_redraw_blocked || !display_idle()) {
            refresh = restore_panel();
        } else {
            uint8_t *surface = bmp_vram_real();
            if (painted_surface && painted_surface != surface) restore_panel();
            if (surface && surface == bmp_vram() && !RECORDING)
                paint_panel(surface, title, artist, seconds, paused);
        }
    );
    if (refresh && !RECORDING && !ml_shutdown_requested && display_is_on()) redraw();
}

void now_playing_close(void)
{
    int refresh = 0;
    if (painted_surface) { BMP_LOCK(refresh = restore_panel()); }
    if (backing) free(backing);
    backing = NULL;
    if (refresh && !RECORDING && !ml_shutdown_requested && display_is_on()) redraw();
}
