/*  XMMS - ALSA output plugin
 *  Copyright (C) 2001-2003 Matthieu Sozeau <mattam@altern.org>
 *  Copyright (C) 1998-2003  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
 *  Copyright (C) 1999-2004  Haavard Kvaalen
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

#include "alsa.h"
#include <ctype.h>
#include <libxmms/xconvert.h>

static snd_pcm_t*              alsa_pcm           = NULL;
static snd_pcm_status_t*       alsa_status        = NULL;
static snd_pcm_channel_area_t* areas              = NULL;

static snd_output_t*           logs               = NULL;

static int                     alsa_bps           = 0;
static gint64                  alsa_total_written = 0;

/* Set/Get volume */
static snd_mixer_elem_t* pcm_element = NULL;
static snd_mixer_t*      mixer       = NULL;
static int               mixer_card  = -1;

static gboolean          mmap, force_start, going, paused;

/*
 * The decode thread closes and reopens the PCM (alsa_reopen()) when an
 * effect changes the format, while the main thread may be asking for
 * the output time or pausing.  alsa_pcm_lock is held while the PCM is
 * replaced and by every function that can run in another thread than
 * alsa_write().  alsa_write() itself doesn't take it: only it replaces
 * the PCM.
 */
static GMutex alsa_pcm_lock;

/*
 * A failed reopen leaves alsa_pcm NULL; alsa_free() tries again at most
 * once a second (monotonic time of the next try).
 */
#define ALSA_REOPEN_RETRY (G_TIME_SPAN_SECOND)
static gint64   alsa_reopen_retry;

static gpointer buffer;

static int      alsa_can_pause;

struct snd_format{
    unsigned int     rate;
    unsigned int     channels;
    snd_pcm_format_t format;
    AFormat          xmms_format;
};

static struct snd_format* inputf  = NULL;
static struct snd_format* effectf = NULL;
static struct snd_format* outputf = NULL;

/*
 * 24-bit device formats that are not XMMS formats.  The data is converted
 * to FMT_S32_LE/BE (outputf->xmms_format) and packed into the device
 * format (outputf->format) as the last step, by pack_24().
 */
static gboolean alsa_pack24;

/*
 * Channels with a count but no layout of their own come in the default
 * WAV/FLAC layout (see xmms_convert_channels()).  If the device can't be
 * set to that order, alsa_chmap[d] is the input channel for device
 * channel d (-1: silent) and alsa_reorder is TRUE.
 */
#define ALSA_MAX_REORDER 8
static gboolean alsa_reorder;
static int      alsa_chmap[ALSA_MAX_REORDER];

/* Device has another channel count: mixed by xmms_convert_channels() */
static gboolean alsa_channel_mix;

/* Device has another sample rate: converted by xmms_convert_resample() */
static gboolean alsa_resample;

static int                alsa_setup(struct snd_format* f);
static gboolean           alsa_open_device(struct snd_format* f);
static void               alsa_mmap_audio(char* data, int length);
static void               alsa_write_audio(gpointer data, int length);

static struct snd_format* snd_format_from_xmms(AFormat fmt, int rate, int channels);

static struct xmms_convert_buffers* convertb;

static convert_func_t               alsa_convert_func;
static convert_channel_func_t       alsa_stereo_convert_func;

static const struct {
    AFormat          xmms;
    snd_pcm_format_t alsa;
}
format_table[] =
{{FMT_S32_LE, SND_PCM_FORMAT_S32_LE},
 {FMT_S32_BE, SND_PCM_FORMAT_S32_BE},
 {
     FMT_S32_NE,
#ifdef WORDS_BIGENDIAN
     SND_PCM_FORMAT_S32_BE
#else
     SND_PCM_FORMAT_S32_LE
#endif
 },
 {FMT_S16_LE, SND_PCM_FORMAT_S16_LE},
 {FMT_S16_BE, SND_PCM_FORMAT_S16_BE},
 {
     FMT_S16_NE,
#ifdef WORDS_BIGENDIAN
     SND_PCM_FORMAT_S16_BE
#else
     SND_PCM_FORMAT_S16_LE
#endif
 },
 {FMT_U16_LE, SND_PCM_FORMAT_U16_LE},
 {FMT_U16_BE, SND_PCM_FORMAT_U16_BE},
 {
     FMT_U16_NE,
#ifdef WORDS_BIGENDIAN
     SND_PCM_FORMAT_U16_BE
#else
     SND_PCM_FORMAT_U16_LE
#endif
 },
 {FMT_U8,     SND_PCM_FORMAT_U8    },
 {FMT_S8,     SND_PCM_FORMAT_S8    }, };

static void debug(char* str, ...) G_GNUC_PRINTF(1, 2);

static void debug(char* str, ...)
{
    va_list args;

    if (alsa_cfg.debug)
    {
        va_start(args, str);
        g_logv(NULL, G_LOG_LEVEL_MESSAGE, str, args);
        va_end(args);
    }
}

/* Used by alsa_playing() to notice that the output has drained */
static snd_pcm_sframes_t alsa_last_delay = -1;
static gint64            alsa_last_delay_change;

#define ALSA_DRAIN_TIMEOUT (300 * G_TIME_SPAN_MILLISECOND)

static int playing_locked(void)
{
    snd_pcm_sframes_t delay;
    gint64            now;

    if (!going || !alsa_pcm)
    {
        return FALSE;
    }

    if (paused)
    {
        return TRUE;
    }

    if (snd_pcm_state(alsa_pcm) != SND_PCM_STATE_RUNNING)
    {
        return FALSE;
    }

    /*
     * Alsa running on virtual devices (like PulseAudio or Pipewire)
     * will report SND_PCM_STATE_RUNNING long after the stream has
     * ended.
     * (ab)use the delay to find out if a stream has been fully
     * processed.  Treat the stream as finished when the
     * delay stops changing
     */
    if (snd_pcm_delay(alsa_pcm, &delay) < 0 || delay <= 0)
    {
        return FALSE;
    }

    now = g_get_monotonic_time();

    if (delay != alsa_last_delay)
    {
        alsa_last_delay        = delay;
        alsa_last_delay_change = now;
        return TRUE;
    }

    return now - alsa_last_delay_change < ALSA_DRAIN_TIMEOUT;
}

