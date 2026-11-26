#include "decoder.h"
#include <string.h>

void music_decoder_init(music_decoder *decoder)
{
    mad_stream_init(&decoder->stream);
    mad_frame_init(&decoder->frame);
    mad_synth_init(&decoder->synth);
}

void music_decoder_finish(music_decoder *decoder)
{
    mad_frame_finish(&decoder->frame);
    mad_stream_finish(&decoder->stream);
}

static int16_t to_pcm(mad_fixed_t sample)
{
    if (sample >= MAD_F_ONE) sample = MAD_F_ONE - 1;
    else if (sample < -MAD_F_ONE) sample = -MAD_F_ONE;
    return (int16_t)(sample >> (MAD_F_FRACBITS + 1 - 16));
}

int music_decode(music_decoder *decoder, const uint8_t *data, int size,
                 int16_t *pcm, music_frame *info)
{
    memset(info, 0, sizeof(*info));
    mad_stream_buffer(&decoder->stream, data, size);
    if (mad_frame_decode(&decoder->frame, &decoder->stream) != 0) {
        if (MAD_RECOVERABLE(decoder->stream.error) && decoder->stream.next_frame > data)
            info->frame_bytes = decoder->stream.next_frame - data;
        return 0;
    }
    info->frame_bytes = decoder->stream.next_frame - data;
    mad_synth_frame(&decoder->synth, &decoder->frame);
    info->channels = decoder->synth.pcm.channels;
    info->hz = decoder->synth.pcm.samplerate;
    int samples = decoder->synth.pcm.length;
    for (int i = 0; i < samples; i++) {
        pcm[i * info->channels] = to_pcm(decoder->synth.pcm.samples[0][i]);
        if (info->channels == 2)
            pcm[i * 2 + 1] = to_pcm(decoder->synth.pcm.samples[1][i]);
    }
    return samples;
}
