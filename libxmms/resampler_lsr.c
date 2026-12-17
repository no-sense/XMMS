/*
 *  Copyright (C) 2026  Eric Koldeweij <eric at no-sense.net>
 *
 *  Licensed under GNU LGPL version 2.
 *
 * resampler using libsamplerate
 */

#include "config.h"
#include <samplerate.h>
#include "resampler.h"

#define S32_SCALE ((double) (1u << 31)) /* 2^31 */

/* Carried between calls (see resample_s32()) */
struct resampler_state{
    SRC_STATE*    src;
    int           nch, ifreq, ofreq;    /* what src was made for */
    struct buffer in, out;              /* float samples for src_process() */
};

void resampler_reset(struct resampler_state** state)
{
    struct resampler_state* st = *state;

    if (!st)
    {
        return;
    }

    if (st->src)
    {
        src_delete(st->src);
    }

    convert_get_buffer(&st->in, 0);
    convert_get_buffer(&st->out, 0);
    g_free(st);
    *state = NULL;
}

/*
 * 32-bit resampling with libsamplerate (SRC_SINC_MEDIUM_QUALITY)
 * Far better in quality than the built-in resampler but uses
 * more CPU resources
 */
int resample_s32(struct resampler_state** state, struct buffer* out_buf,
                 void** data, int length, int ifreq, int ofreq,
                 int nch, gboolean big_endian)
{
    struct resampler_state* st;
    const guint8*           in    = *data;
    int                     frame = 4 * nch;
    long                    in_frames, used = 0, n = 0, out_cap;
    float*                  fin;
    float*                  fout;
    guint8*                 out;
    SRC_DATA                sd;
    long                    i;
    int                     err;

    if (ifreq <= 0 || ofreq <= 0 || nch < 1 || length < frame)
    {
        return 0;
    }

    if (*state && ((*state)->nch != nch || (*state)->ifreq != ifreq || (*state)->ofreq != ofreq))
    {
        resampler_reset(state);
    }

    if (!*state)
    {
        SRC_STATE* src = src_new(SRC_SINC_MEDIUM_QUALITY, nch, &err);

        if (!src)
        {
            g_warning("libsamplerate: %s", src_strerror(err));
            return 0;
        }

        *state          = g_new0(struct resampler_state, 1);
        (*state)->src   = src;
        (*state)->nch   = nch;
        (*state)->ifreq = ifreq;
        (*state)->ofreq = ofreq;
    }

    st        = *state;
    in_frames = length / frame;
    fin       = convert_get_buffer(&st->in, (size_t) in_frames * nch * sizeof(float));

    for (i = 0; i < in_frames * nch; i++)
    {
        const guint8* p = in + i * 4;
        gint32        v = big_endian ? (gint32) HR_READ_S32BE(p) : (gint32) HR_READ_S32LE(p);

        fin[i] = v / S32_SCALE;
    }

    /* Room for this buffer plus what the filter still holds; grown below */
    out_cap = (long) ((gint64) in_frames * ofreq / ifreq) + 64;
    fout    = convert_get_buffer(&st->out, (size_t) out_cap * nch * sizeof(float));

    while (used < in_frames)
    {
        if (n == out_cap)
        {
            out_cap *= 2;
            fout     = convert_get_buffer(&st->out, (size_t) out_cap * nch * sizeof(float));
        }

        sd.data_in       = fin + used * nch;
        sd.input_frames  = in_frames - used;
        sd.data_out      = fout + n * nch;
        sd.output_frames = out_cap - n;
        sd.end_of_input  = 0;
        sd.src_ratio     = (double) ofreq / ifreq;

        if ((err = src_process(st->src, &sd)) != 0)
        {
            g_warning("libsamplerate: %s", src_strerror(err));
            resampler_reset(state);
            return 0;
        }

        if (sd.input_frames_used == 0 && sd.output_frames_gen == 0)
        {
            break;
        }

        used += sd.input_frames_used;
        n    += sd.output_frames_gen;
    }

    if (n == 0 || (gint64) n * frame > G_MAXINT)
    {
        return 0;
    }

    out = convert_get_buffer(out_buf, (size_t) n * frame);

    for (i = 0; i < n * nch; i++)
    {
        /* Clip: the filter can overshoot full scale */
        double  f = fout[i] * S32_SCALE;
        guint32 v = (guint32) (gint32) (f >= (S32_SCALE - 1) ? (S32_SCALE - 1) :
                                        f <= (-S32_SCALE) ? (-S32_SCALE) : f);

        if (big_endian)
        {
            HR_WRITE_S32BE(out + i * 4, v);
        }
        else
        {
            HR_WRITE_S32LE(out + i * 4, v);
        }
    }

    *data = out;
    return (int) (n * frame);
}
