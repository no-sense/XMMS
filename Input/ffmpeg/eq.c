/*  XMMS - FFmpeg input plugin
 *  Copyright (C) 2026  Eric Koldeweij
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 */

/*
 * 10-band equalizer: one peaking filter per XMMS band
 * (RBJ audio EQ cookbook biquads), for up to 8 channels.
 *
 * Gain scale: a slider value v (band + preamp) multiplies the amplitude
 * by 2^(v / 10), i.e. 0.602 * v dB; +-20 on the sliders is +-12 dB.
 */
#include <math.h>
#include <string.h>
#include <pthread.h>
#include "ffmpeg.h"

#define EQ_BANDS    10
#define EQ_CHANNELS 8
#define EQ_Q        1.2

static const double band_freq[EQ_BANDS] =
{60, 170, 310, 600, 1000, 3000, 6000, 12000, 14000, 16000};

struct biquad
{
    double   b0, b1, b2, a1, a2;
    double   x1[EQ_CHANNELS], x2[EQ_CHANNELS], y1[EQ_CHANNELS], y2[EQ_CHANNELS];
    gboolean used;
};

static pthread_mutex_t eq_mutex = PTHREAD_MUTEX_INITIALIZER;
static gboolean        eq_on    = FALSE;
static float           eq_gain[EQ_BANDS];   /* slider values, -20..20 */
static float           eq_preamp;
static double          eq_preamp_mul = 1.0;
static int             eq_rate, eq_channels;
static struct biquad   eq_filter[EQ_BANDS];

static double slider_to_db(double value)
{
    return value * 20.0 * log10(2.0) / 10.0;
}

/* Call with eq_mutex held */
static void clear_band(struct biquad* f)
{
    memset(f->x1, 0, sizeof(f->x1));
    memset(f->x2, 0, sizeof(f->x2));
    memset(f->y1, 0, sizeof(f->y1));
    memset(f->y2, 0, sizeof(f->y2));
}

/* Call with eq_mutex held */
static void clear_state(void)
{
    int i;

    for (i = 0; i < EQ_BANDS; i++)
    {
        clear_band(&eq_filter[i]);
    }
}

/* Call with eq_mutex held */
static void compute_filters(void)
{
    int i;

    eq_preamp_mul = pow(2.0, eq_preamp / 10.0);

    for (i = 0; i < EQ_BANDS; i++)
    {
        struct biquad* f   = &eq_filter[i];
        gboolean       was = f->used;
        double         A, w0, alpha, a0;

        /* Skip flat bands and bands at or above Nyquist */
        f->used = eq_rate > 0 && eq_gain[i] != 0.0 &&
                  band_freq[i] < 0.45 * eq_rate;

        if (!f->used)
        {
            continue;
        }

        /* A band that was off has old samples in its state: no click */
        if (!was)
        {
            clear_band(f);
        }

        A     = pow(10.0, slider_to_db(eq_gain[i]) / 40.0);
        w0    = 2.0 * G_PI * band_freq[i] / eq_rate;
        alpha = sin(w0) / (2.0 * EQ_Q);
        a0    = 1.0 + alpha / A;
        f->b0 = (1.0 + alpha * A) / a0;
        f->b1 = -2.0 * cos(w0) / a0;
        f->b2 = (1.0 - alpha * A) / a0;
        f->a1 = -2.0 * cos(w0) / a0;
        f->a2 = (1.0 - alpha / A) / a0;
    }
}

/* InputPlugin set_eq(): from the GUI thread, at any time */
void ffmpeg_set_eq(int on, float preamp, float* band)
{
    int i;

    pthread_mutex_lock(&eq_mutex);

    if (on && !eq_on)
    {
        clear_state();
    }

    eq_on     = on;
    eq_preamp = preamp;

    for (i = 0; i < EQ_BANDS; i++)
    {
        eq_gain[i] = band[i];
    }

    compute_filters();
    pthread_mutex_unlock(&eq_mutex);
}

/* Output format (re)opened: new rate or channel count */
void ffmpeg_eq_setup(int rate, int channels)
{
    pthread_mutex_lock(&eq_mutex);
    eq_rate     = rate;
    eq_channels = CLAMP(channels, 1, EQ_CHANNELS);
    compute_filters();
    clear_state();
    pthread_mutex_unlock(&eq_mutex);
}

/* After a seek: don't ring with the old signal */
void ffmpeg_eq_reset(void)
{
    pthread_mutex_lock(&eq_mutex);
    clear_state();
    pthread_mutex_unlock(&eq_mutex);
}

/*
 * TRUE if the equalizer changes the samples.  All bands and the preamp
 * at 0 count as off, so lossless files stay bit-exact.
 */
gboolean ffmpeg_eq_active(void)
{
    gboolean active = FALSE;
    int      i;

    pthread_mutex_lock(&eq_mutex);

    if (eq_on && eq_rate > 0)
    {
        active = eq_preamp_mul != 1.0;

        for (i = 0; i < EQ_BANDS && !active; i++)
        {
            active = eq_filter[i].used;
        }
    }

    pthread_mutex_unlock(&eq_mutex);
    return active;
}

/* Equalize 'frames' interleaved frames in place; nothing if it is off */
void ffmpeg_eq_process(gdouble* samples, int frames)
{
    int i, n, c;

    pthread_mutex_lock(&eq_mutex);

    if (!eq_on || eq_rate <= 0)
    {
        pthread_mutex_unlock(&eq_mutex);
        return;
    }

    for (i = 0; i < EQ_BANDS; i++)
    {
        struct biquad* f = &eq_filter[i];

        if (!f->used)
        {
            continue;
        }

        for (c = 0; c < eq_channels; c++)
        {
            double   x1 = f->x1[c], x2 = f->x2[c], y1 = f->y1[c], y2 = f->y2[c];
            gdouble* s = samples + c;

            for (n = 0; n < frames; n++, s += eq_channels)
            {
                double x = *s == *s ? *s : 0.0;     /* NaN would stick */
                double y = f->b0 * x + f->b1 * x1 + f->b2 * x2 - f->a1 * y1 - f->a2 * y2;

                if (fabs(y) < 1e-20)                /* no denormals in silence */
                {
                    y = 0.0;
                }

                x2 = x1;
                x1 = x;
                y2 = y1;
                y1 = y;
                *s = y;
            }

            f->x1[c] = x1;
            f->x2[c] = x2;
            f->y1[c] = y1;
            f->y2[c] = y2;
        }
    }

    if (eq_preamp_mul != 1.0)
    {
        for (n = 0; n < frames * eq_channels; n++)
        {
            samples[n] *= eq_preamp_mul;
        }
    }

    pthread_mutex_unlock(&eq_mutex);
}
