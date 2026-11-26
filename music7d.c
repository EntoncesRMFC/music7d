#include <module.h>
#include <dryos.h>
#include <bmp.h>
#include <menu.h>
#include <fio-ml.h>
#include <string.h>
#include <stdint.h>
#include "decoder.h"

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

static char tracks[TRACK_LIMIT][NAME_SIZE];
static int track_count, track_index, play_mode;
static volatile int running, command, audio_active, audio_stop;
static volatile int output_volume = 4, paused;
static volatile unsigned int underruns, played_samples;
static uint32_t estimated_seconds;
static volatile int slot_state[PCM_SLOTS];
static int slot_size[PCM_SLOTS];
static int16_t *pcm[PCM_SLOTS], *silence;
static int inflight[2], read_slot, write_slot;
static uint8_t *input;
static music_decoder decoder;
static int16_t decoded_pcm[MUSIC_MAX_PCM_VALUES];
static char title[96], artist[96], status[96];
static uint32_t played_bytes, total_bytes;
static int sample_rate, channel_count;

enum { CMD_NONE, CMD_EXIT, CMD_PREV, CMD_NEXT, CMD_RESTART };
enum { MODE_SEQUENCE, MODE_LIST_LOOP, MODE_ONE_LOOP };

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
    audio_active = 0;
}

