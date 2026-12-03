#include <module.h>
#include <dryos.h>
#include <bmp.h>
#include <menu.h>
#include <config.h>
#include <property.h>
#include <fio-ml.h>
#include <string.h>
#include <stdint.h>
#include "decoder.h"
#include "now_playing.h"

extern int get_ms_clock(void);
extern void *memmove(void *, const void *, size_t);

#define TRACK_LIMIT 128
#define NAME_SIZE 128
#define INPUT_SIZE 16384
#define PCM_SLOTS 16
#define PCM_BYTES (MUSIC_MAX_PCM_VALUES * 2)
#define MUSIC_DIR "ML/MUSIC/"

extern void StartASIFDMADAC(void *, int, void *, int, void (*)(void *), void *);
extern void StopASIFDMADAC(void (*)(void *), int);
extern void SetNextASIFDACBuffer(void *, int);
extern void SetSamplingRate(int, int);
extern void PowerAudioOutput(void);
extern void SetAudioVolumeOut(int);
extern void audio_configure(int);
extern int beep_playing;
extern int menu_redraw_blocked;
extern int GetBatteryLevel(void);
extern int is_menu_help_active(void);

static char tracks[TRACK_LIMIT][NAME_SIZE];
static int track_count, track_index;
/* The key handler advances this counter. The player can detect shuffle re-entry. */
static volatile unsigned mode_selection;
static uint8_t shuffle_order[2 * TRACK_LIMIT];
static int shuffle_length, shuffle_pos;
static unsigned shuffle_selection;
static volatile CONFIG_INT("music7d.background", allow_background, 0);
static volatile int running, command, audio_active, audio_stop;
static volatile int exit_requested, foreground_requested, page_owned;
static int page_drawn, last_battery, output_owned;
static volatile int dac_stop_sent;
static char *launch_menu;
static volatile int output_volume = 4, paused;
static volatile unsigned int underruns, played_samples;
static uint32_t estimated_seconds;
static volatile int slot_state[PCM_SLOTS];
static volatile uint16_t slot_level[PCM_SLOTS], playing_level;
static int slot_size[PCM_SLOTS];
static int16_t *pcm[PCM_SLOTS], *silence;
static int inflight[2], read_slot, write_slot;
static uint8_t *input;
static music_decoder decoder;
static int16_t decoded_pcm[MUSIC_MAX_PCM_VALUES];
static char title[96], artist[96];
static const char *notice;
static uint32_t played_bytes, total_bytes;
static int sample_rate, channel_count;

enum { CMD_NONE, CMD_PREV, CMD_NEXT };
enum { MODE_SEQUENCE, MODE_LIST_LOOP, MODE_ONE_LOOP, MODE_SHUFFLE, MODE_COUNT };

static int has_mp3_extension(const char *name)
{
    int n = strlen(name);
    return n > 4 && name[n-4] == '.' &&
        (name[n-3] == 'm' || name[n-3] == 'M') &&
        (name[n-2] == 'p' || name[n-2] == 'P') && name[n-1] == '3';
}

static void scan_tracks(void)
{
    struct fio_file entry;
    struct fio_dirent *dir;
    track_count = 0;
    dir = FIO_FindFirstEx(MUSIC_DIR, &entry);
    if (IS_ERROR(dir)) return;
    do {
        entry.name[sizeof(entry.name) - 1] = 0;
        if (!(entry.mode & ATTR_DIRECTORY) && has_mp3_extension(entry.name) &&
            strlen(entry.name) < NAME_SIZE && track_count < TRACK_LIMIT) {
            snprintf(tracks[track_count], NAME_SIZE, "%s", entry.name);
            track_count++;
        }
    } while (FIO_FindNextEx(dir, &entry) == 0);
    FIO_FindClose(dir);
    for (int i = 1; i < track_count; i++) {
        char temp[NAME_SIZE];
        int j = i;
        memcpy(temp, tracks[i], NAME_SIZE);
        while (j > 0 && strcmp(tracks[j-1], temp) > 0) {
            memcpy(tracks[j], tracks[j-1], NAME_SIZE);
            j--;
        }
        memcpy(tracks[j], temp, NAME_SIZE);
    }
}

/* Keep the preceding round as well, so LEFT works across a shuffle boundary. */
static void append_shuffle_round(int first)
{
    if (shuffle_length == 2 * track_count) {
        memmove(shuffle_order, shuffle_order + track_count, track_count);
        shuffle_length -= track_count;
        shuffle_pos -= track_count;
    }
    uint8_t *order = shuffle_order + shuffle_length;
    for (int i = 0; i < track_count; i++) order[i] = i;
    order[first] = 0;
    order[0] = first;
    /* Fisher-Yates on the remaining tracks, keeping the chosen first track. */
    for (int i = track_count - 1; i > 1; i--) {
        int j = 1 + rand() % i;
        uint8_t temp = order[i];
        order[i] = order[j];
        order[j] = temp;
    }
    shuffle_length += track_count;
}

