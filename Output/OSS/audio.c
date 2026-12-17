/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2001  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
 *  Copyright (C) 1999-2001  Haavard Kvaalen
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
#include "OSS.h"
#include "libxmms/util.h"
#include "libxmms/xconvert.h"
#include <errno.h>

#define NFRAGS 32

static gint      fd = 0;
static char*     buffer;
static gboolean  going, prebuffer, paused, unpause, do_pause, remove_prebuffer;
static gint      device_buffer_used, buffer_size, prebuffer_size, blk_size;
static gint      rd_index = 0, wr_index = 0;
static gint      output_time_offset = 0;
static guint64   written = 0, output_bytes = 0;
static gint      flush;
static gint      fragsize, device_buffer_size;
static gchar*    device_name;
static pthread_t buffer_thread;
static gboolean  realtime, select_works;

static int       (*oss_convert_func)(void** data, int length);
static int       (*oss_stereo_convert_func)(void** data, int length, int fmt);

/*
 * Conversions that involve 32-bit samples (24-bit audio) use the libxmms
 * converters; the functions above only handle 8 and 16 bit.
 */
static struct xmms_convert_buffers* hr_buffers;
/*
 * Channels: the stream (effect.channels, WAV/FLAC layout) is mixed to
 * mix_channels if the device can't take it (channel_mix), then put in
 * OSS's channel order L R C LFE LS RS LR RR (channel_remap, remap_map),
 * which can mean more device channels than the stream has (silent).
 */
static gboolean                     channel_mix, channel_remap;
static int                          in_frame;   /* bytes per input frame */
static int                          mix_channels;
static int                          remap_map[8];
static struct xmms_convert_buffers* mix_buffers;
static convert_func_t               hr_convert_func;
static convert_channel_func_t       hr_channel_func;

struct format_info{
    union {
        AFormat xmms;
        int     oss;
    }
        format;
    int frequency;
    int channels;
    int bps;
};

/*
 * The format of the data from the input plugin
 * This will never change during a song.
 */
struct format_info input;

/*
 * The format we get from the effect plugin.
 * This will be different from input if the effect plugin does
 * some kind of format conversion.
 */
struct format_info effect;

/*
 * The format of the data we actually send to the soundcard.
 * This might be different from effect if we need to resample or do
 * some other format conversion.
 */
struct format_info output;

static void oss_calc_device_buffer_used(void)
{
    audio_buf_info buf_info;

    if (paused)
    {
        device_buffer_used = 0;
    }
    else if (!ioctl(fd, SNDCTL_DSP_GETOSPACE, &buf_info))
    {
        device_buffer_used = (buf_info.fragstotal * buf_info.fragsize) - buf_info.bytes;
    }
}

static int oss_calc_bitrate(int oss_fmt, int rate, int channels)
{
    int bitrate = rate * channels;

    if (oss_fmt == AFMT_U16_BE || oss_fmt == AFMT_U16_LE ||
        oss_fmt == AFMT_S16_BE || oss_fmt == AFMT_S16_LE)
    {
        bitrate *= 2;
    }
    else if (oss_fmt == AFMT_S32_LE || oss_fmt == AFMT_S32_BE)
    {
        bitrate *= 4;
    }

    return bitrate;
}

static int oss_get_format(AFormat fmt)
{
    int format = 0;

    switch (fmt)
    {
    case FMT_U8:
        format = AFMT_U8;
        break;
    case FMT_S8:
        format = AFMT_S8;
        break;
    case FMT_U16_LE:
        format = AFMT_U16_LE;
        break;
    case FMT_U16_BE:
        format = AFMT_U16_BE;
        break;
    case FMT_U16_NE:
#ifdef WORDS_BIGENDIAN
        format = AFMT_U16_BE;
#else
        format = AFMT_U16_LE;
#endif
        break;
    case FMT_S16_LE:
        format = AFMT_S16_LE;
        break;
    case FMT_S16_BE:
        format = AFMT_S16_BE;
        break;
    case FMT_S16_NE:
#ifdef WORDS_BIGENDIAN
        format = AFMT_S16_BE;
#else
        format = AFMT_S16_LE;
#endif
        break;
    case FMT_S32_LE:
        format = AFMT_S32_LE;
        break;
    case FMT_S32_BE:
        format = AFMT_S32_BE;
        break;
    case FMT_S32_NE:
#ifdef WORDS_BIGENDIAN
        format = AFMT_S32_BE;
#else
        format = AFMT_S32_LE;
#endif
        break;
    }

    return format;
}

