/*
 *  Copyright (C) 2026  Eric Koldeweij <eric at no-sense.net>
 *  Copyright (C) 2001-2003  Haavard Kvaalen <havardk@xmms.org>
 *
 *  Licensed under GNU LGPL version 2.
 *
 * Built-in resampler (linear interpolation) for xmms_convert_resample().
 */

#include "config.h"
#include "resampler.h"

/* Carried between calls (see resample_s32()) */
struct resampler_state{
    gint64  resample_idx;               /* input frame of the next output frame */
    guint64 resample_num;               /* its fraction: resample_num / ofreq */
    int     resample_nch;               /* channels in resample_last, 0 = none */
    gint32  resample_last[8];           /* last input frame of the previous call */
};

void resampler_reset(struct resampler_state** state)
{
    g_free(*state);
    *state = NULL;
}

#define RESAMPLE_MAX_CH ((int) G_N_ELEMENTS(((struct resampler_state*) 0)->resample_last))

static inline gint64 resample_read(const guint8* p, gboolean big_endian)
{
    return big_endian ? (gint32) HR_READ_S32BE(p) : (gint32) HR_READ_S32LE(p);
}

/*
 * 32-bit resampling with linear interpolation
 */
int resample_s32(struct resampler_state** state, struct buffer* out_buf,
                 void** data, int length, int ifreq, int ofreq,
                 int nch, gboolean big_endian)
{
    struct resampler_state* st;
    const guint8*           in    = *data;
    guint8*                 out;
    int                     frame = 4 * nch;
    gint64                  in_frames, idx;
    guint64                 num, max_out, n = 0;
    gboolean                have_last;
    int                     c;

    if (ifreq <= 0 || ofreq <= 0 || nch < 1 || length < frame)
    {
        return 0;
    }

    if (!*state)
    {
        *state = g_new0(struct resampler_state, 1);
    }

    st        = *state;
    in_frames = length / frame;
    have_last = nch <= RESAMPLE_MAX_CH && st->resample_nch == nch;
    idx       = have_last ? st->resample_idx : 0;
    num       = have_last ? st->resample_num : 0;

    if (num >= (guint64) ofreq)         /* the rate changed */
    {
        num = 0;
    }

    /* Upper bound of the output: idx >= -1 */
    max_out = (guint64) in_frames * ofreq / ifreq + 2;

    if (max_out * frame > G_MAXINT)
    {
        return 0;
    }

    out = convert_get_buffer(out_buf, max_out * frame);

    while (idx + 1 < in_frames)
    {
        for (c = 0; c < nch; c++)
        {
            /* Frame -1 is the last one of the previous call */
            gint64  va = idx < 0 ? st->resample_last[c] :
                         resample_read(in + idx * frame + 4 * c, big_endian);
            gint64  vb = resample_read(in + (idx + 1) * frame + 4 * c, big_endian);
            guint32 v  = (guint32) (gint32) (va + (vb - va) * (gint64) num / ofreq);

            if (big_endian)
            {
                HR_WRITE_S32BE(out + n * frame + 4 * c, v);
            }
            else
            {
                HR_WRITE_S32LE(out + n * frame + 4 * c, v);
            }
        }

        n++;
        num += ifreq;
        idx += num / ofreq;
        num %= ofreq;
    }

    /* Carry the position (now relative to the next buffer) and the last frame */
    st->resample_idx = idx - in_frames;
    st->resample_num = num;

    if (nch <= RESAMPLE_MAX_CH)
    {
        for (c = 0; c < nch; c++)
        {
            st->resample_last[c] = resample_read(in + (in_frames - 1) * frame + 4 * c, big_endian);
        }

        st->resample_nch = nch;
    }
    else
    {
        st->resample_nch = 0;
    }

    if (n == 0)
    {
        return 0;
    }

    *data = out;
    return (int) (n * frame);
}
