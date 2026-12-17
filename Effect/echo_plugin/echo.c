#include "config.h"

#include <xmms/plugin.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <gtk/gtk.h>
#include "libxmms/configfile.h"
#include "libxmms/xconvert.h"
#include "echo.h"
#include "xmms/i18n.h"

static void init(void);
static void cleanup(void);
static int  mod_samples(gpointer* d, gint length, AFormat afmt, gint srate, gint nch);

#define MAX_SRATE          96000
#define MAX_CHANNELS       8
#define BUFFER_FRAMES      (MAX_SRATE * MAX_DELAY / 1000)
#define BUFFER_SAMPLES_ALL (BUFFER_FRAMES * MAX_CHANNELS)
#define BUFFER_BYTES       (BUFFER_SAMPLES_ALL * sizeof(gint32))

EffectPlugin echo_ep =
{
    NULL,
    NULL,
    NULL,     /* Description */
    init,
    cleanup,
    echo_about,
    echo_configure,
    mod_samples,
    NULL
};

/* Echo memory, full-scale gint32 whatever the format */
static gint32* buffer = NULL;
/* The block being processed, as gint32 */
static gint32* work   = NULL;
static gint    work_size;
gint           echo_delay = 500, echo_feedback = 50, echo_volume = 50;
gboolean       echo_surround_enable = FALSE;
static int     w_ofs;

EffectPlugin* get_eplugin_info(void)
{
    echo_ep.description = g_strdup_printf(_("Echo Plugin %s"), VERSION);
    return &echo_ep;
}

static void init(void)
{
    ConfigFile* cfg;

    cfg = xmms_cfg_open_default_file();
    xmms_cfg_read_int(cfg, "echo_plugin", "delay", &echo_delay);
    xmms_cfg_read_int(cfg, "echo_plugin", "feedback", &echo_feedback);
    xmms_cfg_read_int(cfg, "echo_plugin", "volume", &echo_volume);
    xmms_cfg_read_boolean(cfg, "echo_plugin", "enable_surround", &echo_surround_enable);
    xmms_cfg_free(cfg);

    /* make sure delay is within acceptable parameters
     * to avoid crashes */
    echo_delay = CLAMP(echo_delay, 0, MAX_DELAY);
}

static void cleanup(void)
{
    g_free(buffer);
    buffer    = NULL;
    g_free(work);
    work      = NULL;
    work_size = 0;
}

/*
 * Works on every sample format: the samples are converted to full-scale
 * gint32, processed, and converted back to the same format, so the
 * output format is always the input format.
 */
static int mod_samples(gpointer* d, gint length, AFormat afmt, gint srate, gint nch)
{
    gint        i, samples, r_ofs, fb_div, delay, bps;
    gint64      in, out, buf;
    static gint old_srate, old_nch;

    bps = xmms_format_bytes(afmt);

    if (bps == 0 || nch < 1 || srate < 1)
    {
        return length;
    }

    delay = (srate * echo_delay / 1000) * nch;

    /* check if no delay needed */
    if (delay <= 0)
    {
        return length;
    }

    /* Whole frames only */
    samples = length / (bps * nch) * nch;

    if (samples <= 0)
    {
        return length;
    }

    if (!buffer)
    {
        buffer = g_malloc0(BUFFER_BYTES);
    }

    if (samples > work_size)
    {
        work      = g_renew(gint32, work, samples);
        work_size = samples;
    }

    if (nch != old_nch || srate != old_srate)
    {
        memset(buffer, 0, BUFFER_BYTES);
        w_ofs     = 0;
        old_nch   = nch;
        old_srate = srate;
    }

    if (echo_surround_enable && nch == 2)
    {
        fb_div = 200;
    }
    else
    {
        fb_div = 100;
    }

    if (delay > BUFFER_SAMPLES_ALL)
    {
        /* make sure a shortened buffer is always
         * a multiple of the number of channels
         * else channels will be shifted
         */
        delay = BUFFER_SAMPLES_ALL - (BUFFER_SAMPLES_ALL % nch);
    }

    r_ofs = w_ofs - delay;

    if (r_ofs < 0)
    {
        r_ofs += BUFFER_SAMPLES_ALL;
    }

    xmms_convert_to_s32(afmt, *d, work, samples);

    for (i = 0; i < samples; i++)
    {
        in  = work[i];
        buf = buffer[r_ofs];

        if (echo_surround_enable && nch == 2)
        {
            /* The other channel of the same frame */
            gint other = (i & 1) ? r_ofs - 1 : r_ofs + 1;

            if (other < 0)
            {
                other += BUFFER_SAMPLES_ALL;
            }
            else if (other >= BUFFER_SAMPLES_ALL)
            {
                other -= BUFFER_SAMPLES_ALL;
            }

            buf -= buffer[other];
        }

        out           = in + buf * echo_volume / 100;
        buf           = in + buf * echo_feedback / fb_div;
        out           = CLAMP(out, G_MININT32, G_MAXINT32);
        buf           = CLAMP(buf, G_MININT32, G_MAXINT32);
        buffer[w_ofs] = (gint32) buf;
        work[i]       = (gint32) out;

        if (++r_ofs >= BUFFER_SAMPLES_ALL)
        {
            r_ofs -= BUFFER_SAMPLES_ALL;
        }

        if (++w_ofs >= BUFFER_SAMPLES_ALL)
        {
            w_ofs -= BUFFER_SAMPLES_ALL;
        }
    }

    xmms_convert_from_s32(afmt, work, *d, samples);

    return length;
}
