/* A voice removal plugin
 * by Anders Carlsson <andersca@gnu.org> */

#include "voice.h"
#include "xmms/i18n.h"
#include "libxmms/xconvert.h"

static void cleanup(void);
static int  mod_samples(gpointer* d, gint length, AFormat afmt, gint srate, gint nch);
static void query_format(AFormat* fmt, gint* rate, gint* nch);

/* The block being processed, as gint32 */
static gint32* work;
static gint    work_size;

EffectPlugin   voice_ep =
{
    NULL,
    NULL,
    NULL,     /* Description */
    NULL,
    cleanup,
    voice_about,
    NULL,
    mod_samples,
    query_format
};

EffectPlugin* get_eplugin_info(void)
{
    voice_ep.description = g_strdup_printf(_("Voice removal plugin %s"), VERSION);
    return &voice_ep;
}

/*
 * Works on every sample format: the samples are converted to full-scale
 * gint32, processed, and converted back to the same format.
 */
static int mod_samples(gpointer* d, gint length, AFormat afmt, gint srate, gint nch)
{
    gint   i, samples, bps;
    gint64 left, right;

    (void) srate;

    bps = xmms_format_bytes(afmt);

    if (bps == 0 || nch != 2)
    {
        return length;
    }

    /* Whole frames only */
    samples = length / (bps * 2) * 2;

    if (samples <= 0)
    {
        return length;
    }

    if (samples > work_size)
    {
        work      = g_renew(gint32, work, samples);
        work_size = samples;
    }

    xmms_convert_to_s32(afmt, *d, work, samples);

    for (i = 0; i < samples; i += 2)
    {
        left        = (gint64) work[i + 1] - work[i];
        right       = (gint64) work[i] - work[i + 1];
        work[i]     = (gint32) CLAMP(left, G_MININT32, G_MAXINT32);
        work[i + 1] = (gint32) CLAMP(right, G_MININT32, G_MAXINT32);
    }

    xmms_convert_from_s32(afmt, work, *d, samples);

    return length;
}

/* This plugin does not change the format, pass data unchanged */
static void query_format(AFormat* fmt, gint* rate, gint* nch)
{
    (void) fmt;
    (void) rate;
    (void) nch;
}

static void cleanup(void)
{
    g_free(work);
    work      = NULL;
    work_size = 0;
}