static void audio_callback(void *arg)
{
    (void)arg;
    if (audio_stop) {
        StopASIFDMADAC(stopped, 0);
        return;
    }
    if (inflight[0] >= 0) {
        played_samples += slot_size[inflight[0]] / 2;
        slot_state[inflight[0]] = 0;
    }
    inflight[0] = inflight[1];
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
    if (audio_active) {
        audio_stop = 1;
        while (audio_active) msleep(10);
        beep_playing = 0;
        audio_configure(1);
    }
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

/* 32 angular positions at 200 ms per frame give a 6.4-second rotation. */
static void reel(int x, int y, unsigned phase, int tape_radius)
{
    static const signed char xs[32] = {
        0, 5, 10, 14, 18, 22, 24, 25, 26, 25, 24, 22, 18, 14, 10, 5,
        0, -5, -10, -14, -18, -22, -24, -25, -26, -25, -24, -22, -18, -14, -10, -5
    };
    static const signed char ys[32] = {
        -26, -25, -24, -22, -18, -14, -10, -5, 0, 5, 10, 14, 18, 22, 24, 25,
        26, 25, 24, 22, 18, 14, 10, 5, 0, -5, -10, -14, -18, -22, -24, -25
    };
    fill_circle(x, y, 55, COLOR_BLACK);
    fill_circle(x, y, tape_radius, COLOR_DARK_ORANGE_MOD);
    draw_circle(x, y, tape_radius - 5, COLOR_GRAY(35));
    draw_circle(x, y, tape_radius - 10, COLOR_GRAY(35));
    fill_circle(x, y, 31, COLOR_ALMOST_WHITE);
    fill_circle(x, y, 25, COLOR_BLACK);
    for (int i = 0; i < 3; i++) {
        int n = (phase + i * 11) & 31;
        int x1 = x + xs[n] / 3, y1 = y + ys[n] / 3;
        int x2 = x + xs[n] * 23 / 26, y2 = y + ys[n] * 23 / 26;
        draw_line(x1, y1, x2, y2, COLOR_ALMOST_WHITE);
        draw_line(x1 + 1, y1, x2 + 1, y2, COLOR_ALMOST_WHITE);
        draw_line(x1 - 1, y1, x2 - 1, y2, COLOR_ALMOST_WHITE);
    }
    fill_circle(x, y, 5, COLOR_ALMOST_WHITE);
}

static void draw_dynamic(void)
{
    static const char *modes[] = { "SEQUENCE", "REPEAT ALL", "REPEAT ONE" };
    static unsigned phase;
    unsigned tick = (unsigned)get_ms_clock() / 200;
    char text[96];
    int progress = total_bytes ? (int)(((uint64_t)played_bytes * 100) / total_bytes) : 0;
    if (progress > 100) progress = 100;
    int elapsed = sample_rate > 0 ? played_samples / sample_rate : 0;
    int duration = estimated_seconds;
    if (audio_active && !paused) phase = (phase + 1) & 31;

    bmp_fill(COLOR_WHITE, 104, 64, 512, 34);
    marquee(title, tick, text, sizeof(text), FONT_LARGE);
    bmp_printf(FONT(FONT_LARGE, COLOR_BLACK, COLOR_WHITE), 110, 64, "%s", text);
    bmp_fill(COLOR_WHITE, 104, 104, 512, 32);
    marquee(artist, tick, text, sizeof(text), FONT_MED_LARGE);
    bmp_printf(FONT(FONT_MED_LARGE, COLOR_GRAY(30), COLOR_WHITE), 110, 104, "%s", text);

    reel(235, 226, phase, 52 - progress * 14 / 100);
    reel(485, 226, phase, 38 + progress * 14 / 100);
    bmp_fill(COLOR_BLACK, 72, 367, 576, 32);
    bmp_printf(FONT_MED, 72, 369, paused ? "II" : ">", 0);
    bmp_printf(FONT_MONO_20, 110, 373, "%02d:%02d", elapsed / 60, elapsed % 60);
    bmp_fill(COLOR_GRAY(50), 220, 379, 280, 8);
    if (progress) bmp_fill(COLOR_ORANGE, 220, 379, progress * 280 / 100, 8);
    if (duration > 0) bmp_printf(FONT_MONO_20, 515, 373, "~%02d:%02d", duration / 60, duration % 60);
    else bmp_printf(FONT_MONO_20, 515, 373, "--:--");
    bmp_fill(COLOR_BLACK, 72, 405, 576, 27);
    bmp_printf(FONT_MED, 76, 407, "%s   VOL %d   DROPS %d",
               paused ? "PAUSED" : (status[0] == 'C' || !track_count ? status : modes[play_mode]),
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
    draw_line(170, 350, 200, 306, COLOR_BLACK);
    draw_line(200, 306, 520, 306, COLOR_BLACK);
    draw_line(520, 306, 550, 350, COLOR_BLACK);
    draw_circle(88, 40, 5, COLOR_BLACK);
    draw_circle(632, 40, 5, COLOR_BLACK);
    draw_circle(88, 338, 5, COLOR_BLACK);
    draw_circle(632, 338, 5, COLOR_BLACK);
    bmp_printf(FONT_SMALL, 60, 450, "SET PAUSE   Q MODE   MENU EXIT   LEFT/RIGHT TRACK   UP/DOWN VOL");
    draw_dynamic();
}

static int play_track(void)
{
    char path[160];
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
    uint32_t last_draw = 0;
    played_bytes = offset;
    read_slot = write_slot = 0;
    memset((void *)slot_state, 0, sizeof(slot_state));
    audio_stop = audio_active = 0;
    underruns = 0;
    music_decoder_init(&decoder);
    snprintf(status, sizeof(status), "Decoding...");
    draw();
    while (!command) {
        uint32_t now = get_ms_clock();
        if ((uint32_t)(now - last_draw) >= 200) { draw_dynamic(); last_draw = now; }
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
        /* Hold the camera output at a known audible setting and adjust PCM gain. */
        int gain = output_volume;
        int16_t *output = pcm[write_slot];
        if (info.channels == 2) {
            for (int i = 0; i < samples; i++)
                output[i] = (((int32_t)decoded_pcm[2 * i] + decoded_pcm[2 * i + 1]) * gain) / 256;
        } else {
            for (int i = 0; i < samples; i++) output[i] = ((int32_t)decoded_pcm[i] * gain) / 128;
        }
        slot_size[write_slot] = samples * sizeof(*output);
        slot_state[write_slot] = 1;
        write_slot = (write_slot + 1) % PCM_SLOTS;
        if (!started && slot_state[0] && slot_state[1] && (slot_state[11] || eof)) {
            if (beep_playing) { snprintf(status, sizeof(status), "Audio is busy"); break; }
            beep_playing = 1;
            SetSamplingRate(sample_rate, 1);
            MEM(0xC0920210) = 4; /* mono signed 16-bit PCM */
            PowerAudioOutput();
            audio_configure(1);
            SetAudioVolumeOut(3);
            slot_state[0] = slot_state[1] = 2;
            inflight[0] = 0; inflight[1] = 1; read_slot = 2;
            audio_active = 1;
            StartASIFDMADAC(pcm[0], slot_size[0], pcm[1], slot_size[1], audio_callback, 0);
            started = 1;
            snprintf(status, sizeof(status), "Playing %d Hz", sample_rate);
        }
    }
    if (started && !command) {
        int pending;
        do {
            uint32_t now = get_ms_clock();
            if ((uint32_t)(now - last_draw) >= 200) { draw_dynamic(); last_draw = now; }
            pending = 0;
            for (int i = 0; i < PCM_SLOTS; i++) if (slot_state[i]) pending = 1;
            msleep(10);
        } while (pending && !command && audio_active);
    }
    stop_audio();
    FIO_CloseFile(file);
    music_decoder_finish(&decoder);
    return started;
}

static void player_task(void *unused)
{
    (void)unused;
    menu_redraw_blocked = 1;
    input = fio_malloc(INPUT_SIZE);
    silence = fio_malloc(PCM_BYTES);
    for (int i = 0; i < PCM_SLOTS; i++) pcm[i] = fio_malloc(PCM_BYTES);
    int allocated = input && silence;
    for (int i = 0; i < PCM_SLOTS; i++) if (!pcm[i]) allocated = 0;
    if (!allocated) { snprintf(status, sizeof(status), "Memory allocation failed"); goto finish; }
    memset(silence, 0, PCM_BYTES);
    scan_tracks();
    if (!track_count) {
        snprintf(title, sizeof(title), "No MP3 files");
        snprintf(artist, sizeof(artist), "Copy files to ML/MUSIC/");
        snprintf(status, sizeof(status), "MENU: exit");
        draw();
        while (!command) msleep(100);
        goto finish;
    }
    while (command != CMD_EXIT) {
        command = CMD_NONE;
        paused = 0;
        int ok = play_track();
        if (command == CMD_EXIT) break;
        if (command == CMD_PREV) track_index = (track_index + track_count - 1) % track_count;
        else if (command == CMD_NEXT) track_index = (track_index + 1) % track_count;
        else if (command == CMD_RESTART) { }
        else if (!ok) {
            snprintf(status, sizeof(status), "Cannot play this MP3");
            draw();
            while (!command) msleep(100);
            if (command == CMD_EXIT) break;
            if (command == CMD_NEXT) track_index = (track_index + 1) % track_count;
            if (command == CMD_PREV) track_index = (track_index + track_count - 1) % track_count;
        } else if (play_mode == MODE_ONE_LOOP) { }
        else if (++track_index >= track_count) {
            track_index = 0;
            if (play_mode == MODE_SEQUENCE) {
                snprintf(status, sizeof(status), "End of playlist");
                draw();
                while (!command) msleep(100);
                if (command == CMD_EXIT) break;
                if (command == CMD_PREV) track_index = track_count - 1;
                else if (command == CMD_NEXT && track_count > 1) track_index = 1;
            }
        }
    }
finish:
    stop_audio();
    if (input) fio_free(input);
    if (silence) fio_free(silence);
    for (int i = 0; i < PCM_SLOTS; i++) if (pcm[i]) { fio_free(pcm[i]); pcm[i] = 0; }
    input = NULL; silence = NULL;
    clrscr();
    menu_redraw_blocked = 0;
    running = 0;
}

static MENU_SELECT_FUNC(start_player)
{
    if (running) return;
    running = 1;
    command = CMD_NONE;
    if (IS_ERROR(task_create("music7d", 0x1c, 0x10000, player_task, 0))) running = 0;
}

static unsigned int keys(unsigned int key)
{
    if (!running) return 1;
    switch (key) {
        case MODULE_KEY_MENU: command = CMD_EXIT; break;
        case MODULE_KEY_PRESS_LEFT: command = CMD_PREV; break;
        case MODULE_KEY_PRESS_RIGHT: command = CMD_NEXT; break;
        case MODULE_KEY_PRESS_SET: paused = !paused; break;
        case MODULE_KEY_Q: play_mode = (play_mode + 1) % 3; break;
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
    { .name = "Music Player", .select = start_player, .help = "Play MP3 files from ML/MUSIC" }
};

static unsigned int init(void)
{
    if (!is_camera("7D", "2.0.3")) return 1;
    menu_add("Games", player_menu, COUNT(player_menu));
    return 0;
}

static unsigned int deinit(void)
{
    if (running) { command = CMD_EXIT; while (running) msleep(20); }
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