/* XMMS format of an OSS format, -1 if there is none */
static int oss_to_xmms(int oss_fmt)
{
    switch (oss_fmt)
    {
    case AFMT_U8:
        return FMT_U8;
    case AFMT_S8:
        return FMT_S8;
    case AFMT_U16_LE:
        return FMT_U16_LE;
    case AFMT_U16_BE:
        return FMT_U16_BE;
    case AFMT_S16_LE:
        return FMT_S16_LE;
    case AFMT_S16_BE:
        return FMT_S16_BE;
    case AFMT_S32_LE:
        return FMT_S32_LE;
    case AFMT_S32_BE:
        return FMT_S32_BE;
    default:
        return -1;
    }
}

static gboolean oss_is_32(int oss_fmt)
{
    return oss_fmt == AFMT_S32_LE || oss_fmt == AFMT_S32_BE;
}

static void oss_setup_format(AFormat fmt, int rate, int nch)
{
    effect.format.xmms = fmt;
    effect.frequency   = rate;
    effect.channels    = nch;
    effect.bps         = oss_calc_bitrate(oss_get_format(fmt), rate, nch);

    output.format.oss  = oss_get_format(fmt);
    output.frequency   = rate;
    output.channels    = nch;

    fragsize           = 0;

    while ((1L << fragsize) < effect.bps / 25)
    {
        fragsize++;
    }

    fragsize--;

    device_buffer_size = ((1L << fragsize) * (NFRAGS + 1));

    oss_set_audio_params();

    output.bps = oss_calc_bitrate(output.format.oss, output.frequency,
                                  output.channels);
}

gint oss_get_written_time(void)
{
    if (!going)
    {
        return 0;
    }

    /* written counts input bytes (before any effect) */
    return (written * 1000) / input.bps;
}

gint oss_get_output_time(void)
{
    guint64 bytes;

    if (!fd || !going)
    {
        return 0;
    }

    if (realtime)
    {
        oss_calc_device_buffer_used();
    }

    bytes = output_bytes < (guint64)device_buffer_used ?
            0 : output_bytes - (guint64)device_buffer_used;

    return output_time_offset + ((bytes * 1000) / output.bps);
}

static int oss_used(void)
{
    if (realtime)
    {
        return 0;
    }
    else
    {
        if (wr_index >= rd_index)
        {
            return wr_index - rd_index;
        }

        return buffer_size - (rd_index - wr_index);
    }
}

gint oss_playing(void)
{
    if (!going)
    {
        return FALSE;
    }

    if (realtime)
    {
        oss_calc_device_buffer_used();
    }

    if (!paused && !do_pause && !oss_used() && (device_buffer_used - (3 * blk_size)) <= 0)
    {
        return FALSE;
    }

    return TRUE;
}

gint oss_free(void)
{
    if (!realtime)
    {
        if (remove_prebuffer && prebuffer)
        {
            prebuffer        = FALSE;
            remove_prebuffer = FALSE;
        }

        if (prebuffer)
        {
            remove_prebuffer = TRUE;
        }

        if (rd_index > wr_index)
        {
            return (rd_index - wr_index) - device_buffer_size - 1;
        }

        return (buffer_size - (wr_index - rd_index)) - device_buffer_size - 1;
    }
    else if (paused)
    {
        return 0;
    }
    else
    {
        return 1000000;
    }
}

