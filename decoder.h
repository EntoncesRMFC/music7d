#ifndef MUSIC_DECODER_H
#define MUSIC_DECODER_H
#include <stdint.h>
#include "libmad/fixed.h"
#include "libmad/bit.h"
#include "libmad/timer.h"
#include "libmad/stream.h"
#include "libmad/frame.h"
#include "libmad/synth.h"
#define MUSIC_MAX_SAMPLES 1152
#define MUSIC_MAX_PCM_VALUES (MUSIC_MAX_SAMPLES * 2)
typedef struct {
    struct mad_stream stream;
    struct mad_frame frame;
    struct mad_synth synth;
} music_decoder;
typedef struct { int frame_bytes, channels, hz; } music_frame;
void music_decoder_init(music_decoder *decoder);
void music_decoder_finish(music_decoder *decoder);
int music_decode(music_decoder *decoder, const uint8_t *data, int size,
                 int16_t *pcm, music_frame *info);
#endif