int alsa_playing(void)
{
    int ret;

    g_mutex_lock(&alsa_pcm_lock);
    ret = playing_locked();
    g_mutex_unlock(&alsa_pcm_lock);

    return ret;
}

static void xrun_recover(void)
{
    int err;

    if (alsa_cfg.debug)
    {
        snd_pcm_status_alloca(&alsa_status);

        if ((err = snd_pcm_status(alsa_pcm, alsa_status)) < 0)
        {
            g_warning("xrun_recover(): snd_pcm_status() failed");
        }
        else
        {
            printf("Status:\n");
            snd_pcm_status_dump(alsa_status, logs);
        }
    }

    if (snd_pcm_state(alsa_pcm) == SND_PCM_STATE_XRUN)
    {
        if ((err = snd_pcm_prepare(alsa_pcm)) < 0)
        {
            g_warning("xrun_recover(): snd_pcm_prepare() failed.");
        }
    }
}

static snd_pcm_sframes_t alsa_get_avail(void)
{
    snd_pcm_sframes_t ret;

    if ((ret = snd_pcm_avail_update(alsa_pcm)) == -EPIPE)
    {
        xrun_recover();
    }
    else if (ret < 0)
    {
        g_warning("alsa_get_avail(): snd_pcm_avail_update() failed: %s",
                  snd_strerror(-ret));
        return 0;
    }
    else
    {
        return ret;
    }

    if ((ret = snd_pcm_avail_update(alsa_pcm)) < 0)
    {
        g_warning("alsa_get_avail(): snd_pcm_avail_update() failed: %s",
                  snd_strerror(-ret));
        return 0;
    }

    return ret;
}

static int free_locked(void)
{
    if (going && !alsa_pcm && inputf && g_get_monotonic_time() >= alsa_reopen_retry)
    {
        /* The last reopen failed: try again */
        alsa_open_device(effectf);
    }

    if (paused || !alsa_pcm || !inputf)
    {
        return 0;
    }
    else
    {
        int err;

        if (force_start &&
            snd_pcm_state(alsa_pcm) == SND_PCM_STATE_PREPARED)
        {
            if ((err = snd_pcm_start(alsa_pcm)) < 0)
            {
                g_warning("alsa_free(): snd_pcm_start() "
                          "failed: %s", snd_strerror(-err));
            }
            else
            {
                debug("Stream started");
            }
        }

        force_start = TRUE;

        /*
         * The device's free space is in device bytes; the caller writes
         * input bytes, which can be fewer or more (format, channel and
         * rate conversion, an effect that changes the format).
         */
        {
            gint64 avail  = snd_pcm_frames_to_bytes(alsa_pcm, alsa_get_avail());
            gint64 in_bps = (gint64) inputf->rate * inputf->channels *
                            xmms_format_bytes(inputf->xmms_format);

            if (avail <= 0 || alsa_bps <= 0 || in_bps <= 0)
            {
                return 0;
            }

            return (int) MIN(avail * in_bps / alsa_bps, G_MAXINT);
        }
    }
}

int alsa_free(void)
{
    int ret;

    g_mutex_lock(&alsa_pcm_lock);
    ret = free_locked();
    g_mutex_unlock(&alsa_pcm_lock);

    return ret;
}

void alsa_pause(short p)
{
    debug("alsa_pause");

    g_mutex_lock(&alsa_pcm_lock);

    if (p)
    {
        paused = TRUE;
    }

    if (alsa_pcm)
    {
        if (alsa_can_pause)
        {
            snd_pcm_pause(alsa_pcm, p);
        }
        else if (p)
        {
            snd_pcm_drop(alsa_pcm);
            snd_pcm_prepare(alsa_pcm);
        }
    }

    if (!p)
    {
        paused = FALSE;
    }

    g_mutex_unlock(&alsa_pcm_lock);
}

void alsa_close(void)
{
    int err, started;

    debug("Closing device");

    g_mutex_lock(&alsa_pcm_lock);

    started     = going;
    going       = 0;

    pcm_element = NULL;

    if (mixer)
    {
        snd_mixer_close(mixer);
        mixer      = NULL;
        mixer_card = -1;
    }

    if (alsa_pcm != NULL)
    {
        if (started)
        {
            if ((err = snd_pcm_drop(alsa_pcm)) < 0)
            {
                g_warning("alsa_pcm_drop() failed: %s",
                          snd_strerror(-err));
            }
        }

        if ((err = snd_pcm_close(alsa_pcm)) < 0)
        {
            g_warning("alsa_pcm_close() failed: %s",
                      snd_strerror(-err));
        }

        alsa_pcm = NULL;
    }

    if (mmap)
    {
        g_free(buffer);
        buffer = NULL;

        g_free(areas);
        areas = NULL;
    }

    xmms_convert_buffers_destroy(convertb);
    convertb = NULL;
    g_free(inputf);
    inputf   = NULL;
    g_free(effectf);
    effectf  = NULL;
    g_free(outputf);
    outputf  = NULL;

    g_mutex_unlock(&alsa_pcm_lock);

    alsa_save_config();

    debug("Device closed");
}

/* Close the PCM and free its mmap buffers.  Lock held */
static void close_device(void)
{
    if (alsa_pcm != NULL)
    {
        snd_pcm_close(alsa_pcm);
        alsa_pcm = NULL;
    }

    g_free(buffer);
    buffer = NULL;

    g_free(areas);
    areas = NULL;
}

/*
 * Open the PCM again in format f, keeping the written time.  Lock held,
 * no PCM open.  If it fails, a half set up PCM is closed again: writes
 * are dropped and alsa_free() returns 0 (and tries again) until a PCM
 * is open.
 */
static gboolean alsa_open_device(struct snd_format* f)
{
    /* alsa_total_written counts device bytes; alsa_bps changes */
    gint64 written_ms = alsa_bps > 0 ? alsa_total_written * 1000 / alsa_bps : 0;

    if (alsa_setup(f) < 0)
    {
        g_warning("Failed to reopen the audio device");
        close_device();
        alsa_reopen_retry = g_get_monotonic_time() + ALSA_REOPEN_RETRY;
        return FALSE;
    }

    alsa_total_written = written_ms * alsa_bps / 1000;
    alsa_last_delay    = -1;
    snd_pcm_prepare(alsa_pcm);

    return TRUE;
}