static void oss_write_audio(gpointer data, int length)
{
    ssize_t        len;
    audio_buf_info abuf_info;
    AFormat        new_format;
    int            new_frequency, new_channels;
    EffectPlugin*  ep;

    new_format    = input.format.xmms;
    new_frequency = input.frequency;
    new_channels  = input.channels;

    ep            = get_current_effect_plugin();

    if (effects_enabled() && ep && ep->query_format)
    {
        ep->query_format(&new_format, &new_frequency, &new_channels);
    }

    if (new_format != effect.format.xmms ||
        new_frequency != effect.frequency ||
        new_channels != effect.channels)
    {
        output_time_offset += (output_bytes * 1000) / output.bps;
        output_bytes        = 0;
        close(fd);
        fd                  = open(device_name, O_WRONLY);
        oss_setup_format(new_format, new_frequency, new_channels);
    }

    if (effects_enabled() && ep && ep->mod_samples)
    {
        length = ep->mod_samples(&data, length,
                                 input.format.xmms,
                                 input.frequency,
                                 input.channels);
    }

    if (channel_mix)
    {
        length = xmms_convert_channels(mix_buffers, effect.format.xmms,
                                       mix_channels, effect.channels,
                                       &data, length);
    }

    if (channel_remap)
    {
        length = xmms_convert_remap(mix_buffers, effect.format.xmms,
                                    output.channels, mix_channels, remap_map,
                                    &data, length);
    }

    if (realtime && !ioctl(fd, SNDCTL_DSP_GETOSPACE, &abuf_info))
    {
        while (abuf_info.bytes < length)
        {
            xmms_usleep(10000);

            if (ioctl(fd, SNDCTL_DSP_GETOSPACE, &abuf_info))
            {
                break;
            }
        }
    }

    if (oss_convert_func != NULL)
    {
        length = oss_convert_func(&data, length);
    }

    if (hr_convert_func != NULL)
    {
        length = hr_convert_func(hr_buffers, &data, length);
    }

    if (oss_stereo_convert_func != NULL)
    {
        length = oss_stereo_convert_func(&data, length,
                                         output.format.oss);
    }

    if (hr_channel_func != NULL)
    {
        length = hr_channel_func(hr_buffers, &data, length);
    }

    if (effect.frequency != output.frequency)
    {
        length = xmms_convert_resample(mix_buffers, oss_to_xmms(output.format.oss),
                                       output.channels, &data, length,
                                       effect.frequency, output.frequency);
    }

    len = xmms_write_all(fd, data, length);

    if (len >= 0)
    {
        output_bytes += len;
    }
}

void oss_write(gpointer ptr, int length)
{
    int cnt, off = 0;

    if (!realtime)
    {
        remove_prebuffer = FALSE;

        written         += length;

        while (length > 0)
        {
            cnt      = MIN(length, buffer_size - wr_index);
            memcpy(buffer + wr_index, (char*)ptr + off, cnt);
            wr_index = (wr_index + cnt) % buffer_size;
            length  -= cnt;
            off     += cnt;
        }
    }
    else
    {
        if (paused)
        {
            return;
        }

        oss_write_audio(ptr, length);
        written += length;
    }
}

void oss_close(void)
{
    if (!going)
    {
        return;
    }

    going = 0;

    if (!realtime)
    {
        pthread_join(buffer_thread, NULL);
    }
    else
    {
        ioctl(fd, SNDCTL_DSP_RESET, 0);
        close(fd);
    }

    g_free(device_name);
    oss_free_convert_buffer();
    xmms_convert_buffers_destroy(hr_buffers);
    hr_buffers  = NULL;
    xmms_convert_buffers_destroy(mix_buffers);
    mix_buffers = NULL;
    channel_mix = FALSE;
    wr_index    = 0;
    rd_index    = 0;
}