static void move_track(int step, unsigned selection)
{
    if (track_count < 2) { track_index = 0; return; }
    if (selection % MODE_COUNT != MODE_SHUFFLE) {
        track_index = (track_index + track_count + step) % track_count;
        return;
    }
    if (!shuffle_length || selection != shuffle_selection) {
        shuffle_length = shuffle_pos = 0;
        shuffle_selection = selection;
        append_shuffle_round(track_index);
    }
    if (step > 0) {
        if (shuffle_pos + 1 == shuffle_length) {
            int first = rand() % (track_count - 1);
            if (first >= track_index) first++;
            append_shuffle_round(first);
        }
        shuffle_pos++;
    } else if (shuffle_pos > 0) {
        shuffle_pos--;
    }
    track_index = shuffle_order[shuffle_pos];
}

static uint32_t synchsafe(const uint8_t *p)
{
    return ((uint32_t)(p[0] & 127) << 21) | ((uint32_t)(p[1] & 127) << 14) |
           ((uint32_t)(p[2] & 127) << 7) | (p[3] & 127);
}

static uint32_t big_endian(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

/* ML's built-in bitmap font supports ASCII. Replace unsupported tag characters. */
static void copy_tag(char *dst, int capacity, const uint8_t *data, int size)
{
    int out = 0;
    if (size < 2) return;
    int encoding = *data++;
    size--;
    if (encoding == 0 || encoding == 3) {
        while (size-- && *data && out < capacity - 1) {
            unsigned char c = *data++;
            dst[out++] = c >= 32 && c < 127 ? c : '?';
        }
    } else if ((encoding == 1 || encoding == 2) && size >= 2) {
        int little = 0;
        if (encoding == 1 && data[0] == 0xff && data[1] == 0xfe) little = 1;
        if (encoding == 1 && ((data[0] == 0xff && data[1] == 0xfe) ||
                              (data[0] == 0xfe && data[1] == 0xff))) { data += 2; size -= 2; }
        while (size >= 2 && out < capacity - 1) {
            int c = little ? data[0] | (data[1] << 8) : (data[0] << 8) | data[1];
            if (!c) break;
            dst[out++] = c >= 32 && c < 127 ? c : '?';
            data += 2; size -= 2;
        }
    }
    dst[out] = 0;
}

static int read_metadata(FILE *file)
{
    uint8_t header[10];
    int count = FIO_ReadFile(file, header, sizeof(header));
    if (count != 10 || memcmp(header, "ID3", 3)) {
        FIO_SeekSkipFile(file, 0, SEEK_SET);
        return 0;
    }
    uint32_t tag_size = synchsafe(header + 6);
    int major = header[3];
    uint32_t skip = tag_size + 10 + ((major == 4 && (header[5] & 0x10)) ? 10 : 0);
    if (skip > total_bytes) { FIO_SeekSkipFile(file, 0, SEEK_SET); return 0; }
    if ((major == 3 || major == 4) && !(header[5] & 0xc0) && tag_size <= 1024 * 1024) {
        uint32_t remaining = tag_size;
        while (remaining >= 10) {
            uint8_t frame[10];
            if (FIO_ReadFile(file, frame, 10) != 10) break;
            remaining -= 10;
            uint32_t size = major == 4 ? synchsafe(frame + 4) : big_endian(frame + 4);
            if (!size || size > remaining) break;
            if ((!memcmp(frame, "TIT2", 4) || !memcmp(frame, "TPE1", 4)) &&
                !(frame[9] & (major == 4 ? 0x0e : 0xe0))) {
                uint8_t text[256];
                int n = size < sizeof(text) ? size : sizeof(text);
                if (FIO_ReadFile(file, text, n) != n) break;
                if (!memcmp(frame, "TIT2", 4)) copy_tag(title, sizeof(title), text, n);
                else copy_tag(artist, sizeof(artist), text, n);
                if (size > (uint32_t)n) FIO_SeekSkipFile(file, size - n, SEEK_CUR);
            } else FIO_SeekSkipFile(file, size, SEEK_CUR);
            remaining -= size;
        }
    }
    FIO_SeekSkipFile(file, skip, SEEK_SET);
    return skip;
}

static void stopped(void *arg)
{
    (void)arg;
    playing_level = 0;
    audio_active = 0;
}

static int player_stopping(void)
{
    if (RECORDING || ml_shutdown_requested || (!foreground_requested && !allow_background))
        exit_requested = 1;
    return exit_requested;
}

static void leave_player(void)
{
    if (!allow_background) exit_requested = 1;
    foreground_requested = 0;
}

/* Latch even a brief remote recording start while the player is waiting for the card. */
PROP_HANDLER(PROP_MVR_REC_START)
{
    if (running && buf && len >= sizeof(*buf) && buf[0]) exit_requested = 1;
}

static void audio_callback(void *arg)
{
    (void)arg;
    if (player_stopping() || audio_stop) {
        if (!dac_stop_sent) {
            dac_stop_sent = 1;
            StopASIFDMADAC(stopped, 0);
        }
        return;
    }
    if (inflight[0] >= 0) {
        played_samples += slot_size[inflight[0]] / 2;
        slot_state[inflight[0]] = 0;
    }
    inflight[0] = inflight[1];
    playing_level = inflight[0] >= 0 ? slot_level[inflight[0]] : 0;
    if (paused) {
        inflight[1] = -1;
        SetNextASIFDACBuffer(silence, MUSIC_MAX_PCM_VALUES);
    } else if (slot_state[read_slot] == 1) {
        int slot = read_slot;
        slot_state[slot] = 2;
        read_slot = (slot + 1) % PCM_SLOTS;
        inflight[1] = slot;
        SetNextASIFDACBuffer(pcm[slot], slot_size[slot]);
    } else {
        inflight[1] = -1;
        underruns++;
        SetNextASIFDACBuffer(silence, MUSIC_MAX_PCM_VALUES);
    }
}

static void stop_audio(void)
{
    if (!output_owned) return;
    audio_stop = 1;
    while (audio_active) msleep(5);
    output_owned = 0;
    beep_playing = 0;
    if (!ml_shutdown_requested) audio_configure(1);
}

/* Measure the mono program signal before the camera's deliberately low output gain. */
static uint16_t mix_pcm(const int16_t *source, int16_t *output, int samples, int channels, int gain)
{
    uint32_t magnitude = 0;
    if (channels == 2) {
        for (int i = 0; i < samples; i++) {
            int mixed = (int)source[2 * i] + source[2 * i + 1];
            magnitude += mixed < 0 ? -mixed : mixed;
            output[i] = (mixed * gain) / 256;
        }
        magnitude /= 2;
    } else {
        for (int i = 0; i < samples; i++) {
            int sample = source[i];
            magnitude += sample < 0 ? -sample : sample;
            output[i] = (sample * gain) / 128;
        }
    }
    return magnitude / samples;
}

/* Scroll by character while keeping the rendered text inside the label. */
static void marquee(const char *text, unsigned tick, char *out, int capacity, int font)
{
    int length = strlen(text);
    if (bmp_string_width(font, text) <= 500) {
        snprintf(out, capacity, "%s", text);
        return;
    }
    int cycle = length + 4;
    int start = (tick / 2) % cycle;
    for (int i = 0; i < capacity - 1; i++) {
        int pos = (start + i) % cycle;
        out[i] = pos < length ? text[pos] : ' ';
    }
    out[capacity - 1] = 0;
    out[bmp_strlen_clipped(font, out, 500)] = 0;
}

enum { REEL_Y = 226, REEL_PHASES = 144, REEL_FRAME_MS = 80, UI_FRAME_MS = 200 };
enum { HUB_HALF = 24, HUB_SIZE = 2 * HUB_HALF + 1 };
static const int reel_x[] = { 235, 485 };

/* The tape changes radius only 14 times per song. Paint just the annulus. */
static void draw_winding(uint8_t *center, int radius)
{
    int outer_ring = radius - 5, inner_ring = radius - 10;
    for (int y = -55; y <= 55; y++) {
        uint8_t *row = center + y * BMPPITCH;
        for (int x = -55; x <= 55; x++) {
            int d2 = x * x + y * y;
            if (d2 <= 31 * 31 || d2 > 55 * 55) continue;
            int color = d2 <= radius * radius ? COLOR_DARK_ORANGE_MOD : COLOR_BLACK;
            if (ABS(d2 - outer_ring * outer_ring) <= outer_ring ||
                ABS(d2 - inner_ring * inner_ring) <= inner_ring) color = COLOR_GRAY(35);
            row[x] = color;
        }
    }
}

/* Quarter-wave sine in units of 1/256, one entry per 2.5 degrees. */
static int reel_sine(unsigned phase)
{
    static const uint16_t quarter[] = {
        0, 11, 22, 33, 44, 55, 66, 77, 88, 98, 108, 118, 128,
        138, 147, 156, 165, 173, 181, 189, 196, 203, 210, 216,
        222, 227, 232, 237, 241, 244, 247, 250, 252, 254, 255, 256, 256
    };
    unsigned half = phase % (REEL_PHASES / 2);
    int value = quarter[MIN(half, REEL_PHASES / 2 - half)];
    return phase % REEL_PHASES < REEL_PHASES / 2 ? value : -value;
}

static void render_spoke(uint8_t image[HUB_SIZE][HUB_SIZE], unsigned phase)
{
    int ux = reel_sine(phase), uy = -reel_sine(phase + REEL_PHASES / 4);
    int x1 = 8 * ux / 256, x2 = 22 * ux / 256;
    int y1 = 8 * uy / 256, y2 = 22 * uy / 256;
    for (int y = MIN(y1, y2) - 2; y <= MAX(y1, y2) + 2; y++) {
        for (int x = MIN(x1, x2) - 2; x <= MAX(x1, x2) + 2; x++) {
            /* Distances along and across the spoke keep its width constant as it turns. */
            int along = x * ux + y * uy;
            int edge = MIN(along - 8 * 256, 22 * 256 - along);
            int coverage = MIN(edge, 2 * 256 - ABS(x * uy - y * ux));
            if (coverage > 0) {
                int shade = MIN(coverage, 256) * (COLOR_ALMOST_WHITE - COLOR_ALMOST_BLACK) / 256;
                image[y + HUB_HALF][x + HUB_HALF] = COLOR_ALMOST_BLACK + shade;
            }
        }
    }
}

static void draw_hubs(uint8_t *surface, unsigned phase, int full)
{
    static uint8_t images[2][HUB_SIZE][HUB_SIZE];
    static unsigned front;
    uint8_t (*next)[HUB_SIZE] = images[front ^ 1];
    memset(next, 0, sizeof(images[0]));
    for (unsigned i = 0; i < 3; i++) render_spoke(next, phase + i * (REEL_PHASES / 3));

    /* Compose once in RAM. Both hubs receive the finished pixels, with no visible erase pass. */
    for (int y = 0; y < HUB_SIZE; y++) {
        uint8_t *row = surface + (REEL_Y - HUB_HALF + y) * BMPPITCH - HUB_HALF;
        for (int x = 0; x < HUB_SIZE; x++) {
            uint8_t ink = next[y][x];
            if (ink == (full ? 0 : images[front][y][x])) continue;
            row[reel_x[0] + x] = row[reel_x[1] + x] = ink ? ink : COLOR_BLACK;
        }
    }
    front ^= 1;
}

static unsigned reel_phase(uint32_t now)
{
    static uint32_t last_tick, rotation_ms;
    static int was_moving;
    int moving = foreground_requested && audio_active && !paused;
    if (moving && was_moving)
        rotation_ms = (rotation_ms + (now - last_tick)) % (REEL_PHASES * REEL_FRAME_MS);
    last_tick = now;
    was_moving = moving;
    return rotation_ms / REEL_FRAME_MS;
}

static void draw_dynamic(uint8_t *surface, int full)
{
    static const char *const modes[MODE_COUNT] = { "SEQUENCE", "REPEAT ALL", "REPEAT ONE", "SHUFFLE" };
    static int last_winding;
    unsigned tick = (unsigned)get_ms_clock() / UI_FRAME_MS;
    char text[96];
    int progress = total_bytes ? (int)(((uint64_t)played_bytes * 100) / total_bytes) : 0;
    if (progress > 100) progress = 100;
    int elapsed = sample_rate > 0 ? played_samples / sample_rate : 0;
    int duration = estimated_seconds;
    int winding = progress * 14 / 100;
    if (full || winding != last_winding) {
        draw_winding(surface + REEL_Y * BMPPITCH + reel_x[0], 52 - winding);
        draw_winding(surface + REEL_Y * BMPPITCH + reel_x[1], 38 + winding);
        last_winding = winding;
    }

    bmp_fill(COLOR_WHITE, 104, 64, 512, 34);
    marquee(title, tick, text, sizeof(text), FONT_LARGE);
    bmp_printf(FONT(FONT_LARGE, COLOR_BLACK, COLOR_WHITE), 110, 64, "%s", text);
    bmp_fill(COLOR_WHITE, 104, 104, 512, 32);
    marquee(artist, tick, text, sizeof(text), FONT_MED_LARGE);
    bmp_printf(FONT(FONT_MED_LARGE, COLOR_GRAY(30), COLOR_WHITE), 110, 104, "%s", text);

    bmp_fill(COLOR_BLACK, 72, 367, 576, 32);
    bmp_printf(FONT_MED, 72, 369, paused ? "II" : ">", 0);
    bmp_printf(FONT_MONO_20, 110, 373, "%02d:%02d", elapsed / 60, elapsed % 60);
    bmp_fill(COLOR_GRAY(50), 220, 379, 280, 8);
    if (progress) bmp_fill(COLOR_ORANGE, 220, 379, progress * 280 / 100, 8);
    if (duration > 0) bmp_printf(FONT_MONO_20, 515, 373, "~%02d:%02d", duration / 60, duration % 60);
    else bmp_printf(FONT_MONO_20, 515, 373, "--:--");
    bmp_fill(COLOR_BLACK, 72, 405, 576, 27);
    bmp_printf(FONT_MED, 76, 407, "%s%s   VOL %d   DROPS %d", paused ? "PAUSED  " : "",
               notice ? notice : modes[mode_selection % MODE_COUNT],
               output_volume, (int)underruns);
}

static void draw(void)
{
    bmp_fill(COLOR_BLACK, 0, 0, 720, 480);
    bmp_fill(COLOR_WHITE, 44, 25, 632, 327);
    bmp_draw_rect(COLOR_GRAY(45), 44, 25, 631, 326);
    bmp_draw_rect(COLOR_GRAY(65), 68, 50, 583, 99);
    bmp_fill(COLOR_ORANGE, 80, 56, 20, 7);
    bmp_fill(COLOR_ORANGE, 620, 56, 20, 7);
    bmp_fill(COLOR_BLACK, 92, 158, 536, 135);
    bmp_draw_rect(COLOR_ALMOST_WHITE, 92, 158, 535, 134);
    bmp_fill(COLOR_DARK_ORANGE_MOD, 235, 207, 250, 38);
    for (int i = 0; i < COUNT(reel_x); i++) {
        fill_circle(reel_x[i], REEL_Y, 31, COLOR_ALMOST_WHITE);
        fill_circle(reel_x[i], REEL_Y, 25, COLOR_BLACK);
        fill_circle(reel_x[i], REEL_Y, 5, COLOR_ALMOST_WHITE);
    }
    draw_line(170, 350, 200, 306, COLOR_BLACK);
    draw_line(200, 306, 520, 306, COLOR_BLACK);
    draw_line(520, 306, 550, 350, COLOR_BLACK);
    draw_circle(88, 40, 5, COLOR_BLACK);
    draw_circle(632, 40, 5, COLOR_BLACK);
    draw_circle(88, 338, 5, COLOR_BLACK);
    draw_circle(632, 338, 5, COLOR_BLACK);
    bmp_printf(FONT_SMALL, 60, 450, "SET PAUSE   Q MODE   MENU %s   LEFT/RIGHT TRACK   UP/DOWN VOL",
               allow_background ? "HIDE" : "EXIT");
}

static void draw_battery(int force)
{
    int level = GetBatteryLevel();
    if (level < 0 || level > 100) level = -1;
    if (!force && level == last_battery) return;
    last_battery = level;
    bmp_fill(COLOR_BLACK, 590, 0, 96, 24);
    bmp_draw_rect(COLOR_WHITE, 592, 5, 29, 13);
    bmp_fill(COLOR_WHITE, 622, 9, 3, 6);
    if (level > 0)
        bmp_fill(level <= 20 ? COLOR_ORANGE : COLOR_WHITE, 595, 8,
                 (level * 24 + 99) / 100, 8);
    if (level < 0) bmp_printf(FONT_MONO_20, 630, 1, "--%%");
    else bmp_printf(FONT_MONO_20, 630, 1, "%d%%", level);
}

static void draw_clock(int force)
{
    static uint32_t last_read, interval;
    uint32_t now = get_ms_clock();
    if (!force && now - last_read < interval) return;
    struct tm local = { .tm_hour = -1, .tm_min = -1, .tm_sec = -1 };
    LoadCalendarFromRTC(&local);
    last_read = now;
    interval = 1000;
    if ((unsigned)local.tm_hour >= 24 || (unsigned)local.tm_min >= 60) {
        bmp_printf(FONT_MONO_20, 44, 1, "--:--");
        return;
    }
    bmp_printf(FONT_MONO_20, 44, 1, "%02d:%02d", local.tm_hour, local.tm_min);
    if ((unsigned)local.tm_sec < 60) interval = (60 - local.tm_sec) * 1000;
}

static void draw_level_meter(int full)
{
    /* Mean PCM magnitude, from -48 to -3 dB relative to full scale. */
    static const uint16_t thresholds[] = {
        130, 260, 519, 1036, 1642, 2603, 4125, 5827, 8231, 11627, 16423, 23198
    };
    static int previous;
    unsigned level = audio_active && !paused ? playing_level : 0;
    int lit = 0;
    while (lit < COUNT(thresholds) && level >= thresholds[lit]) lit++;
    if (!full && level && previous > lit + 2) lit = previous - 2;
    if (full) {
        bmp_printf(FONT_SMALL, 360 - bmp_string_width(FONT_SMALL, "LEVEL") / 2, 185, "LEVEL");
        bmp_fill(COLOR_BLACK, 300, 213, 120, 26);
        bmp_draw_rect(COLOR_GRAY(45), 300, 213, 119, 25);
    }
    for (int i = 0; i < COUNT(thresholds); i++) {
        if (!full && (i < lit) == (i < previous)) continue;
        int color = COLOR_GRAY(22);
        if (i < lit) color = i < 8 ? COLOR_GREEN1 : i < 10 ? COLOR_YELLOW : COLOR_ORANGE;
        bmp_fill(color, 307 + i * 9, 219, 7, 14);
    }
    previous = lit;
}

enum { FRAME_FULL, FRAME_PLAYBACK, FRAME_IDLE };

static void release_page(void)
{
    if (!page_owned) return;
    if (page_drawn && !ml_shutdown_requested) clrscr();
    page_drawn = 0;
    page_owned = 0;
    menu_redraw_blocked = 0;
    if (!ml_shutdown_requested) {
        menu_set_dirty();
        redraw();
    }
}

static void refresh_player(int frame)
{
    static uint32_t last_ui, last_mini;
    static unsigned drawn_phase;
    static uint8_t *last_surface;
    if (player_stopping()) return;
    uint32_t now = get_ms_clock();
    unsigned phase = reel_phase(now);
    if (!foreground_requested) {
        int leaving = page_owned;
        release_page();
        if (!notice && track_count && (leaving || frame == FRAME_FULL || now - last_mini >= 250)) {
            last_mini = now;
            now_playing_update(title, artist, sample_rate > 0 ? played_samples / sample_rate : 0, paused);
        }
        return;
    }
    uint32_t since_ui = now - last_ui;
    int ui_due = frame == FRAME_PLAYBACK && since_ui >= UI_FRAME_MS;
    if (page_drawn && frame == FRAME_PLAYBACK && !ui_due && phase == drawn_phase) return;
    if ((!page_owned && menu_redraw_blocked) || !display_is_on() ||
        !menu_active_and_not_hidden() || is_menu_help_active() ||
        (launch_menu && !is_menu_entry_selected(launch_menu, "Music Player"))) {
        leave_player();
        release_page();
        return;
    }
    if (!page_owned) {
        now_playing_close();
        if (!foreground_requested || player_stopping()) return;
        page_owned = 1;
        menu_redraw_blocked = 1;
    }
    uint8_t *surface = bmp_vram();
    int full = !page_drawn || frame == FRAME_FULL || surface != last_surface;
    last_surface = surface;
    if (!surface) return;
    if (full) {
        draw();
        page_drawn = 1;
    }
    if (full || (frame == FRAME_PLAYBACK && phase != drawn_phase)) {
        draw_hubs(surface, phase, full);
        drawn_phase = phase;
    }
    if (full || ui_due) {
        draw_dynamic(surface, full);
        draw_level_meter(full);
        last_ui = full ? now : now - since_ui % UI_FRAME_MS;
    }
    if (full || ui_due || frame == FRAME_IDLE) {
        draw_clock(full);
        draw_battery(full);
    }
}

static void wait_on_player(int at_end_of_sequence)
{
    refresh_player(FRAME_FULL);
    while (!exit_requested && !command &&
           (!at_end_of_sequence || mode_selection % MODE_COUNT == MODE_SEQUENCE)) {
        if (!foreground_requested) { exit_requested = 1; break; }
        msleep(100);
        refresh_player(FRAME_IDLE);
    }
}

static int play_track(void)
{
    char path[160];
    notice = NULL;
    snprintf(path, sizeof(path), MUSIC_DIR "%s", tracks[track_index]);
    snprintf(title, sizeof(title), "%s", tracks[track_index]);
    snprintf(artist, sizeof(artist), "Unknown");
    played_bytes = 0;
    played_samples = 0;
    estimated_seconds = 0;
    sample_rate = 0;
    if (FIO_GetFileSize(path, &total_bytes)) return 0;
    FILE *file = FIO_OpenFile(path, O_RDONLY | O_SYNC);
    if (!file || file == (FILE *)-1) return 0;
    int offset = read_metadata(file), buffered = 0, input_pos = 0, eof = 0, started = 0;
    int decoded_any = 0;
    played_bytes = offset;
    read_slot = write_slot = 0;
    memset((void *)slot_state, 0, sizeof(slot_state));
    dac_stop_sent = audio_stop = audio_active = 0;
    underruns = 0;
    music_decoder_init(&decoder);
    refresh_player(FRAME_FULL);
    while (!exit_requested && !command) {
        refresh_player(FRAME_PLAYBACK);
        if (exit_requested) break;
        if ((paused && started) || slot_state[write_slot]) { msleep(5); continue; }
        if (!eof && buffered < INPUT_SIZE - 4096) {
            if (input_pos) {
                memmove(input, input + input_pos, buffered);
                input_pos = 0;
            }
            int n = FIO_ReadFile(file, input + buffered, INPUT_SIZE - buffered);
            if (n <= 0) {
                eof = 1;
                memset(input + buffered, 0, MAD_BUFFER_GUARD);
                buffered += MAD_BUFFER_GUARD;
            } else buffered += n;
        }
        if (!buffered) break;
        music_frame info;
        int samples = music_decode(&decoder, input + input_pos, buffered, decoded_pcm, &info);
        if (!info.frame_bytes || info.frame_bytes > buffered) {
            if (!eof && buffered < INPUT_SIZE - 4096) continue;
            break;
        }
        buffered -= info.frame_bytes;
        input_pos += info.frame_bytes;
        played_bytes += info.frame_bytes;
        if (!samples) continue;
        if (!decoded_any) {
            sample_rate = info.hz;
            channel_count = info.channels;
            unsigned long bitrate = decoder.frame.header.bitrate;
            if (bitrate && total_bytes > (uint32_t)offset)
                estimated_seconds = (uint32_t)(((uint64_t)(total_bytes - offset) * 8) / bitrate);
        }
        if (info.hz != sample_rate || info.channels != channel_count) break;
        decoded_any = 1;
        slot_level[write_slot] = mix_pcm(decoded_pcm, pcm[write_slot], samples, info.channels, output_volume);
        slot_size[write_slot] = samples * sizeof(int16_t);
        slot_state[write_slot] = 1;
        write_slot = (write_slot + 1) % PCM_SLOTS;
        if (!started && slot_state[0] && slot_state[1] && (slot_state[11] || eof)) {
            if (player_stopping()) break;
            if (beep_playing) { notice = "Audio is busy"; break; }
            output_owned = beep_playing = 1;
            SetSamplingRate(sample_rate, 1);
            MEM(0xC0920210) = 4; /* mono signed 16-bit PCM */
            PowerAudioOutput();
            audio_configure(1);
            SetAudioVolumeOut(3);
            if (player_stopping()) break;
            slot_state[0] = slot_state[1] = 2;
            inflight[0] = 0; inflight[1] = 1; read_slot = 2;
            playing_level = slot_level[0];
            audio_active = 1;
            StartASIFDMADAC(pcm[0], slot_size[0], pcm[1], slot_size[1], audio_callback, 0);
            started = 1;
        }
    }
    if (started && !exit_requested && !command) {
        int pending;
        do {
            refresh_player(FRAME_PLAYBACK);
            pending = 0;
            for (int i = 0; i < PCM_SLOTS; i++) if (slot_state[i]) pending = 1;
            msleep(10);
        } while (pending && !exit_requested && !command && audio_active);
    }
    stop_audio();
    if (exit_requested) release_page();
    FIO_CloseFile(file);
    music_decoder_finish(&decoder);
    return started;
}

static void player_task(void *unused)
{
    (void)unused;
    input = fio_malloc(INPUT_SIZE);
    silence = fio_malloc(PCM_BYTES);
    for (int i = 0; i < PCM_SLOTS; i++) pcm[i] = fio_malloc(PCM_BYTES);
    int allocated = input && silence;
    for (int i = 0; i < PCM_SLOTS; i++) if (!pcm[i]) allocated = 0;
    if (!allocated) goto finish;
    memset(silence, 0, PCM_BYTES);
    scan_tracks();
    shuffle_length = 0;
    if (track_index >= track_count) track_index = 0;
    if (!track_count) {
        snprintf(title, sizeof(title), "No MP3 files");
        snprintf(artist, sizeof(artist), "Copy files to ML/MUSIC/");
        notice = "MENU: exit";
        paused = 0;
        played_bytes = total_bytes = estimated_seconds = 0;
        played_samples = underruns = 0;
        wait_on_player(0);
        goto finish;
    }
    if (mode_selection % MODE_COUNT == MODE_SHUFFLE) track_index = rand() % track_count;
    while (!exit_requested) {
        command = CMD_NONE;
        paused = 0;
        int ok = play_track();
        if (exit_requested) break;
        if (!command && !ok) {
            if (!notice) notice = "Cannot play this MP3";
            wait_on_player(0);
        } else if (!command && mode_selection % MODE_COUNT == MODE_SEQUENCE && track_index == track_count - 1) {
            notice = "End of playlist";
            wait_on_player(1);
        }
        if (exit_requested) break;
        unsigned selection = mode_selection;
        int action = command;
        if (action || selection % MODE_COUNT != MODE_ONE_LOOP)
            move_track(action == CMD_PREV ? -1 : 1, selection);
    }
finish:
    stop_audio();
    release_page();
    now_playing_close();
    if (input) fio_free(input);
    if (silence) fio_free(silence);
    for (int i = 0; i < PCM_SLOTS; i++) if (pcm[i]) { fio_free(pcm[i]); pcm[i] = 0; }
    input = NULL; silence = NULL;
    foreground_requested = 0;
    running = 0;
}

static MENU_SELECT_FUNC(start_player)
{
    if (RECORDING || ml_shutdown_requested || (menu_redraw_blocked && !page_owned) ||
        (running && (foreground_requested || exit_requested))) return;
    launch_menu = is_menu_entry_selected("Games", "Music Player") ? "Games" :
                  is_menu_entry_selected("MyMenu", "Music Player") ? "MyMenu" : NULL;
    foreground_requested = 1;
    if (running) return; /* Reopen the existing session without touching its audio buffers. */
    command = CMD_NONE;
    exit_requested = 0;
    running = 1;
    page_owned = 1;
    menu_redraw_blocked = 1;
    if (IS_ERROR(task_create("music7d", 0x1c, 0x10000, player_task, 0))) {
        release_page();
        foreground_requested = 0;
        running = 0;
    }
}

static MENU_SELECT_FUNC(stop_player)
{
    if (running) exit_requested = 1;
}

static unsigned int keys(unsigned int key)
{
    if (!running || exit_requested) return 1;
    /* On the 7D START/STOP is also the photo Live View button. */
    if (key == MODULE_KEY_REC || (key == MODULE_KEY_LV && is_movie_mode()) || RECORDING) {
        exit_requested = 1;
        return 1;
    }
    if (!foreground_requested) return 1;
    switch (key) {
        case MODULE_KEY_MENU: leave_player(); break;
        case MODULE_KEY_PLAY: case MODULE_KEY_TRASH: case MODULE_KEY_INFO:
        case MODULE_KEY_LV: case MODULE_KEY_PICSTYLE:
        case MODULE_KEY_PRESS_HALFSHUTTER: case MODULE_KEY_PRESS_FULLSHUTTER:
        case MODULE_KEY_WHEEL_UP: case MODULE_KEY_WHEEL_DOWN:
        case MODULE_KEY_WHEEL_LEFT: case MODULE_KEY_WHEEL_RIGHT:
        case MODULE_KEY_JOY_CENTER: case MODULE_KEY_PRESS_ZOOMIN:
            leave_player();
            return 1; /* Forward the navigation key to its normal handler. */
        case MODULE_KEY_PRESS_LEFT: command = CMD_PREV; break;
        case MODULE_KEY_PRESS_RIGHT: command = CMD_NEXT; break;
        case MODULE_KEY_PRESS_SET: paused = !paused; break;
        case MODULE_KEY_Q: mode_selection++; break;
        case MODULE_KEY_PRESS_UP:
            if (output_volume < 8) output_volume++;
            break;
        case MODULE_KEY_PRESS_DOWN:
            if (output_volume > 1) output_volume--;
            break;
        case MODULE_KEY_UNPRESS_SET: case MODULE_KEY_UNPRESS_UDLR: break;
        default: return 1;
    }
    return 0;
}

static struct menu_entry player_menu[] = {
    {
        .name = "Music Player", .select = start_player,
        .help = "SET: open player. Q: background playback and stop.",
        .children = (struct menu_entry[]) {
            { .name = "Background play", .priv = (void *)&allow_background, .max = 1,
              .choices = CHOICES("OFF", "ON"), .help = "Keep playing while taking photos. Movies stop the music." },
            { .name = "Stop playback", .select = stop_player, .help = "End the current music session." },
            MENU_EOL
        }
    }
};

static unsigned int init(void)
{
    if (!is_camera("7D", "2.0.3")) return 1;
    menu_add("Games", player_menu, COUNT(player_menu));
    return 0;
}

static unsigned int deinit(void)
{
    if (running) { exit_requested = 1; while (running) msleep(20); }
    menu_remove("Games", player_menu, COUNT(player_menu));
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(init)
    MODULE_DEINIT(deinit)
MODULE_INFO_END()
MODULE_CBRS_START()
    MODULE_CBR(CBR_KEYPRESS, keys, 0)
MODULE_CBRS_END()
MODULE_PROPHANDLERS_START()
    MODULE_PROPHANDLER(PROP_MVR_REC_START)
MODULE_PROPHANDLERS_END()
MODULE_CONFIGS_START()
    MODULE_CONFIG(allow_background)
MODULE_CONFIGS_END()