/* Called by alsa_write() (decode thread) only */
static void alsa_reopen(struct snd_format* f)
{
    g_mutex_lock(&alsa_pcm_lock);
    close_device();
    alsa_open_device(f);
    g_mutex_unlock(&alsa_pcm_lock);
}

void alsa_flush(int time)
{
    g_mutex_lock(&alsa_pcm_lock);

    if (alsa_pcm)
    {
        snd_pcm_drop(alsa_pcm);
        snd_pcm_prepare(alsa_pcm);
    }

    alsa_total_written = (gint64) time * alsa_bps / 1000;
    alsa_last_delay    = -1;
    force_start        = FALSE;

    g_mutex_unlock(&alsa_pcm_lock);
}

static void parse_mixer_name(char* str, char** name, int* index)
{
    char* end;

    while (isspace((unsigned char)*str))
    {
        str++;
    }

    if ((end = strchr(str, ',')) != NULL)
    {
        *name  = g_strndup(str, end - str);
        end++;
        *index = atoi(end);
    }
    else
    {
        *name  = g_strdup(str);
        *index = 0;
    }
}

/* Opens the mixer of card number `card`; 1 if done, -1 if not */
int alsa_get_mixer(snd_mixer_t** mixer, int card)
{
    static int mixer_failed_card = -1;
    char*      dev;
    int        err;

    debug("alsa_get_mixer");

    if (*mixer)
    {
        snd_mixer_close(*mixer);
        *mixer = NULL;
    }

    if (!snd_card_load(card))
    {
        if (card != mixer_failed_card)
        {
            g_warning("alsa_get_mixer(): Sound card %d not found", card);
        }

        mixer_failed_card = card;
        return -1;
    }

    if ((err = snd_mixer_open(mixer, 0)) < 0)
    {
        g_warning("alsa_get_mixer(): Failed to open empty mixer: %s",
                  snd_strerror(-err));
        *mixer            = NULL;
        mixer_failed_card = card;
        return -1;
    }

    dev = g_strdup_printf("hw:%i", card);
    err = snd_mixer_attach(*mixer, dev);

    if (err < 0)
    {
        /* Don't keep warning when sound hardware failed */
        if (card != mixer_failed_card)
        {
            g_warning("alsa_get_mixer(): Attaching to mixer %s failed: %s",
                      dev, snd_strerror(-err));
        }
    }
    else if ((err = snd_mixer_selem_register(*mixer, NULL, NULL)) < 0)
    {
        g_warning("alsa_get_mixer(): Failed to register mixer: %s",
                  snd_strerror(-err));
    }
    else if ((err = snd_mixer_load(*mixer)) < 0)
    {
        g_warning("alsa_get_mixer(): Failed to load mixer: %s",
                  snd_strerror(-err));
    }

    g_free(dev);

    if (err < 0)
    {
        snd_mixer_close(*mixer);
        *mixer            = NULL;
        mixer_failed_card = card;
        return -1;
    }

    mixer_failed_card = -1;

    return 1;
}

snd_mixer_elem_t* alsa_get_mixer_elem(snd_mixer_t* mixer, char* name, int index);

static gboolean alsa_elem_has_playback_volume(snd_mixer_elem_t* elem)
{
    return elem && snd_mixer_selem_is_active(elem) &&
           snd_mixer_selem_has_playback_volume(elem);
}

/*
 * The configured control may not exist or may be capture only (on
 * some cards "PCM" is a capture control).  Fall back to "Master" and
 * then to the first control with a playback volume.
 */
static snd_mixer_elem_t* alsa_find_playback_elem(snd_mixer_t* mixer, char* name, int index)
{
    snd_mixer_elem_t* elem;

    elem = alsa_get_mixer_elem(mixer, name, index);

    if (alsa_elem_has_playback_volume(elem))
    {
        return elem;
    }

    elem = alsa_get_mixer_elem(mixer, "Master", 0);

    if (!alsa_elem_has_playback_volume(elem))
    {
        for (elem = snd_mixer_first_elem(mixer); elem; elem = snd_mixer_elem_next(elem))
        {
            if (alsa_elem_has_playback_volume(elem))
            {
                break;
            }
        }
    }

    if (elem)
    {
        /* The mixer is set up for every song; only tell once */
        static gboolean told = FALSE;

        if (!told)
        {
            g_message("ALSA: mixer control \"%s\" has no playback volume, "
                      "using \"%s\" instead", alsa_cfg.mixer_device,
                      snd_mixer_selem_get_name(elem));
        }

        told = TRUE;
    }

    return elem;
}

/* Read the volume of the left and right channel (mono controls have one) */
static void alsa_get_playback_volume(snd_mixer_elem_t* elem, long* l, long* r)
{
    if (snd_mixer_selem_is_playback_mono(elem))
    {
        snd_mixer_selem_get_playback_volume(elem, SND_MIXER_SCHN_MONO, l);
        *r = *l;
    }
    else
    {
        snd_mixer_selem_get_playback_volume(elem, SND_MIXER_SCHN_FRONT_LEFT, l);
        snd_mixer_selem_get_playback_volume(elem, SND_MIXER_SCHN_FRONT_RIGHT, r);
    }
}

snd_mixer_elem_t* alsa_get_mixer_elem(snd_mixer_t* mixer, char* name, int index)
{
    snd_mixer_selem_id_t* selem_id;
    snd_mixer_elem_t*     elem;
    snd_mixer_selem_id_alloca(&selem_id);

    if (index != -1)
    {
        snd_mixer_selem_id_set_index(selem_id, index);
    }

    if (name != NULL)
    {
        snd_mixer_selem_id_set_name(selem_id, name);
    }

    elem = snd_mixer_find_selem(mixer, selem_id);

    return elem;
}