void oss_flush(gint time)
{
    if (!realtime)
    {
        flush = time;

        while (flush != -1)
        {
            xmms_usleep(10000);
        }
    }
    else
    {
        ioctl(fd, SNDCTL_DSP_RESET, 0);
        close(fd);
        fd                 = open(device_name, O_WRONLY);
        oss_set_audio_params();
        output_time_offset = time;
        written            = ((guint64)time * input.bps) / 1000;
        output_bytes       = 0;
    }
}

void oss_pause(short p)
{
    if (!realtime)
    {
        if (p == TRUE)
        {
            do_pause = TRUE;
        }
        else
        {
            unpause = TRUE;
        }
    }
    else
    {
        paused = p;
    }
}

void* oss_loop(void* arg)
{
    (void) arg;
    gint           length, cnt;
    fd_set         set;
    struct timeval tv;

    while (going)
    {
        if (oss_used() > prebuffer_size)
        {
            prebuffer = FALSE;
        }

        if (oss_used() > 0 && !paused && !prebuffer)
        {
            tv.tv_sec  = 0;
            tv.tv_usec = 10000;
            FD_ZERO(&set);
            FD_SET(fd, &set);

            if (!select_works || (select(fd + 1, NULL, &set, NULL, &tv) > 0))
            {
                length = MIN(blk_size, oss_used());

                /* Whole frames: the channel conversions need them */
                if (length >= in_frame)
                {
                    length -= length % in_frame;
                }

                while (length > 0)
                {
                    cnt      = MIN(length, buffer_size - rd_index);
                    oss_write_audio(buffer + rd_index, cnt);
                    rd_index = (rd_index + cnt) % buffer_size;
                    length  -= cnt;
                }

                if (!oss_used())
                {
                    ioctl(fd, SNDCTL_DSP_POST, 0);
                }
            }
        }
        else
        {
            xmms_usleep(10000);
        }

        oss_calc_device_buffer_used();

        if (do_pause && !paused)
        {
            do_pause = FALSE;
            paused   = TRUE;
            /*
             * We lose some data here that is sent to the
             * soundcard, but not yet played.  I don't
             * think this is worth fixing.
             */
            ioctl(fd, SNDCTL_DSP_RESET, 0);
        }
        else if (unpause && paused)
        {
            unpause = FALSE;
            close(fd);
            fd      = open(device_name, O_WRONLY);
            oss_set_audio_params();
            paused  = FALSE;
        }

        if (flush != -1)
        {
            /*
             * This close and open is a work around of a
             * bug that exists in some drivers which cause
             * the driver to get fucked up by a reset
             */

            ioctl(fd, SNDCTL_DSP_RESET, 0);
            close(fd);
            fd                 = open(device_name, O_WRONLY);
            oss_set_audio_params();
            output_time_offset = flush;
            written            = ((guint64)flush * input.bps) / 1000;
            rd_index           = wr_index = output_bytes = 0;
            flush              = -1;
            prebuffer          = TRUE;
        }
    }

    ioctl(fd, SNDCTL_DSP_RESET, 0);
    close(fd);
    g_free(buffer);
    pthread_exit(NULL);
}

/* Ask the device for n channels; the number it will use */
static int oss_request_channels(int n)
{
    int channels = n, stereo;

    if (ioctl(fd, SNDCTL_DSP_CHANNELS, &channels) == -1 || channels < 1)
    {
        /* Old drivers: mono or stereo only */
        stereo   = n > 1;
        ioctl(fd, SNDCTL_DSP_STEREO, &stereo);
        channels = stereo + 1;
    }

    return channels;
}

/*
 * Choose the device channels for effect.channels (WAV/FLAC layout) and
 * how to get there.  OSS numbers channels L R C LFE LS RS LR RR: 3 and
 * 6 channels are the same as WAV, 4 (quad) and 5 go out as 6 with the
 * missing channels silent, 7 (6.1) is mixed to 7.1 and 7.1 has its side
 * and back pairs swapped.  A device that can't take that gets stereo.
 */