int alsa_setup_mixer(void)
{
    char* name;
    long  alsa_min_vol, alsa_max_vol;
    int   err, index;

    debug("alsa_setup_mixer");

    if (!mixer || mixer_card != alsa_cfg.mixer_card)
    {
        pcm_element = NULL;
        mixer_card  = -1;

        if ((err = alsa_get_mixer(&mixer, alsa_cfg.mixer_card)) < 0)
        {
            return err;
        }

        mixer_card = alsa_cfg.mixer_card;
    }

    parse_mixer_name(alsa_cfg.mixer_device, &name, &index);

    pcm_element = alsa_find_playback_elem(mixer, name, index);

    g_free(name);

    if (!pcm_element)
    {
        g_warning("alsa_setup_mixer(): Failed to find mixer element: %s",
                  alsa_cfg.mixer_device);
        return -1;
    }

    /*
     * XMMS volumes are 0-100: let alsa-lib scale them to the element's
     * own range.  The hardware volume is left as it is.
     */
    snd_mixer_selem_get_playback_volume_range(pcm_element,
                                              &alsa_min_vol, &alsa_max_vol);
    snd_mixer_selem_set_playback_volume_range(pcm_element, 0, 100);

    if (alsa_max_vol == 0)
    {
        pcm_element = NULL;
        return -1;
    }

    debug("alsa_setup_mixer: end");

    return 0;
}

void alsa_get_volume(int* l, int* r)
{
    long ll = *l, lr = *r;

    alsa_setup_mixer();

    if (!pcm_element)
    {
        return;
    }

    snd_mixer_handle_events(mixer);

    if (alsa_cfg.soft_volume)
    {
        *l = alsa_cfg.vol.left;
        *r = alsa_cfg.vol.right;
    }
    else
    {
        alsa_get_playback_volume(pcm_element, &ll, &lr);
        *l = ll;
        *r = lr;
    }
}

void alsa_set_volume(int l, int r)
{
    if (!pcm_element)
    {
        return;
    }

    if (alsa_cfg.soft_volume)
    {
        alsa_cfg.vol.left  = l;
        alsa_cfg.vol.right = r;
    }
    else
    {
        if (snd_mixer_selem_is_playback_mono(pcm_element))
        {
            snd_mixer_selem_set_playback_volume_all(pcm_element, MAX(l, r));
        }
        else
        {
            snd_mixer_selem_set_playback_volume(pcm_element,
                                                SND_MIXER_SCHN_FRONT_LEFT, l);
            snd_mixer_selem_set_playback_volume(pcm_element,
                                                SND_MIXER_SCHN_FRONT_RIGHT, r);
        }
    }
}

int alsa_get_output_time(void)
{
    snd_pcm_sframes_t delay;
    ssize_t           db  = 0;
    int               ret = 0;

    g_mutex_lock(&alsa_pcm_lock);

    if (going && alsa_bps > 0)
    {
        if (alsa_pcm && !snd_pcm_delay(alsa_pcm, &delay))
        {
            db = snd_pcm_frames_to_bytes(alsa_pcm, delay);
        }

        if (db < alsa_total_written)
        {
            ret = (alsa_total_written - db) * 1000 / alsa_bps;
        }
    }

    g_mutex_unlock(&alsa_pcm_lock);

    return ret;
}

int alsa_get_written_time(void)
{
    int ret = 0;

    g_mutex_lock(&alsa_pcm_lock);

    if (alsa_bps > 0)
    {
        ret = alsa_total_written * 1000 / alsa_bps;
    }

    g_mutex_unlock(&alsa_pcm_lock);

    return ret;
}

/*
 * Software volume, any format and channel count: in stereo and
 * multichannel audio the first two channels (front left/right) follow
 * the left and right sliders, the others the louder of the two; mono
 * follows the louder one.  Whole frames only.
 */
static void volume_adjust(void* data, int length, AFormat fmt, int channels)
{
    static gint32* work;
    static int     work_size;
    int            bps = xmms_format_bytes(fmt);
    int            i, samples, vol_max;

    if (alsa_cfg.vol.left == 100 && alsa_cfg.vol.right == 100)
    {
        return;
    }

    if (bps == 0 || channels < 1)
    {
        return;
    }

    vol_max = MAX(alsa_cfg.vol.left, alsa_cfg.vol.right);

    if (channels == 1 && vol_max == 100)
    {
        return;
    }

    samples = length / (bps * channels) * channels;

    if (samples <= 0)
    {
        return;
    }

    if (samples > work_size)
    {
        work      = g_renew(gint32, work, samples);
        work_size = samples;
    }

    xmms_convert_to_s32(fmt, data, work, samples);

    for (i = 0; i < samples; i++)
    {
        int ch  = i % channels;
        int vol = channels == 1 ? vol_max :
                  ch == 0 ? alsa_cfg.vol.left :
                  ch == 1 ? alsa_cfg.vol.right : vol_max;

        work[i] = (gint32) ((gint64) work[i] * vol / 100);
    }

    xmms_convert_from_s32(fmt, work, data, samples);
}

/*
 * Pack FMT_S32_LE/BE data in place into a 24-bit device format:
 * S24_3LE/3BE (3 bytes per sample) or S24_LE/BE (24 bits in the low
 * bytes of 32, sign-extended).  Returns the new length.
 */
static int pack_24(guint8* data, int length)
{
    guint8* in = data, * out = data;
    int     n  = length / 4, i;

    for (i = 0; i < n; i++, in += 4)
    {
        switch (outputf->format)
        {
        case SND_PCM_FORMAT_S24_3LE:            /* from S32_LE */
            out[0] = in[1];
            out[1] = in[2];
            out[2] = in[3];
            out   += 3;
            break;
        case SND_PCM_FORMAT_S24_3BE:            /* from S32_BE */
            out[0] = in[0];
            out[1] = in[1];
            out[2] = in[2];
            out   += 3;
            break;
        case SND_PCM_FORMAT_S24_LE:             /* from S32_LE */
            out[0] = in[1];
            out[1] = in[2];
            out[2] = in[3];
            out[3] = (in[3] & 0x80) ? 0xff : 0x00;
            out   += 4;
            break;
        case SND_PCM_FORMAT_S24_BE:             /* from S32_BE */
        {
            guint8 a = in[0], b = in[1], c = in[2];

            out[0] = (a & 0x80) ? 0xff : 0x00;
            out[1] = a;
            out[2] = b;
            out[3] = c;
            out   += 4;
            break;
        }
        default:
            return length;
        }
    }

    return out - data;
}

/* Put the channels in the device's order (alsa_chmap), in place */
static void reorder_channels(void* data, int length, AFormat fmt, int channels)
{
    int     bps   = xmms_format_bytes(fmt);
    int     frame = bps * channels;
    guint8  tmp[ALSA_MAX_REORDER * 4];
    guint8  silence[4];
    guint8* p = data;
    int     f, d;

    if (bps == 0 || channels > ALSA_MAX_REORDER)
    {
        return;
    }

    /* Silence: 0, or the middle value for unsigned formats */
    memset(silence, 0, sizeof(silence));

    if (fmt == FMT_U8)
    {
        silence[0] = 0x80;
    }
    else if (fmt == FMT_U16_LE || (fmt == FMT_U16_NE && G_BYTE_ORDER == G_LITTLE_ENDIAN))
    {
        silence[1] = 0x80;
    }
    else if (fmt == FMT_U16_BE || fmt == FMT_U16_NE)
    {
        silence[0] = 0x80;
    }

    for (f = 0; f + frame <= length; f += frame, p += frame)
    {
        memcpy(tmp, p, frame);

        for (d = 0; d < channels; d++)
        {
            memcpy(p + d * bps, alsa_chmap[d] < 0 ? silence : tmp + alsa_chmap[d] * bps, bps);
        }
    }
}

void alsa_write(gpointer data, int length)
{
    EffectPlugin* ep;

    if (paused)
    {
        return;
    }

    force_start = FALSE;

    if (effects_enabled() && (ep = get_current_effect_plugin()))
    {
        int     new_freq = inputf->rate;
        int     new_chn  = inputf->channels;
        AFormat f        = inputf->xmms_format;

        if (ep->query_format)
        {
            ep->query_format(&f, &new_freq, &new_chn);

            if (f != effectf->xmms_format ||
                new_freq != (int) effectf->rate ||
                new_chn != (int) effectf->channels)
            {
                debug("Changing audio format for effect plugin");

                g_free(effectf);
                effectf = snd_format_from_xmms(f, new_freq,
                                               new_chn);
                alsa_reopen(effectf);
            }
        }

        length = ep->mod_samples(&data, length,
                                 inputf->xmms_format,
                                 inputf->rate,
                                 inputf->channels);
    }
    else if (effectf &&
             (effectf->xmms_format != inputf->xmms_format ||
              effectf->rate != inputf->rate ||
              effectf->channels != inputf->channels))
    {
        g_free(effectf);
        effectf = snd_format_from_xmms(inputf->xmms_format,
                                       inputf->rate,
                                       inputf->channels);
        alsa_reopen(effectf);
    }

    /* The reopen failed; alsa_free() tries again */
    if (!alsa_pcm)
    {
        return;
    }

    if (alsa_convert_func != NULL)
    {
        length = alsa_convert_func(convertb, &data, length);
    }

    if (alsa_stereo_convert_func != NULL)
    {
        length = alsa_stereo_convert_func(convertb, &data, length);
    }
    else if (alsa_channel_mix)
    {
        length = xmms_convert_channels(convertb, outputf->xmms_format,
                                       outputf->channels, effectf->channels,
                                       &data, length);
    }

    if (alsa_resample)
    {
        length = xmms_convert_resample(convertb, outputf->xmms_format,
                                       outputf->channels, &data, length,
                                       effectf->rate, outputf->rate);
    }

    if (alsa_cfg.soft_volume)
    {
        volume_adjust(data, length, outputf->xmms_format, outputf->channels);
    }

    if (alsa_reorder)
    {
        reorder_channels(data, length, outputf->xmms_format, outputf->channels);
    }

    if (alsa_pack24)
    {
        length = pack_24(data, length);
    }

    if (mmap)
    {
        alsa_mmap_audio(data, length);
    }
    else
    {
        alsa_write_audio(data, length);
    }
}

static void alsa_write_audio(gpointer data, int length)
{
    snd_pcm_sframes_t written_frames;

    while (length > 0)
    {
        int frames = snd_pcm_bytes_to_frames(alsa_pcm, length);
        written_frames = snd_pcm_writei(alsa_pcm, data, frames);

        if (written_frames > 0)
        {
            int written = snd_pcm_frames_to_bytes(alsa_pcm,
                                                  written_frames);
            alsa_total_written += written;
            length             -= written;
            data                = (char*) data + written;
        }
        else if (written_frames == -EPIPE)
        {
            xrun_recover();
        }
        else
        {
            g_warning("alsa_write_audio(): write error: %s",
                      snd_strerror(-written_frames));
            break;
        }
    }
}

static void alsa_mmap_audio(char* data, int length)
{
    int                           cnt = 0, err;
    snd_pcm_uframes_t             offset, frames, frame;
    const snd_pcm_channel_area_t* chan_areas     = areas;
    int                           channel_offset = 0;
    ssize_t                       sample_size, offset_bytes, step;

    alsa_get_avail();

    while (length > 0)
    {
        frames = (snd_pcm_uframes_t) snd_pcm_bytes_to_frames(alsa_pcm, length);

        if (frames == 0)
        {
            g_warning("alsa_mmap_audio(): dropping incomplete frame");
            break;
        }

        if ((err = snd_pcm_mmap_begin(alsa_pcm, &chan_areas, &offset, &frames)) < 0)
        {
            g_warning("alsa_mmap_audio(): snd_pcm_mmap_begin() "
                      "failed: %s", snd_strerror(-err));
            break;
        }

        if (frames == 0)
        {
            if (snd_pcm_state(alsa_pcm) == SND_PCM_STATE_PREPARED)
            {
                if ((err = snd_pcm_start(alsa_pcm)) < 0)
                {
                    g_warning("alsa_mmap_audio(): snd_pcm_start() "
                              "failed: %s", snd_strerror(-err));
                    break;
                }
            }
            else
            {
                snd_pcm_wait(alsa_pcm, 100);
            }

            alsa_get_avail();
            continue;
        }

        cnt          = snd_pcm_frames_to_bytes(alsa_pcm, frames);

        sample_size  = snd_pcm_samples_to_bytes(alsa_pcm, 1);
        step         = chan_areas[0].step / 8;
        offset_bytes = offset * step;

        for (frame = 0; frame < frames; frame++)
        {
            unsigned int channel;

            for (channel = 0; channel < outputf->channels; channel++)
            {
                char* ptr = chan_areas[channel].addr;
                memcpy(ptr + chan_areas[channel].first / 8 +
                       offset_bytes,
                       data + channel_offset, sample_size);
                channel_offset += sample_size;
            }

            offset_bytes += step;
        }

        err = snd_pcm_mmap_commit(alsa_pcm, offset, frames);

        if (err == -EPIPE)
        {
            xrun_recover();
        }
        else if (err < 0)
        {
            g_warning("alsa_mmap_audio(): snd_pcm_mmap_commit() "
                      "failed: %s", snd_strerror(-err));
            break;
        }
        else if ((snd_pcm_uframes_t) err != frames)
        {
            g_warning("alsa_mmap_audio(): snd_pcm_mmap_commit "
                      "returned %d, expected %d", err, (int)frames);
        }

        alsa_total_written += cnt;

        length             -= cnt;
    }
}