static void oss_set_channels(void)
{
    static const int quad[6]  = {0, 1, -1, -1, 2, 3};
    static const int five[6]  = {0, 1, 2, -1, 3, 4};
    static const int eight[8] = {0, 1, 2, 3, 6, 7, 4, 5};
    const int*       map      = NULL;
    int              n        = effect.channels;
    int              want      = n, got, i;

    mix_channels = n;

    switch (n)
    {
    case 4:
        want = 6;
        map  = quad;
        break;
    case 5:
        want = 6;
        map  = five;
        break;
    case 7:
        mix_channels = 8;
        want         = 8;
        map          = eight;
        break;
    case 8:
        map = eight;
        break;
    default:
        break;
    }

    got = oss_request_channels(want);

    if (got != want)
    {
        /* Mix to what the device has, stereo if it isn't mono/stereo */
        if (got > 2)
        {
            got = oss_request_channels(2);
        }

        mix_channels = got;
        map          = NULL;
        want         = got;
    }

    output.channels = want;
    channel_mix     = mix_channels != n;
    channel_remap   = map != NULL;

    for (i = 0; map && i < want; i++)
    {
        remap_map[i] = map[i];
    }
}

void oss_set_audio_params(void)
{
    int            frag, ret;
    struct timeval tv;
    fd_set         set;

    ioctl(fd, SNDCTL_DSP_RESET, 0);
    frag = (NFRAGS << 16) | fragsize;
    ioctl(fd, SNDCTL_DSP_SETFRAGMENT, &frag);
    /*
     * Set the stream format.  This ioctl() might fail, but should
     * return a format that works if it does.
     */
    ioctl(fd, SNDCTL_DSP_SETFMT, &output.format.oss);

    if (ioctl(fd, SNDCTL_DSP_SETFMT, &output.format.oss) == -1)
    {
        g_warning("SNDCTL_DSP_SETFMT ioctl failed: %s",
                  strerror(errno));
    }

    /*
     * SNDCTL_DSP_SETFMT leaves the format the device will use: a device
     * without 32-bit support gives another format (often its default,
     * 8 bit), and the data is converted to that below.  16 or 32-bit
     * input should not go down to 8 bit, so ask for 16 bit first.
     */
    if (xmms_format_bytes(effect.format.xmms) >= 2 &&
        (output.format.oss == AFMT_U8 || output.format.oss == AFMT_S8))
    {
        static const int formats16[] = {AFMT_S16_NE, AFMT_S16_LE, AFMT_S16_BE};
        unsigned int     i;

        for (i = 0; i < G_N_ELEMENTS(formats16); i++)
        {
            int f = formats16[i];

            if (ioctl(fd, SNDCTL_DSP_SETFMT, &f) != -1 && f == formats16[i])
            {
                output.format.oss = f;
                break;
            }
        }
    }

    if (oss_to_xmms(output.format.oss) < 0)
    {
        g_warning("OSS: the device uses an unsupported sample format (0x%x); "
                  "trying 16 bit", output.format.oss);
        output.format.oss = AFMT_S16_NE;
        ioctl(fd, SNDCTL_DSP_SETFMT, &output.format.oss);
    }

    oss_set_channels();

    /*
     * The device sets the nearest rate it supports; above its maximum
     * that is the highest rate, and the data is resampled to it.
     */
    if (ioctl(fd, SNDCTL_DSP_SPEED, &output.frequency) == -1)
    {
        g_warning("SNDCTL_DSP_SPEED ioctl failed: %s", strerror(errno));
    }

    /* Also used to resample (oss_write_audio()) */
    if ((channel_mix || channel_remap || output.frequency != effect.frequency) &&
        !mix_buffers)
    {
        mix_buffers = xmms_convert_buffers_new();
    }

    if (mix_buffers)
    {
        xmms_convert_buffers_free(mix_buffers);  /* also resets the resampler */
    }

    if (ioctl(fd, SNDCTL_DSP_GETBLKSIZE, &blk_size) == -1)
    {
        blk_size = 1L << fragsize;
    }

    oss_convert_func        = NULL;
    oss_stereo_convert_func = NULL;
    hr_convert_func         = NULL;
    hr_channel_func         = NULL;

    if (oss_is_32(output.format.oss) ||
        xmms_format_bytes(effect.format.xmms) == 4)
    {
        AFormat out = oss_to_xmms(output.format.oss);

        if (!hr_buffers)
        {
            hr_buffers = xmms_convert_buffers_new();
        }

        xmms_convert_buffers_free(hr_buffers);
        hr_convert_func = xmms_convert_get_func(out, effect.format.xmms);
        hr_channel_func = NULL;         /* channel_mix does it */
    }
    else
    {
        oss_stereo_convert_func = NULL; /* channel_mix does it */
        oss_convert_func        =
            oss_get_convert_func(output.format.oss,
                                 oss_get_format(effect.format.xmms));
    }

    output.bps = oss_calc_bitrate(output.format.oss, output.frequency,
                                  output.channels);

    /*
     * Stupid hack to find out if the driver support selects, some
     * drivers won't work properly without a select and some won't
     * work with a select :/
     */

    tv.tv_sec  = 0;
    tv.tv_usec = 50000;
    FD_ZERO(&set);
    FD_SET(fd, &set);
    ret = select(fd + 1, NULL, &set, NULL, &tv);

    if (ret > 0)
    {
        select_works = TRUE;
    }
    else
    {
        select_works = FALSE;
    }
}