int alsa_open(AFormat fmt, int rate, int nch)
{
    debug("Opening device");
    g_mutex_lock(&alsa_pcm_lock);
    inputf  = snd_format_from_xmms(fmt, rate, nch);
    effectf = snd_format_from_xmms(fmt, rate, nch);

    if (alsa_cfg.debug)
    {
        snd_output_stdio_attach(&logs, stdout, 0);
    }

    mmap = alsa_cfg.mmap;

    if (alsa_setup(inputf) < 0)
    {
        g_mutex_unlock(&alsa_pcm_lock);
        alsa_close();
        return 0;
    }

    alsa_setup_mixer();

    convertb           = xmms_convert_buffers_new();

    alsa_total_written = 0;
    alsa_last_delay    = -1;
    going              = TRUE;
    paused             = FALSE;
    force_start        = FALSE;

    snd_pcm_prepare(alsa_pcm);
    g_mutex_unlock(&alsa_pcm_lock);

    return 1;
}

static struct snd_format* snd_format_from_xmms(AFormat fmt, int rate, int channels)
{
    struct snd_format* f = g_malloc(sizeof(struct snd_format));
    unsigned int       i;

    f->xmms_format = fmt;
    f->format      = SND_PCM_FORMAT_UNKNOWN;

    for (i = 0; i < sizeof(format_table) / sizeof(format_table[0]); i++)
    {
        if (format_table[i].xmms == fmt)
        {
            f->format = format_table[i].alsa;
            break;
        }
    }

    /* Get rid of _NE */
    for (i = 0; i < sizeof(format_table) / sizeof(format_table[0]); i++)
    {
        if (format_table[i].alsa == f->format)
        {
            f->xmms_format = format_table[i].xmms;
            break;
        }
    }

    f->rate     = rate;
    f->channels = channels;

    return f;
}

static int format_from_alsa(snd_pcm_format_t fmt)
{
    unsigned int i;

    for (i = 0; i < sizeof(format_table) / sizeof(format_table[0]); i++)
    {
        if (format_table[i].alsa == fmt)
        {
            return format_table[i].xmms;
        }
    }

    g_warning("Unsupported format: %s", snd_pcm_format_name(fmt));
    return -1;
}

/*
 * Channel order.  XMMS delivers 3-8 channels in the default WAV/FLAC
 * layout; ALSA devices often use another order (FL FR RL RR FC LFE SL
 * SR).  Ask the device for our order; if it can't, follow the order it
 * reports; if it reports none (e.g. the PipeWire and PulseAudio ALSA
 * plugins), assume ALSA's conventional order.
 */
static const unsigned int wav_chmap[ALSA_MAX_REORDER + 1][ALSA_MAX_REORDER] =
{
    {0             },
    {SND_CHMAP_MONO},
    {SND_CHMAP_FL, SND_CHMAP_FR},
    {SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_FC},
    {SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RL, SND_CHMAP_RR},
    {SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_FC, SND_CHMAP_RL, SND_CHMAP_RR},
    {SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_FC, SND_CHMAP_LFE, SND_CHMAP_RL, SND_CHMAP_RR},
    {SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_FC, SND_CHMAP_LFE, SND_CHMAP_RC, SND_CHMAP_SL, SND_CHMAP_SR},
    {
        SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_FC, SND_CHMAP_LFE, SND_CHMAP_RL, SND_CHMAP_RR,
        SND_CHMAP_SL, SND_CHMAP_SR
    },
};

/* ALSA's conventional order, for devices that report none */
static const unsigned int alsa_default_chmap[ALSA_MAX_REORDER + 1][ALSA_MAX_REORDER] =
{
    {0             },
    {SND_CHMAP_MONO},
    {SND_CHMAP_FL, SND_CHMAP_FR},
    {SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_FC},
    {SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RL, SND_CHMAP_RR},
    {SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RL, SND_CHMAP_RR, SND_CHMAP_FC},
    {SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RL, SND_CHMAP_RR, SND_CHMAP_FC, SND_CHMAP_LFE},
    {
        SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RL, SND_CHMAP_RR, SND_CHMAP_FC, SND_CHMAP_LFE,
        SND_CHMAP_RC
    },
    {
        SND_CHMAP_FL, SND_CHMAP_FR, SND_CHMAP_RL, SND_CHMAP_RR, SND_CHMAP_FC, SND_CHMAP_LFE,
        SND_CHMAP_SL, SND_CHMAP_SR
    },
};

/* Rear and side are the same speakers when a layout has only one pair */
static unsigned int chmap_alternative(unsigned int pos)
{
    switch (pos)
    {
    case SND_CHMAP_RL:
        return SND_CHMAP_SL;
    case SND_CHMAP_RR:
        return SND_CHMAP_SR;
    case SND_CHMAP_SL:
        return SND_CHMAP_RL;
    case SND_CHMAP_SR:
        return SND_CHMAP_RR;
    default:
        return SND_CHMAP_UNKNOWN;
    }
}

static void alsa_setup_chmap(void)
{
    unsigned int        n = outputf->channels;
    const unsigned int* want, * have;
    snd_pcm_chmap_t*    map, * dev_map = NULL;
    unsigned int        d, s;
    gboolean            identity = TRUE, known = FALSE;

    alsa_reorder = FALSE;

    if (n < 3 || n > ALSA_MAX_REORDER)
    {
        return;
    }

    want = wav_chmap[n];

    /* Ask for our order */
    map           = g_malloc(sizeof(snd_pcm_chmap_t) + n * sizeof(unsigned int));
    map->channels = n;
    memcpy(map->pos, want, n * sizeof(unsigned int));

    if (snd_pcm_set_chmap(alsa_pcm, map) == 0)
    {
        debug("Channel map set to the WAV order");
        g_free(map);
        return;
    }

    g_free(map);

    /* The device's order, if it reports a usable one */
    dev_map = snd_pcm_get_chmap(alsa_pcm);

    if (dev_map && dev_map->channels == n)
    {
        for (d = 0; d < n; d++)
        {
            if (dev_map->pos[d] != SND_CHMAP_UNKNOWN && dev_map->pos[d] != SND_CHMAP_NA)
            {
                known = TRUE;
            }
        }
    }

    have = known ? dev_map->pos : alsa_default_chmap[n];

    for (d = 0; d < n; d++)
    {
        unsigned int pos = have[d] & SND_CHMAP_POSITION_MASK;

        alsa_chmap[d] = -1;

        for (s = 0; s < n && alsa_chmap[d] < 0; s++)
        {
            if (want[s] == pos)
            {
                alsa_chmap[d] = s;
            }
        }

        for (s = 0; s < n && alsa_chmap[d] < 0; s++)
        {
            if (want[s] == chmap_alternative(pos))
            {
                alsa_chmap[d] = s;
            }
        }

        if (alsa_chmap[d] != (int) d)
        {
            identity = FALSE;
        }
    }

    alsa_reorder = !identity;

    if (alsa_cfg.debug)
    {
        char buf[128];

        if (known && snd_pcm_chmap_print(dev_map, sizeof(buf), buf) > 0)
        {
            debug("Device channel map: %s", buf);
        }

        debug("Channel reorder %s (device %s)", alsa_reorder ? "on" : "off",
              known ? "map" : "default ALSA order");
    }

    free(dev_map);
}