gint oss_open(AFormat fmt, gint rate, gint nch)
{
    if (oss_cfg.use_alt_audio_device && oss_cfg.alt_audio_device)
    {
        device_name = g_strdup(oss_cfg.alt_audio_device);
    }
    else
    {
        if (oss_cfg.audio_device > 0)
        {
            device_name = g_strdup_printf("%s%d", DEV_DSP, oss_cfg.audio_device);
        }
        else
        {
            device_name = g_strdup(DEV_DSP);
        }
    }

    fd = open(device_name, O_WRONLY);

    if (fd == -1)
    {
        g_warning("oss_open(): Failed to open audio device (%s): %s",
                  device_name, strerror(errno));
        g_free(device_name);
        return 0;
    }

    input.format.xmms = fmt;
    input.frequency   = rate;
    input.channels    = nch;
    input.bps         = oss_calc_bitrate(oss_get_format(fmt), rate, nch);
    in_frame          = MAX(xmms_format_bytes(fmt) * nch, 1);

    oss_setup_format(fmt, rate, nch);

    realtime = xmms_check_realtime_priority();

    if (!realtime)
    {
        /* 64 bit: 24-bit audio at high rates overflows an int */
        buffer_size = (gint) (((gint64) oss_cfg.buffer_size * input.bps) / 1000);

        if (buffer_size < 8192)
        {
            buffer_size = 8192;
        }

        prebuffer_size = (buffer_size * oss_cfg.prebuffer) / 100;

        if (buffer_size - prebuffer_size < 4096)
        {
            prebuffer_size = buffer_size - 4096;
        }

        buffer_size += device_buffer_size;
        buffer_size -= buffer_size % in_frame;      /* frames never wrap */
        buffer       = g_malloc0(buffer_size);
    }

    flush            = -1;
    prebuffer        = TRUE;
    wr_index         = rd_index = output_time_offset = written = output_bytes = 0;
    paused           = FALSE;
    do_pause         = FALSE;
    unpause          = FALSE;
    remove_prebuffer = FALSE;

    going            = 1;

    if (!realtime)
    {
        pthread_create(&buffer_thread, NULL, oss_loop, NULL);
    }

    return 1;
}