static int alsa_setup(struct snd_format* f)
{
    (void)               f;
    int                  err;
    snd_pcm_hw_params_t* hwparams;
    snd_pcm_sw_params_t* swparams;
    int                  bits_per_sample;
    unsigned int         alsa_period_time, alsa_buffer_time;
    snd_pcm_uframes_t    alsa_buffer_size, alsa_period_size;

    debug("alsa_setup");

    alsa_convert_func        = NULL;
    alsa_stereo_convert_func = NULL;
    alsa_pack24              = FALSE;
    alsa_channel_mix         = FALSE;
    alsa_resample            = FALSE;
    alsa_reorder             = FALSE;

    g_free(outputf);
    outputf = snd_format_from_xmms(effectf->xmms_format,
                                   effectf->rate,
                                   effectf->channels);

    debug("Opening device: %s", alsa_cfg.pcm_device);

    /* FIXME: Can snd_pcm_open() return EAGAIN? */
    if ((err = snd_pcm_open(&alsa_pcm, alsa_cfg.pcm_device,
                            SND_PCM_STREAM_PLAYBACK,
                            SND_PCM_NONBLOCK)) < 0)
    {
        g_warning("alsa_setup(): Failed to open pcm device (%s): %s",
                  alsa_cfg.pcm_device, snd_strerror(-err));
        alsa_pcm = NULL;
        return -1;
    }

    snd_pcm_nonblock(alsa_pcm, FALSE);

    if (alsa_cfg.debug)
    {
        snd_pcm_info_t* info;
        int             alsa_card, alsa_device, alsa_subdevice;

        snd_pcm_info_alloca(&info);
        snd_pcm_info(alsa_pcm, info);
        alsa_card      =  snd_pcm_info_get_card(info);
        alsa_device    = snd_pcm_info_get_device(info);
        alsa_subdevice = snd_pcm_info_get_subdevice(info);
        printf("Card %i, Device %i, Subdevice %i\n",
               alsa_card, alsa_device, alsa_subdevice);
    }

    snd_pcm_hw_params_alloca(&hwparams);

    if ((err = snd_pcm_hw_params_any(alsa_pcm, hwparams)) < 0)
    {
        g_warning("alsa_setup(): No configuration available for "
                  "playback: %s", snd_strerror(-err));
        return -1;
    }

    if (mmap &&
        (err = snd_pcm_hw_params_set_access(alsa_pcm, hwparams,
                                            SND_PCM_ACCESS_MMAP_INTERLEAVED)) < 0)
    {
        g_message("alsa_setup(): Cannot set mmap'ed mode: %s. "
                  "falling back to direct write. Consider disabling mmap mode", snd_strerror(-err));
        mmap = alsa_cfg.mmap = 0;
    }

    if (!mmap &&
        (err = snd_pcm_hw_params_set_access(alsa_pcm, hwparams,
                                            SND_PCM_ACCESS_RW_INTERLEAVED)) < 0)
    {
        g_warning("alsa_setup(): Cannot set direct write mode: %s",
                  snd_strerror(-err));
        return -1;
    }

    if (outputf->format == SND_PCM_FORMAT_UNKNOWN ||
        (err = snd_pcm_hw_params_set_format(alsa_pcm, hwparams, outputf->format)) < 0)
    {
        /*
         * Try other formats, best first: 24-bit input keeps 24 bits if
         * the device has any 24/32-bit format and only goes to 16 bit
         * if it has none; 16-bit input tries 16 bit first.  The 24-bit
         * formats are packed by pack_24() from S32.
         */
        static const snd_pcm_format_t formats24[] = {
            SND_PCM_FORMAT_S32_LE,  SND_PCM_FORMAT_S32_BE,
            SND_PCM_FORMAT_S24_3LE, SND_PCM_FORMAT_S24_3BE,
            SND_PCM_FORMAT_S24_LE,  SND_PCM_FORMAT_S24_BE,
            SND_PCM_FORMAT_S16_LE,  SND_PCM_FORMAT_S16_BE,
            SND_PCM_FORMAT_U8
        };
        static const snd_pcm_format_t formats16[] = {
            SND_PCM_FORMAT_S16_LE,  SND_PCM_FORMAT_S16_BE,
            SND_PCM_FORMAT_S32_LE,  SND_PCM_FORMAT_S32_BE,
            SND_PCM_FORMAT_S24_3LE, SND_PCM_FORMAT_S24_3BE,
            SND_PCM_FORMAT_S24_LE,  SND_PCM_FORMAT_S24_BE,
            SND_PCM_FORMAT_U8
        };
        gboolean                      in24    = xmms_format_bytes(effectf->xmms_format) == 4;
        const snd_pcm_format_t*       formats = in24 ? formats24 : formats16;
        unsigned int                  i, nformats = in24 ? G_N_ELEMENTS(formats24) :
                                                    G_N_ELEMENTS(formats16);

        outputf->format = SND_PCM_FORMAT_UNKNOWN;

        for (i = 0; i < nformats; i++)
        {
            if (snd_pcm_hw_params_set_format(alsa_pcm, hwparams,
                                             formats[i]) == 0)
            {
                outputf->format = formats[i];
                break;
            }
        }

        if (outputf->format != SND_PCM_FORMAT_UNKNOWN &&
            outputf->format != effectf->format)
        {
            switch (outputf->format)
            {
            case SND_PCM_FORMAT_S24_3LE:
            case SND_PCM_FORMAT_S24_LE:
                outputf->xmms_format = FMT_S32_LE;
                alsa_pack24          = TRUE;
                break;
            case SND_PCM_FORMAT_S24_3BE:
            case SND_PCM_FORMAT_S24_BE:
                outputf->xmms_format = FMT_S32_BE;
                alsa_pack24          = TRUE;
                break;
            default:
                outputf->xmms_format = format_from_alsa(outputf->format);
                break;
            }

            debug("Converting format from %s to %s",
                  snd_pcm_format_name(effectf->format),
                  snd_pcm_format_name(outputf->format));

            if ((int) outputf->xmms_format < 0)
            {
                return -1;
            }

            alsa_convert_func =
                xmms_convert_get_func(outputf->xmms_format,
                                      effectf->xmms_format);

            if (alsa_convert_func == NULL &&
                outputf->xmms_format != effectf->xmms_format)
            {
                return -1;
            }
        }
        else
        {
            g_warning("alsa_setup(): Sample format not "
                      "available for playback: %s",
                      snd_strerror(-err));
            return -1;
        }
    }

    snd_pcm_hw_params_set_channels_near(alsa_pcm, hwparams, &outputf->channels);

    if (outputf->channels != effectf->channels)
    {
        debug("Converting channels from %u to %u",
              effectf->channels, outputf->channels);
        alsa_stereo_convert_func =
            xmms_convert_get_channel_func(outputf->xmms_format,
                                          outputf->channels,
                                          effectf->channels);

        /* Other counts (e.g. 5.1 on a stereo device): mix */
        if (alsa_stereo_convert_func == NULL)
        {
            alsa_channel_mix = TRUE;
        }
    }

    snd_pcm_hw_params_set_rate_near(alsa_pcm, hwparams, &outputf->rate, 0);

    if (outputf->rate == 0)
    {
        g_warning("alsa_setup(): No usable samplerate available.");
        return -1;
    }

    if (outputf->rate != effectf->rate)
    {
        debug("Converting samplerate from %u to %u",
              effectf->rate, outputf->rate);
        alsa_resample = TRUE;
    }

    alsa_buffer_time = alsa_cfg.buffer_time * 1000;

    if ((err = snd_pcm_hw_params_set_buffer_time_near(alsa_pcm, hwparams, &alsa_buffer_time, 0)) < 0)
    {
        g_warning("alsa_setup(): Set buffer time failed: %s.",
                  snd_strerror(-err));
        return -1;
    }

    alsa_period_time = alsa_cfg.period_time * 1000;

    if ((err = snd_pcm_hw_params_set_period_time_near(alsa_pcm, hwparams, &alsa_period_time, 0)) < 0)
    {
        g_warning("alsa_setup(): Set period time failed: %s.",
                  snd_strerror(-err));
        return -1;
    }

    if (snd_pcm_hw_params(alsa_pcm, hwparams) < 0)
    {
        if (alsa_cfg.debug)
        {
            snd_pcm_hw_params_dump(hwparams, logs);
        }

        g_warning("alsa_setup(): Unable to install hw params");
        return -1;
    }

    if ((err = snd_pcm_hw_params_get_buffer_size(hwparams, &alsa_buffer_size)) < 0)
    {
        g_warning("alsa_setup(): snd_pcm_hw_params_get_buffer_size() "
                  "failed: %s",
                  snd_strerror(-err));
        return -1;
    }

    if ((err = snd_pcm_hw_params_get_period_size(hwparams, &alsa_period_size, 0)) < 0)
    {
        g_warning("alsa_setup(): snd_pcm_hw_params_get_period_size() "
                  "failed: %s",
                  snd_strerror(-err));
        return -1;
    }

    alsa_can_pause = snd_pcm_hw_params_can_pause(hwparams);

    alsa_setup_chmap();

    snd_pcm_sw_params_alloca(&swparams);
    snd_pcm_sw_params_current(alsa_pcm, swparams);

    /* This has effect for non-mmap only */
    if ((err = snd_pcm_sw_params_set_start_threshold(alsa_pcm,
                                                     swparams, alsa_buffer_size - alsa_period_size)) < 0)
    {
        g_warning("alsa_setup(): setting start "
                  "threshold failed: %s", snd_strerror(-err));
    }

    if (snd_pcm_sw_params(alsa_pcm, swparams) < 0)
    {
        g_warning("alsa_setup(): Unable to install sw params");
        return -1;
    }

    if (alsa_cfg.debug)
    {
        snd_pcm_sw_params_dump(swparams, logs);
        snd_pcm_dump(alsa_pcm, logs);
    }

    bits_per_sample = snd_pcm_format_physical_width(outputf->format);
    alsa_bps        = (outputf->rate * bits_per_sample * outputf->channels) >> 3;

    if (mmap)
    {
        unsigned int chn;
        buffer = g_malloc(alsa_period_size * bits_per_sample / 8 * outputf->channels);
        areas  = g_malloc0(outputf->channels * sizeof(snd_pcm_channel_area_t));

        for (chn = 0; chn < outputf->channels; chn++)
        {
            areas[chn].addr  = buffer;
            areas[chn].first = chn * bits_per_sample;
            areas[chn].step  = outputf->channels * bits_per_sample;
        }
    }

    debug("Device setup: buffer time: %u, size: %zd.", alsa_buffer_time,
          snd_pcm_frames_to_bytes(alsa_pcm, alsa_buffer_size));
    debug("bits per sample: %d; frame size: %zd; Bps: %d",
          bits_per_sample, snd_pcm_frames_to_bytes(alsa_pcm, 1), alsa_bps);

    return 0;
}
