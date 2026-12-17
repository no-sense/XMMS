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
 * Plays audio files and HTTP(S) streams with libavformat / libavcodec,
 * in all formats supported by those libraries.
 * Supports 8, 16, 24, 32-bit and float audio, up to 8 channels.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include <time.h>

#include "ffmpeg.h"

#include <glib/gstdio.h>

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
#include <libavutil/replaygain.h>

/* Bytes handed to the output plugin at a time */
#define FFMPEG_CHUNK_SIZE 2048

/* Most channels passed to the output plugin */
#define FFMPEG_MAX_CHANNELS 8

typedef struct
{
    gchar*           filename;
    FfStream*        net;                 /* HTTP(S) stream, NULL for files */
    gboolean         output_open;
    gboolean         finished;            /* the decode thread has ended */
    gboolean         paused;              /* pause asked, also before the output opened */

    AVFormatContext* fmt;
    AVCodecContext*  dec;
    AVPacket*        pkt;
    AVFrame*         frame;
    int              stream;              /* audio stream index */

    gboolean         going;
    gboolean         eof;
    gint             seek_to;

    gboolean         draining;            /* end of the file sent to the decoder */
    gboolean         have_frame;          /* frame decoded but not converted yet */
    gint64           first_pts;           /* pts of the first sample (time 0) */
    gint64           skip_to;             /* after a seek: target pts, not reached yet */
    gint64           skip_left;           /* samples still to drop for the target */
    gint64           skip_nopts;          /* frames without pts dropped meanwhile */
    gboolean         new_link;            /* a new link: drop its priming samples */
    gboolean         link_flushed;        /* decoder reset for the new link */
    guint            errors;              /* decoding errors */

    /* audio format */
    gint rate;
    gint channels;
    enum AVSampleFormat sample_fmt;

    gdouble  scale;                       /* ReplayGain factor */
    gboolean float_src;                   /* float source: always the float path */
    gboolean dither;                      /* for the current frame */

    AFormat  out_fmt;                     /* Output format */
    guint    out_bytes, out_qbits;

    gchar*   title;
    gchar*   tag_title;                   /* streams: title from the tags, or NULL */
    gchar*   icy;                         /* streams: last ICY title, or NULL */
    gint     length;                      /* ms, -1 if unknown */
    gint     bitrate;                     /* bits per second */
    gint64   br_bits;                     /* live bitrate: packet bits ... */
    gint64   br_samples;                  /* ... over this many decoded samples */

    guchar*  buf;                         /* PCM data buffer, out_fmt */
    gsize    buf_len, buf_size;
    gdouble* fbuf;                        /* float path: one frame, interleaved */
    gsize    fbuf_size;                   /* samples */
}
FfState;

FfmpegConfig      ffmpeg_cfg;

static FfState*   state;
static pthread_t  decode_thread;
static gboolean   audio_error;

static GtkWidget* window = NULL;
static GtkWidget* filename_entry;
static GtkWidget* title_entry, * artist_entry, * album_entry, * year_entry;
static GtkWidget* tracknum_entry, * comment_entry, * genre_entry;
static GtkWidget* info_format, * info_codec, * info_channels, * info_bits;
static GtkWidget* info_samplerate, * info_bitrate, * info_length;
static GtkWidget* info_mpeg, * info_replaygain, * info_encoder, * info_filesize;

static void ffmpeg_init(void);
static int  ffmpeg_is_our_file(char* filename);
static void ffmpeg_play_file(char* filename);
static void ffmpeg_stop(void);
static void ffmpeg_pause(short p);
static void ffmpeg_seek(int time);
static int  ffmpeg_get_time(void);
static void ffmpeg_get_song_info(char* filename, char** title, int* length);
static void ffmpeg_file_info_box(char* filename);

InputPlugin ffmpeg_ip =
{
    NULL,                       /* handle */
    NULL,                       /* filename */
    NULL,                       /* description */
    ffmpeg_init,
    ffmpeg_about,
    ffmpeg_configure,
    ffmpeg_is_our_file,
    NULL,                       /* scan_dir */
    ffmpeg_play_file,
    ffmpeg_stop,
    ffmpeg_pause,
    ffmpeg_seek,
    ffmpeg_set_eq,
    ffmpeg_get_time,
    NULL,                       /* get_volume */
    NULL,                       /* set_volume */
    NULL,                       /* cleanup */
    NULL,                       /* get_vis_type */
    NULL,                       /* add_vis_pcm */
    NULL,                       /* set_info */
    NULL,                       /* set_info_text */
    ffmpeg_get_song_info,
    ffmpeg_file_info_box,
    NULL                        /* output */
};

InputPlugin* get_iplugin_info(void)
{
    ffmpeg_ip.description = g_strdup_printf(_("FFmpeg %s input plugin"), VERSION);
    return &ffmpeg_ip;
}

static void ffmpeg_init(void)
{
    /* Damaged files would fill the terminal; the first error is shown below */
    av_log_set_level(AV_LOG_QUIET);
    ffmpeg_read_config();
}

/* ------------------------------------------------------------------ */
/* Opening files                                                      */

/*
 * Open a local file.  Only the file protocol is allowed, so playlist-
 * like formats (HLS, concat) can't make the plugin open URLs, and a
 * file name like "http:x" or "concat:a|b" is just a file name.
 */
static AVFormatContext* ffmpeg_open_input(const char* filename)
{
    AVFormatContext* fmt  = NULL;
    AVDictionary*    opts = NULL;
    gchar*           url;
    int              ret;

    if (strstr(filename, "://"))
    {
        return NULL;
    }

    url = g_strconcat("file:", filename, NULL);
    av_dict_set(&opts, "protocol_whitelist", "file", 0);
    ret = avformat_open_input(&fmt, url, NULL, &opts);
    av_dict_free(&opts);
    g_free(url);

    return ret < 0 ? NULL : fmt;
}

/* The audio stream to play, -1 if none; probes the streams if needed */
static int ffmpeg_audio_stream(AVFormatContext* fmt, gboolean probe)
{
    int ret = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);

    if ((ret < 0 || fmt->duration == AV_NOPTS_VALUE) && probe)
    {
        if (avformat_find_stream_info(fmt, NULL) < 0)
        {
            return ret < 0 ? -1 : ret;
        }

        ret = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    }

    return ret < 0 ? -1 : ret;
}

/* Length in ms, -1 if unknown */
static gint ffmpeg_length(AVFormatContext* fmt, int stream)
{
    gint64 ms = -1;

    if (fmt->duration != AV_NOPTS_VALUE && fmt->duration > 0)
    {
        ms = av_rescale(fmt->duration, 1000, AV_TIME_BASE);
    }
    else if (stream >= 0 && fmt->streams[stream]->duration != AV_NOPTS_VALUE &&
             fmt->streams[stream]->duration > 0)
    {
        ms = av_rescale_q(fmt->streams[stream]->duration, fmt->streams[stream]->time_base,
                          (AVRational) {1, 1000});
    }

    return ms > 0 && ms <= G_MAXINT ? (gint) ms : -1;
}

/* ------------------------------------------------------------------ */
/* File detection                                                     */

/* Extensions this plugin takes by name */
static const char* const ffmpeg_extensions[] =
{
    /* AAC, ALAC and other MPEG-4 audio */
    "aac",  "adts", "m4a",  "m4b",  "m4r",   "mp4", "3gp",    "3g2",
    /* Dolby, DTS and MLP */
    "ac3",  "eac3", "ec3",  "dts",  "dtshd", "thd", "truehd", "mlp",
    /* MPEG audio */
    "mp3",  "mp2",  "mp1",  "mpa",  "m2a",
    /* Ogg (Vorbis, Opus, FLAC) and FLAC */
    "ogg",  "oga",  "flac", "fla",
    /* Musepack, TwinVQ */
    "mpc",  "mp+",  "mpp",  "vqf",  "vql",   "vqe",
    /* Opus and Speex */
    "opus", "spx",
    /* Lossless */
    "ape",  "wv",   "tta",  "tak",  "shn",   "dsf", "dff",
    /* Windows Media, RealAudio */
    "wma",  "asf",  "ra",   "rm",
    /* Matroska / WebM audio */
    "mka",  "weba", "webm",
    /* Other PCM and speech formats */
    "wav",  "aif",  "aiff", "aifc", "au",    "snd", "caf",    "w64","voc","amr", "awb",
    "gsm",
    NULL
};

static gboolean ffmpeg_detect_by_extension(const char* filename)
{
    const char* base = strrchr(filename, '/');
    const char* ext  = strrchr(base ? base : filename, '.');
    int         i;

    if (ext == NULL)
    {
        return FALSE;
    }

    for (i = 0; ffmpeg_extensions[i]; i++)
    {
        if (g_ascii_strcasecmp(ext + 1, ffmpeg_extensions[i]) == 0)
        {
            return TRUE;
        }
    }

    return FALSE;
}

static gboolean ffmpeg_detect_by_content(const char* filename)
{
    AVFormatContext* fmt;
    int              stream;
    gboolean         ret = FALSE;

    if ((fmt = ffmpeg_open_input(filename)) == NULL)
    {
        return FALSE;
    }

    if ((stream = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0)) < 0 &&
        avformat_find_stream_info(fmt, NULL) >= 0)
    {
        stream = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    }

    if (stream >= 0)
    {
        ret = avcodec_find_decoder(fmt->streams[stream]->codecpar->codec_id) != NULL;
    }

    avformat_close_input(&fmt);
    return ret;
}

/*
 * Every input plugin is asked about every file added to the playlist,
 */
static int ffmpeg_is_our_file(char* filename)
{
    /* http:// and https:// */
    if (ffmpeg_is_stream(filename))
    {
        return TRUE;
    }

    if (strstr(filename, "://"))
    {
        return FALSE;
    }

    switch (ffmpeg_cfg.detect_by)
    {
    case FFMPEG_DETECT_CONTENT:
        return ffmpeg_detect_by_content(filename);
    case FFMPEG_DETECT_BOTH:
        return ffmpeg_detect_by_extension(filename) || ffmpeg_detect_by_content(filename);
    case FFMPEG_DETECT_EXTENSION:
    default:
        return ffmpeg_detect_by_extension(filename);
    }
}

/* ------------------------------------------------------------------ */
/* Tags                                                               */

/*
 * Value of tag 'name' (case-insensitive) or NULL.  Most formats keep
 * tags in the container, Ogg and Matroska also per stream.
 */
static gchar* ffmpeg_tag_get(const AVFormatContext* fmt, int stream, const char* name)
{
    const AVDictionaryEntry* e = av_dict_get(fmt->metadata, name, NULL, 0);

    if ((!e || !*e->value) && stream >= 0)
    {
        e = av_dict_get(fmt->streams[stream]->metadata, name, NULL, 0);
    }

    return e && *e->value ? g_strdup(e->value) : NULL;
}

static gchar* ffmpeg_tag_get2(const AVFormatContext* fmt, int stream, const char* name,
                              const char* fallback)
{
    gchar* value = ffmpeg_tag_get(fmt, stream, name);

    return value || !fallback ? value : ffmpeg_tag_get(fmt, stream, fallback);
}

static gchar* ffmpeg_make_title(const gchar* filename, const AVFormatContext* fmt, int stream)
{
    TitleInput* input;
    gchar*      title, * path, * tmp, * ext;

    XMMS_NEW_TITLEINPUT(input);

    /* %f: name without extension, %e: extension, %F: directory ending in / */
    path             = g_path_get_dirname(filename);
    input->file_name = g_path_get_basename(filename);
    ext              = strrchr((gchar*) input->file_name, '.');

    if (ext && ext != input->file_name)
    {
        *ext++ = '\0';
    }
    else
    {
        ext = NULL;
    }

    input->file_ext  = ext;
    input->file_path = g_str_has_suffix(path, "/") ? g_strdup(path) : g_strconcat(path, "/", NULL);

    if (fmt)
    {
        input->track_name = ffmpeg_tag_get(fmt, stream, "title");
        input->performer  = ffmpeg_tag_get2(fmt, stream, "artist", "album_artist");
        input->album_name = ffmpeg_tag_get(fmt, stream, "album");
        input->date       = ffmpeg_tag_get2(fmt, stream, "date", "year");
        input->genre      = ffmpeg_tag_get(fmt, stream, "genre");
        input->comment    = ffmpeg_tag_get2(fmt, stream, "comment", "description");

        if ((tmp = ffmpeg_tag_get2(fmt, stream, "track", "tracknumber")) != NULL)
        {
            input->track_number = atoi(tmp);
            g_free(tmp);
        }

        if (input->date)
        {
            input->year = atoi(input->date);
        }
    }

    title = xmms_get_titlestring(ffmpeg_cfg.title_override && ffmpeg_cfg.title_format ?
                                 ffmpeg_cfg.title_format : xmms_get_gentitle_format(),
                                 input);

    g_free(input->track_name);
    g_free(input->performer);
    g_free(input->album_name);
    g_free(input->date);
    g_free(input->genre);
    g_free(input->comment);
    g_free((gchar*) input->file_name);
    g_free(input->file_path);
    g_free(input);
    g_free(path);

    if (!title || !*title)
    {
        /* No usable tags; use the file name without extension */
        gchar* ext;

        g_free(title);
        title = g_strdup(g_basename(filename));

        if ((ext = strrchr(title, '.')) != NULL)
        {
            *ext = '\0';
        }
    }

    return title;
}

/*
 * Tag gains are limited to this range: more than +24 dB only comes from
 * a broken tag and would turn the noise floor into full-scale noise.
 */
#define FFMPEG_RG_MIN_GAIN (-51.0)
#define FFMPEG_RG_MAX_GAIN 24.0

/*
 * A ReplayGain tag value ("-6.54 dB", "0.988"), in any locale.  FALSE if
 * it isn't a finite number (nan, inf, empty): the tag is ignored.
 */
static gboolean ffmpeg_tag_number(const gchar* str, gdouble* value)
{
    gchar*  end;
    gdouble v;

    if (!str)
    {
        return FALSE;
    }

    v = g_ascii_strtod(str, &end);

    if (end == str || !isfinite(v))
    {
        return FALSE;
    }

    *value = v;
    return TRUE;
}

/* ReplayGain side data of the stream (Musepack headers, APE/ID3 tags) */
static const AVReplayGain* ffmpeg_replaygain_side_data(const AVStream* st)
{
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(60, 31, 100)
    const AVPacketSideData* sd = av_packet_side_data_get(st->codecpar->coded_side_data,
                                                         st->codecpar->nb_coded_side_data,
                                                         AV_PKT_DATA_REPLAYGAIN);

    return sd && sd->size >= sizeof(AVReplayGain) ? (const AVReplayGain*) sd->data : NULL;
#else
    size_t         size = 0;
    const uint8_t* data = av_stream_get_side_data(st, AV_PKT_DATA_REPLAYGAIN, &size);

    return data && size >= sizeof(AVReplayGain) ? (const AVReplayGain*) data : NULL;
#endif
}

/*
 * Gain (dB) and peak (0 if unknown) for track (album = FALSE) or album:
 * REPLAYGAIN_* tags, Opus R128_* tags (Q7.8 dB relative to -23 LUFS,
 * +5 dB for the ReplayGain reference level), then the side data.
 */
static gboolean ffmpeg_replaygain_get(const AVFormatContext* fmt, int stream, gboolean album,
                                      gdouble* gain, gdouble* peak)
{
    const AVReplayGain* rg;
    gchar*              str;
    gboolean            ok;

    *peak = 0.0;
    str   = ffmpeg_tag_get(fmt, stream, album ? "REPLAYGAIN_ALBUM_GAIN" : "REPLAYGAIN_TRACK_GAIN");
    ok    = ffmpeg_tag_number(str, gain);
    g_free(str);

    if (ok)
    {
        str = ffmpeg_tag_get(fmt, stream, album ? "REPLAYGAIN_ALBUM_PEAK" : "REPLAYGAIN_TRACK_PEAK");

        /* An invalid or non-positive peak counts as missing */
        if (!ffmpeg_tag_number(str, peak) || *peak < 0.0)
        {
            *peak = 0.0;
        }

        g_free(str);
        return TRUE;
    }

    str = ffmpeg_tag_get(fmt, stream, album ? "R128_ALBUM_GAIN" : "R128_TRACK_GAIN");
    ok  = ffmpeg_tag_number(str, gain);
    g_free(str);

    if (ok)
    {
        *gain = *gain / 256.0 + 5.0;
        return TRUE;
    }

    if ((rg = ffmpeg_replaygain_side_data(fmt->streams[stream])) != NULL)
    {
        int32_t  g = album ? rg->album_gain : rg->track_gain;
        uint32_t p = album ? rg->album_peak : rg->track_peak;

        if (g != INT32_MIN)
        {
            *gain = g / 100000.0;
            *peak = p / 100000.0;
            return TRUE;
        }
    }

    return FALSE;
}

/*
 * ReplayGain scale factor, 1.0 if disabled or the tags are missing or
 * invalid.
 */
static gdouble ffmpeg_replaygain_scale(const AVFormatContext* fmt, int stream)
{
    gboolean album = ffmpeg_cfg.replaygain_mode == FFMPEG_REPLAYGAIN_ALBUM;
    gdouble  scale, gain, peak;

    if (!ffmpeg_cfg.replaygain)
    {
        return 1.0;
    }

    /* Fall back to the other mode if this one isn't tagged */
    if (!ffmpeg_replaygain_get(fmt, stream, album, &gain, &peak) &&
        !ffmpeg_replaygain_get(fmt, stream, !album, &gain, &peak))
    {
        return 1.0;
    }

    gain  = CLAMP(gain, FFMPEG_RG_MIN_GAIN, FFMPEG_RG_MAX_GAIN);
    scale = pow(10.0, (gain + ffmpeg_cfg.replaygain_preamp) / 20.0);

    if (ffmpeg_cfg.prevent_clipping && peak > 0.0 && scale * peak > 1.0)
    {
        scale = 1.0 / peak;
    }

    return scale;
}

/* ------------------------------------------------------------------ */
/* Sample conversion                                                  */

/* Triangular (TPDF) dither noise */
static gdouble ffmpeg_dither_noise(void)
{
    gdouble a, b;

    a = (gdouble) random() / ((gdouble) ((1UL << 31) - 1.0)) - 0.5;
    b = (gdouble) random() / ((gdouble) ((1UL << 31) - 1.0)) - 0.5;

    return a + b;
}

/*
 * Round x (-1.0 .. 1.0) to out_qbits bits, with TPDF dither if enabled,
 * and store it left-aligned in the output container.  NaN gives 0.
 */
static void ffmpeg_float_to_out(FfState* s, gdouble x, guchar* out)
{
    gdouble full = (gdouble) (G_GUINT64_CONSTANT(1) << (s->out_qbits - 1));
    gdouble y    = x == x ? x * full : 0.0;
    gint64  v;

    if (s->dither)
    {
        y += ffmpeg_dither_noise();
    }

    y = floor(y + 0.5);

    if (y > full - 1.0)
    {
        y = full - 1.0;
    }

    if (y < -full)
    {
        y = -full;
    }

    v = (gint64) y * (G_GINT64_CONSTANT(1) << (s->out_bytes * 8 - s->out_qbits));

    switch (s->out_bytes)
    {
    case 1:
        *(gint8*) out = (gint8) v;
        break;
    case 2:
        *(gint16*) out = (gint16) v;
        break;
    default:
        *(gint32*) out = (gint32) v;
        break;
    }
}

/* Output format for the current source format */
static gboolean ffmpeg_set_format(FfState* s, const AVFrame* f)
{
    enum AVSampleFormat packed = av_get_packed_sample_fmt(f->format);
    int                 bits   = s->dec->bits_per_raw_sample;

    if (f->sample_rate <= 0 || f->ch_layout.nb_channels < 1 ||
        f->ch_layout.nb_channels > FFMPEG_MAX_CHANNELS)
    {
        return FALSE;
    }

    s->rate       = f->sample_rate;
    s->channels   = f->ch_layout.nb_channels;
    s->sample_fmt = f->format;
    s->float_src  = FALSE;

    switch (packed)
    {
    case AV_SAMPLE_FMT_U8:
        s->out_fmt   = FMT_S8;
        s->out_bytes = 1;
        s->out_qbits = 8;
        break;
    case AV_SAMPLE_FMT_S16:
        s->out_fmt   = FMT_S16_NE;
        s->out_bytes = 2;
        s->out_qbits = 16;
        break;
    case AV_SAMPLE_FMT_S32:
        /* 24-bit sources come left-aligned in S32 */
        s->out_fmt   = FMT_S32_NE;
        s->out_bytes = 4;
        s->out_qbits = bits > 16 && bits <= 32 ? bits : 32;
        break;
    case AV_SAMPLE_FMT_S64:
        s->out_fmt   = FMT_S32_NE;
        s->out_bytes = 4;
        s->out_qbits = 32;
        break;
    case AV_SAMPLE_FMT_FLT:
    case AV_SAMPLE_FMT_DBL:
        s->out_fmt   = FMT_S32_NE;
        s->out_bytes = 4;
        s->out_qbits = 24;
        s->float_src = TRUE;
        break;
    default:
        return FALSE;
    }

    return TRUE;
}

/* A source sample as -1.0 .. 1.0 */
static gdouble ffmpeg_sample_to_double(enum AVSampleFormat packed, const uint8_t* p)
{
    gdouble x;
    gint16  v16;
    gint32  v32;
    gint64  v64;
    float   vf;

    switch (packed)
    {
    case AV_SAMPLE_FMT_U8:
        return (*p - 128) / 128.0;
    case AV_SAMPLE_FMT_S16:
        memcpy(&v16, p, 2);
        return v16 / 32768.0;
    case AV_SAMPLE_FMT_S32:
        memcpy(&v32, p, 4);
        return v32 / 2147483648.0;
    case AV_SAMPLE_FMT_S64:
        memcpy(&v64, p, 8);
        return v64 / 9223372036854775808.0;
    case AV_SAMPLE_FMT_FLT:
        memcpy(&vf, p, 4);
        return vf;
    default:
        memcpy(&x, p, 8);
        return x;
    }
}

/* Append frame f from sample 'start' to the buffer, in out_fmt */
static void ffmpeg_convert(FfState* s, const AVFrame* f, int start)
{
    enum AVSampleFormat packed = av_get_packed_sample_fmt(f->format);
    int                 planar = av_sample_fmt_is_planar(f->format);
    int                 bps    = av_get_bytes_per_sample(f->format);
    int                 ch     = s->channels;
    gsize               bytes  = (gsize) (f->nb_samples - start) * ch * s->out_bytes;
    guchar*             out;
    gboolean            eq;
    int                 i, c;

    if (start >= f->nb_samples)
    {
        return;
    }

    if (s->buf_len + bytes > s->buf_size)
    {
        s->buf_size = s->buf_len + bytes;
        s->buf      = g_realloc(s->buf, s->buf_size);
    }

    out = s->buf + s->buf_len;

    /*
     * Integer sources are copied unchanged unless ReplayGain or the
     * equalizer change them; then, like float sources, they go through
     * floating point and are rounded (or dithered) to out_qbits.
     */
    eq        = ffmpeg_eq_active();
    s->dither = ffmpeg_cfg.dither && (s->scale != 1.0 || eq);

    if (!s->float_src && s->scale == 1.0 && !eq)
    {
        for (i = start; i < f->nb_samples; i++)
        {
            for (c = 0; c < ch; c++)
            {
                const uint8_t* p = planar ? f->extended_data[c] + (gsize) i * bps :
                                   f->extended_data[0] + ((gsize) i * ch + c) * bps;
                gint16         v16;
                gint32         v32;
                gint64         v64;

                switch (packed)
                {
                case AV_SAMPLE_FMT_U8:
                    *(gint8*) out = (gint8) (*p ^ 0x80);
                    break;
                case AV_SAMPLE_FMT_S16:
                    memcpy(&v16, p, 2);
                    *(gint16*) out = v16;
                    break;
                case AV_SAMPLE_FMT_S32:
                    memcpy(&v32, p, 4);
                    *(gint32*) out = v32;
                    break;
                default:
                    memcpy(&v64, p, 8);
                    *(gint32*) out = (gint32) (v64 >> 32);
                    break;
                }

                out += s->out_bytes;
            }
        }
    }
    else
    {
        gsize    n = (gsize) (f->nb_samples - start) * ch;
        gdouble* x;

        if (n > s->fbuf_size)
        {
            s->fbuf_size = n;
            s->fbuf      = g_renew(gdouble, s->fbuf, n);
        }

        x = s->fbuf;

        for (i = start; i < f->nb_samples; i++)
        {
            for (c = 0; c < ch; c++)
            {
                const uint8_t* p = planar ? f->extended_data[c] + (gsize) i * bps :
                                   f->extended_data[0] + ((gsize) i * ch + c) * bps;

                *x++ = ffmpeg_sample_to_double(packed, p) * s->scale;
            }
        }

        if (eq)
        {
            ffmpeg_eq_process(s->fbuf, f->nb_samples - start);
        }

        for (x = s->fbuf; n > 0; n--, x++)
        {
            ffmpeg_float_to_out(s, *x, out);
            out += s->out_bytes;
        }
    }

    s->buf_len += bytes;
}

/* Most audio dropped after a seek to reach the exact position */
#define FFMPEG_MAX_SKIP_SECONDS 10

/*
 * Convert the decoded frame.  A seek lands on a key frame (packet) at or
 * before the target: the samples before it are dropped, counted from the
 * first frame with a pts.  Frames without pts before that (Ogg pages
 * before the first granule position) are dropped too.  Timestamps that
 * would mean more than FFMPEG_MAX_SKIP_SECONDS are taken as broken.
 */
static void ffmpeg_convert_frame(FfState* s)
{
    AVFrame* f     = s->frame;
    gint64   limit = (gint64) FFMPEG_MAX_SKIP_SECONDS * s->rate;
    int      start = 0;

    if (s->skip_to != AV_NOPTS_VALUE)
    {
        gint64 pts = f->best_effort_timestamp;

        if (pts == AV_NOPTS_VALUE)
        {
            s->skip_nopts += f->nb_samples;

            if (s->skip_nopts <= limit)
            {
                return;
            }

            s->skip_left = 0;
        }
        else
        {
            s->skip_left = av_rescale_q(s->skip_to - pts, s->fmt->streams[s->stream]->time_base,
                                        (AVRational) {1, s->rate});

            if (s->skip_left < 0 || s->skip_left > limit)
            {
                s->skip_left = 0;
            }
        }

        s->skip_to = AV_NOPTS_VALUE;
    }

    if (s->skip_left > 0)
    {
        if (s->skip_left >= f->nb_samples)
        {
            s->skip_left -= f->nb_samples;
            return;
        }

        start        = (int) s->skip_left;
        s->skip_left = 0;
    }
    else if (s->new_link)
    {
        /*
         * Each link of an Ogg chain starts again at time 0; samples
         * before that are the link's priming samples (Vorbis overlap,
         * Opus pre-skip), which FFmpeg only drops at the start of the
         * file.  Without a pts nothing is known: stop looking.  A link
         * with another rate than the first still has the first link's
         * time base, so its pts can't be used either.
         */
        AVRational tb  = s->fmt->streams[s->stream]->time_base;
        gint64     pts = f->best_effort_timestamp;

        if (pts != AV_NOPTS_VALUE && pts < 0 && tb.num == 1 && tb.den == s->rate)
        {
            gint64 drop = -pts;

            if (drop >= f->nb_samples)
            {
                return;
            }

            start = (int) drop;
        }

        s->new_link = FALSE;
    }

    ffmpeg_convert(s, f, start);
}

/* ------------------------------------------------------------------ */
/* Decoding                                                           */

/*
 * Decode the next frame into s->frame.  TRUE if there is one, FALSE at
 * the end of the file or after an unrecoverable error.
 */
static gboolean ffmpeg_tags_changed(FfState* s);

static gboolean ffmpeg_decode_frame(FfState* s)
{
    int ret;

    for (;;)
    {
        ret = avcodec_receive_frame(s->dec, s->frame);

        if (ret == 0)
        {
            return TRUE;
        }

        if (ret != AVERROR(EAGAIN))
        {
            return FALSE;           /* AVERROR_EOF after draining, or an error */
        }

        if (s->draining)
        {
            return FALSE;
        }

        if ((ret = av_read_frame(s->fmt, s->pkt)) < 0)
        {
            /* End of the file: get the frames the decoder still holds */
            s->draining = TRUE;
            avcodec_send_packet(s->dec, NULL);
            continue;
        }

        if (s->pkt->stream_index == s->stream)
        {
            /*
             * A new Ogg link is a new encoder: start it with a fresh
             * decoder, as libvorbisfile and opusfile do, so the end of
             * the last song doesn't spill into it.
             */
            if (!s->link_flushed && ffmpeg_tags_changed(s))
            {
                avcodec_flush_buffers(s->dec);
                s->link_flushed = TRUE;
            }

            s->br_bits += (gint64) s->pkt->size * 8;
            ret         = avcodec_send_packet(s->dec, s->pkt);

            /* Damaged packets are skipped; only mention the first one */
            if (ret < 0 && ret != AVERROR(EAGAIN) && s->errors++ == 0)
            {
                g_message("FFmpeg: %s (further errors in this file are not shown)",
                          av_err2str(ret));
            }
        }

        av_packet_unref(s->pkt);
    }
}

static void ffmpeg_free_state(FfState* s)
{
    if (!s)
    {
        return;
    }

    avcodec_free_context(&s->dec);
    avformat_close_input(&s->fmt);     /* doesn't free a stream's pb */
    ffmpeg_stream_close(s->net);
    av_packet_free(&s->pkt);
    av_frame_free(&s->frame);
    g_free(s->filename);
    g_free(s->title);
    g_free(s->tag_title);
    g_free(s->icy);
    g_free(s->buf);
    g_free(s->fbuf);
    g_free(s);
}

static int ffmpeg_interrupt(void* opaque)
{
    FfState* s = opaque;

    return !g_atomic_int_get(&s->going);
}

/*
 * Title of a stream: the ICY stream title, else the tags (Ogg streams),
 * else the station name, else from the URL.
 */
static gchar* ffmpeg_stream_title(FfState* s)
{
    if (s->icy && *s->icy)
    {
        return g_strdup(s->icy);
    }

    if (s->tag_title)
    {
        return g_strdup(s->tag_title);
    }

    if (ffmpeg_stream_name(s->net))
    {
        return g_strdup(ffmpeg_stream_name(s->net));
    }

    return ffmpeg_make_title(s->filename, NULL, -1);
}

/*
 * Get Title and flags from the tags
 */
static void ffmpeg_read_tags(FfState* s)
{
    AVStream* st = s->fmt->streams[s->stream];
    gchar*    tag;

    s->scale = ffmpeg_replaygain_scale(s->fmt, s->stream);
    g_free(s->title);
    g_free(s->tag_title);
    s->tag_title = NULL;

    if (s->net)
    {
        if ((tag = ffmpeg_tag_get(s->fmt, s->stream, "title")) != NULL)
        {
            g_free(tag);
            s->tag_title = ffmpeg_make_title(s->filename, s->fmt, s->stream);
        }

        s->title = ffmpeg_stream_title(s);
    }
    else
    {
        s->title = ffmpeg_make_title(s->filename, s->fmt, s->stream);
    }

    av_dict_free(&st->metadata);
    st->event_flags     &= ~AVSTREAM_EVENT_FLAG_METADATA_UPDATED;
    s->fmt->event_flags &= ~AVFMT_EVENT_FLAG_METADATA_UPDATED;
}

/* TRUE if the demuxer has new tags) */
static gboolean ffmpeg_tags_changed(FfState* s)
{
    return (s->fmt->streams[s->stream]->event_flags & AVSTREAM_EVENT_FLAG_METADATA_UPDATED) ||
           (s->fmt->event_flags & AVFMT_EVENT_FLAG_METADATA_UPDATED);
}

/* Open a stream: FFmpeg reads through its ring buffer */
static AVFormatContext* ffmpeg_open_stream(FfState* s)
{
    AVFormatContext* fmt;

    if ((s->net = ffmpeg_stream_open(s->filename, &s->going)) == NULL ||
        (fmt = avformat_alloc_context()) == NULL)
    {
        return NULL;
    }

    fmt->pb                          = ffmpeg_stream_pb(s->net);
    fmt->flags                      |= AVFMT_FLAG_CUSTOM_IO;
    fmt->interrupt_callback.callback = ffmpeg_interrupt;
    fmt->interrupt_callback.opaque   = s;

    /* The URL is only a hint for the format; nothing else is opened */
    if (avformat_open_input(&fmt, s->filename, NULL, NULL) < 0)
    {
        return NULL;
    }

    return fmt;
}

static const AVCodec* ffmpeg_float_decoder(const AVCodec* codec)
{
    const AVCodec* f = NULL;

    switch (codec->id)
    {
    case AV_CODEC_ID_MP1:
        f = avcodec_find_decoder_by_name("mp1float");
        break;
    case AV_CODEC_ID_MP2:
        f = avcodec_find_decoder_by_name("mp2float");
        break;
    case AV_CODEC_ID_MP3:
        f = avcodec_find_decoder_by_name("mp3float");
        break;
    default:
        break;
    }

    return f ? f : codec;
}

/* Open the file or stream and decode the first frame; FALSE on failure */
static gboolean ffmpeg_open(FfState* s)
{
    const AVCodec* codec;
    AVStream*      st;
    int            i;

    s->fmt = s->net || ffmpeg_is_stream(s->filename) ? ffmpeg_open_stream(s) :
             ffmpeg_open_input(s->filename);

    if (s->fmt == NULL ||
        avformat_find_stream_info(s->fmt, NULL) < 0 ||
        (s->stream = av_find_best_stream(s->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &codec, 0)) < 0 ||
        (s->dec = avcodec_alloc_context3(codec = ffmpeg_float_decoder(codec))) == NULL ||
        (s->pkt = av_packet_alloc()) == NULL ||
        (s->frame = av_frame_alloc()) == NULL)
    {
        return FALSE;
    }

    st = s->fmt->streams[s->stream];

    /* Only the audio stream is read */
    for (i = 0; i < (int) s->fmt->nb_streams; i++)
    {
        if (i != s->stream)
        {
            s->fmt->streams[i]->discard = AVDISCARD_ALL;
        }
    }

    if (avcodec_parameters_to_context(s->dec, st->codecpar) < 0)
    {
        return FALSE;
    }

    s->dec->pkt_timebase = st->time_base;

    if (avcodec_open2(s->dec, codec, NULL) < 0)
    {
        return FALSE;
    }

    s->bitrate = (gint) CLAMP(s->fmt->bit_rate > 0 ? s->fmt->bit_rate : st->codecpar->bit_rate,
                              0, G_MAXINT);

    if (s->net)
    {
        /* Streams can't seek: no length */
        ffmpeg_stream_set_format(s->net, s->fmt, s->stream);
        s->icy    = ffmpeg_stream_take_title(s->net);
        s->length = -1;
    }
    else
    {
        s->length = ffmpeg_length(s->fmt, s->stream);
    }

    ffmpeg_read_tags(s);

    /* The output format comes from the first frame */
    if (!ffmpeg_decode_frame(s) || !ffmpeg_set_format(s, s->frame))
    {
        return FALSE;
    }

    /*
     * Time 0 is the first sample: frame timestamps can start later than
     * the stream's start time (decoder delay in WMA) or earlier (pre-skip).
     */
    s->first_pts = s->frame->best_effort_timestamp;

    if (s->first_pts == AV_NOPTS_VALUE)
    {
        s->first_pts = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
    }

    /*
     * Live bitrate: the packets read so far are headers or were read
     * ahead; start with the next packet and the frame after this one.
     */
    s->have_frame = TRUE;
    s->br_bits    = 0;
    s->br_samples = -s->frame->nb_samples;
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Playback                                                           */

/*
 * Live bitrate: packet bits over each second of decoded audio;
 * update it changes by at least 1 kbit/s.
 */
static void ffmpeg_update_bitrate(FfState* s, int samples)
{
    gint64 br;

    s->br_samples += samples;

    if (s->br_samples < s->rate)
    {
        return;
    }

    br            = s->br_bits * s->rate / s->br_samples;
    s->br_bits    = 0;
    s->br_samples = 0;

    if (br > 0 && (br + 500) / 1000 != ((gint64) s->bitrate + 500) / 1000)
    {
        s->bitrate = (gint) MIN(br, G_MAXINT);
        ffmpeg_ip.set_info(s->title, s->length, s->bitrate, s->rate, s->channels);
    }
}

/* Seek in the audio file */
static void ffmpeg_do_seek(FfState* s)
{
    AVStream* st = s->fmt->streams[s->stream];
    gint      to = g_atomic_int_get(&s->seek_to);
    gint64    ts = s->first_pts + av_rescale_q((gint64) to * AV_TIME_BASE,
                                               AV_TIME_BASE_Q, st->time_base);

    /* Streams have no length, so XMMS doesn't seek in them */
    if (s->net)
    {
        g_atomic_int_set(&s->seek_to, -1);
        return;
    }

    /* To the key frame at or before the target; the rest is decoded and dropped */
    if (avformat_seek_file(s->fmt, s->stream, INT64_MIN, ts, ts, 0) >= 0 ||
        av_seek_frame(s->fmt, s->stream, ts, AVSEEK_FLAG_BACKWARD) >= 0)
    {
        avcodec_flush_buffers(s->dec);
        ffmpeg_eq_reset();
        s->br_bits    = 0;
        s->br_samples = 0;
        s->draining   = FALSE;
        s->have_frame = FALSE;
        s->skip_to    = ts;
        s->skip_left  = 0;
        s->skip_nopts = 0;
        s->new_link   = FALSE;
    }

    ffmpeg_ip.output->flush(to * 1000);
    g_atomic_int_set(&s->eof, FALSE);
    g_atomic_int_set(&s->seek_to, -1);
}

/* The format changed in the stream: play what is buffered, then reopen */
static gboolean ffmpeg_reopen_output(FfState* s)
{
    int time;

    ffmpeg_ip.output->buffer_free();
    ffmpeg_ip.output->buffer_free();

    while (ffmpeg_ip.output->buffer_playing() && g_atomic_int_get(&s->going) &&
           g_atomic_int_get(&s->seek_to) == -1)
    {
        xmms_usleep(20000);
    }

    if (!g_atomic_int_get(&s->going) || g_atomic_int_get(&s->seek_to) != -1)
    {
        return TRUE;                /* the frame is dropped by the seek */
    }

    time = ffmpeg_ip.output->output_time();
    ffmpeg_ip.output->close_audio();

    if (!ffmpeg_set_format(s, s->frame) ||
        ffmpeg_ip.output->open_audio(s->out_fmt, s->rate, s->channels) == 0)
    {
        audio_error = TRUE;
        return FALSE;
    }

    ffmpeg_ip.output->flush(time);
    ffmpeg_eq_setup(s->rate, s->channels);
    s->br_bits    = 0;                        /* as after opening */
    s->br_samples = -s->frame->nb_samples;
    ffmpeg_ip.set_info(s->title, s->length, s->bitrate, s->rate, s->channels);
    return TRUE;
}

static void* ffmpeg_play_loop(void* arg)
{
    FfState* s        = arg;
    gsize    pos      = 0;     /* bytes of s->buf already written */
    gboolean signaled = FALSE; /* told the output that no more data comes */

    while (g_atomic_int_get(&s->going))
    {
        if (g_atomic_int_get(&s->seek_to) != -1)
        {
            s->buf_len = 0;
            pos        = 0;
            signaled   = FALSE;
            ffmpeg_do_seek(s);
            continue;
        }

        if (pos < s->buf_len)
        {
            /*
             * Whole frames only: 2048 is not a multiple of the frame
             * size for 3, 5, 6 or 7 channels, and output plugins may
             * drop an incomplete frame (ALSA does), which would shift
             * the channels.
             */
            gsize frame = (gsize) s->channels * s->out_bytes;
            gsize chunk = MIN(s->buf_len - pos, FFMPEG_CHUNK_SIZE / frame * frame);

            if (ffmpeg_ip.output->buffer_free() < (int) chunk)
            {
                xmms_usleep(10000);
                continue;
            }

            ffmpeg_ip.add_vis_pcm(ffmpeg_ip.output->written_time(), s->out_fmt,
                                  s->channels, chunk, s->buf + pos);
            ffmpeg_ip.output->write_audio(s->buf + pos, chunk);
            pos += chunk;
            continue;
        }

        pos        = 0;
        s->buf_len = 0;

        if (g_atomic_int_get(&s->eof))
        {
            /*
             * Everything has been written.  Calling buffer_free()
             * twice tells the output plugin that no more data is
             * coming.
             */
            if (!signaled)
            {
                ffmpeg_ip.output->buffer_free();
                ffmpeg_ip.output->buffer_free();
                signaled = TRUE;
            }

            xmms_usleep(10000);
            continue;
        }

        if (!s->have_frame)
        {
            if (!ffmpeg_decode_frame(s))
            {
                g_atomic_int_set(&s->eof, TRUE);
                continue;
            }

            s->have_frame = TRUE;
        }

        if (s->frame->sample_rate != s->rate || s->frame->format != s->sample_fmt ||
            s->frame->ch_layout.nb_channels != s->channels)
        {
            /* Buffered data was written above; now the output can change */
            if (!ffmpeg_reopen_output(s))
            {
                g_atomic_int_set(&s->eof, TRUE);
                break;
            }

            if (g_atomic_int_get(&s->seek_to) != -1 || !g_atomic_int_get(&s->going))
            {
                continue;
            }
        }

        if (ffmpeg_tags_changed(s))
        {
            s->new_link     = TRUE;
            s->link_flushed = FALSE;
            s->br_bits      = 0;                  /* not the link's headers */
            s->br_samples   = -s->frame->nb_samples;
            ffmpeg_read_tags(s);
            ffmpeg_ip.set_info(s->title, s->length, s->bitrate, s->rate, s->channels);
        }

        ffmpeg_convert_frame(s);
        s->have_frame = FALSE;

        /* A new ICY stream title */
        if (s->net)
        {
            gchar* icy = ffmpeg_stream_take_title(s->net);

            if (icy)
            {
                g_free(s->icy);
                g_free(s->title);
                s->icy   = icy;
                s->title = ffmpeg_stream_title(s);
                ffmpeg_ip.set_info(s->title, s->length, s->bitrate, s->rate, s->channels);
            }
        }

        ffmpeg_update_bitrate(s, s->frame->nb_samples);
    }

    return NULL;
}

static void* ffmpeg_play_start(FfState* s)
{
    if (!ffmpeg_open(s))
    {
        /* Streams report why themselves */
        if (g_atomic_int_get(&s->going) && !ffmpeg_is_stream(s->filename))
        {
            g_warning("FFmpeg: unable to open \"%s\"", s->filename);
        }

        g_atomic_int_set(&s->eof, TRUE);
        return NULL;
    }

    if (!g_atomic_int_get(&s->going))
    {
        return NULL;
    }

    if (ffmpeg_ip.output->open_audio(s->out_fmt, s->rate, s->channels) == 0)
    {
        audio_error = TRUE;
        g_atomic_int_set(&s->eof, TRUE);
        return NULL;
    }

    g_atomic_int_set(&s->output_open, TRUE);
    ffmpeg_eq_setup(s->rate, s->channels);

    if (g_atomic_int_get(&s->paused))
    {
        ffmpeg_ip.output->pause(1);
    }

    if (s->net)
    {
        ffmpeg_stream_output_open(s->net, TRUE);
    }

    ffmpeg_ip.set_info(s->title, s->length, s->bitrate, s->rate, s->channels);
    return ffmpeg_play_loop(s);
}

static void* ffmpeg_play_thread(void* arg)
{
    FfState* s = arg;

    ffmpeg_play_start(s);
    g_atomic_int_set(&s->finished, TRUE);
    return NULL;
}

static void ffmpeg_play_file(char* filename)
{
    FfState* s = g_new0(FfState, 1);

    audio_error = FALSE;
    srandom(time(NULL));

    s->filename = g_strdup(filename);
    g_atomic_int_set(&s->seek_to, -1);
    s->skip_to  = AV_NOPTS_VALUE;
    s->length   = -1;
    g_atomic_int_set(&s->going, TRUE);

    if (pthread_create(&decode_thread, NULL, ffmpeg_play_thread, s) != 0)
    {
        ffmpeg_free_state(s);
        return;
    }

    state = s;
}

static void ffmpeg_stop(void)
{
    if (state)
    {
        g_atomic_int_set(&state->going, FALSE);
        pthread_join(decode_thread, NULL);

        if (g_atomic_int_get(&state->output_open))
        {
            ffmpeg_ip.output->close_audio();
        }

        ffmpeg_free_state(state);
        state = NULL;
    }
}

static void ffmpeg_pause(short p)
{
    if (state)
    {
        g_atomic_int_set(&state->paused, p);

        if (g_atomic_int_get(&state->output_open))
        {
            ffmpeg_ip.output->pause(p);
        }
    }
}

static void ffmpeg_seek(int time)
{
    if (!state || !g_atomic_int_get(&state->going))
    {
        return;
    }

    g_atomic_int_set(&state->seek_to, time);

    while (g_atomic_int_get(&state->going) && g_atomic_int_get(&state->seek_to) != -1 &&
           !g_atomic_int_get(&state->finished))
    {
        xmms_usleep(10000);
    }
}

static int ffmpeg_get_time(void)
{
    if (audio_error)
    {
        return -2;
    }

    if (!state)
    {
        return -1;
    }

    if (!g_atomic_int_get(&state->going))
    {
        return -1;
    }

    /* Still connecting or opening */
    if (!g_atomic_int_get(&state->output_open))
    {
        return g_atomic_int_get(&state->eof) ? -1 : 0;
    }

    if (g_atomic_int_get(&state->eof) && !ffmpeg_ip.output->buffer_playing())
    {
        return -1;
    }

    return ffmpeg_ip.output->output_time();
}

static void ffmpeg_get_song_info(char* filename, char** title, int* length)
{
    AVFormatContext* fmt;
    int              stream = -1;

    *length = -1;

    if ((fmt = ffmpeg_open_input(filename)) != NULL)
    {
        /* Streams are only probed if the container doesn't give the length */
        stream  = ffmpeg_audio_stream(fmt, TRUE);
        *length = ffmpeg_length(fmt, stream);
    }

    *title = ffmpeg_make_title(filename, fmt, stream);

    if (fmt)
    {
        avformat_close_input(&fmt);
    }
}

/* ------------------------------------------------------------------ */
/* File info box (read-only)                                          */

static GtkWidget* ffmpeg_info_entry(GtkWidget* table, const gchar* name,
                                    guint left, guint right, guint top, gint width)
{
    GtkWidget* label, * entry;

    label = gtk_label_new(name);
    gtk_misc_set_alignment(GTK_MISC(label), 1, 0.5);
    gtk_table_attach(GTK_TABLE(table), label, left - 1, left, top, top + 1,
                     GTK_FILL, GTK_FILL, 5, 5);

    entry = gtk_entry_new();
    gtk_editable_set_editable(GTK_EDITABLE(entry), FALSE);

    if (width > 0)
    {
        gtk_widget_set_size_request(entry, width, -1);
    }

    gtk_table_attach(GTK_TABLE(table), entry, left, right, top, top + 1,
                     GTK_FILL | GTK_EXPAND | GTK_SHRINK,
                     GTK_FILL | GTK_EXPAND | GTK_SHRINK, 0, 5);
    return entry;
}

static GtkWidget* ffmpeg_info_label(GtkWidget* box)
{
    GtkWidget* label = gtk_label_new("");

    gtk_misc_set_alignment(GTK_MISC(label), 0, 0);
    gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
    return label;
}

static void ffmpeg_set_entry(GtkWidget* entry, const AVFormatContext* fmt, int stream,
                             const char* name, const char* fallback)
{
    gchar* text = fmt ? ffmpeg_tag_get2(fmt, stream, name, fallback) : NULL;

    gtk_entry_set_text(GTK_ENTRY(entry), text ? text : "");
    g_free(text);
}

/* Set and show the label, or hide it if text is NULL */
static void ffmpeg_set_label(GtkWidget* label, gchar* text)
{
    gtk_label_set_text(GTK_LABEL(label), text ? text : "");
    gtk_widget_set_visible(label, text != NULL);
    g_free(text);
}

/* Frames read for the MPEG audio details: enough to tell VBR from CBR */
#define FFMPEG_MPEG_FRAMES 200

/*
 * MPEG audio details from the frame headers: version, layer, mode and
 * the flags.  *vbr is set if the bitrate
 * changes within the first frames.  NULL if no frame header is found.
 */
static gchar* ffmpeg_mpeg_info(AVFormatContext* fmt, int stream, gboolean* vbr)
{
    static const char* const version[] = {"2.5", NULL, "2", "1"};
    static const char* const mode[]    =
    {
        N_("Stereo"), N_("Joint stereo"), N_("Dual channel"), N_("Single channel")
    };
    static const char* const emphasis[] =
    {
        N_("None"), N_("50/15 ms"), N_("Reserved"), N_("CCITT J.17")
    };
    AVPacket*                pkt = av_packet_alloc();
    guint32                  first = 0, h;
    int                      frames = 0, bitrate = -1;

    *vbr = FALSE;

    while (pkt && frames < FFMPEG_MPEG_FRAMES && av_read_frame(fmt, pkt) >= 0)
    {
        if (pkt->stream_index == stream && pkt->size >= 4)
        {
            h = (guint32) pkt->data[0] << 24 | pkt->data[1] << 16 |
                pkt->data[2] << 8 | pkt->data[3];

            /* Sync, a valid version and layer, a bitrate other than "free" */
            if ((h & 0xffe00000) == 0xffe00000 && (h >> 19 & 3) != 1 &&
                (h >> 17 & 3) != 0 && (h >> 12 & 15) != 0 && (h >> 12 & 15) != 15)
            {
                if (frames++ == 0)
                {
                    first = h;
                }
                else if ((int) (h >> 12 & 15) != bitrate)
                {
                    *vbr = TRUE;
                }

                bitrate = h >> 12 & 15;
            }
        }

        av_packet_unref(pkt);
    }

    av_packet_free(&pkt);

    if (frames == 0)
    {
        return NULL;
    }

    return g_strdup_printf(_("MPEG-%s Layer %d, %s\nError protection: %s\n"
                             "Copyright: %s\nOriginal: %s\nEmphasis: %s"),
                           version[first >> 19 & 3], 4 - (int) (first >> 17 & 3),
                           _(mode[first >> 6 & 3]),
                           first >> 16 & 1 ? _("No") : _("Yes"),
                           first >> 3 & 1 ? _("Yes") : _("No"),
                           first >> 2 & 1 ? _("Yes") : _("No"),
                           _(emphasis[first & 3]));
}

/* Track and album gain and peak for the file info box */
static gchar* ffmpeg_replaygain_info(const AVFormatContext* fmt, int stream)
{
    GString* str = g_string_new(NULL);
    gdouble  gain, peak;
    int      album;

    for (album = 0; album <= 1; album++)
    {
        if (ffmpeg_replaygain_get(fmt, stream, album, &gain, &peak))
        {
            g_string_append_printf(str, "%s%s: %+.2f dB", str->len ? "\n" : "",
                                   album ? _("Album gain") : _("Track gain"), gain);

            if (peak > 0.0)
            {
                g_string_append_printf(str, _(", peak %.4f"), peak);
            }
        }
    }

    if (str->len == 0)
    {
        g_string_free(str, TRUE);
        return NULL;
    }

    g_string_prepend(str, _("ReplayGain:\n"));
    return g_string_free(str, FALSE);
}

static void ffmpeg_file_info_box(char* filename)
{
    AVFormatContext* fmt;
    int              stream = -1;
    gchar*           title;

    if (!window)
    {
        GtkWidget* vbox, * hbox, * left_vbox, * table;
        GtkWidget* tag_frame, * info_frame, * info_box;
        GtkWidget* label, * filename_hbox;
        GtkWidget* bbox, * OK;

        window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
        g_signal_connect(G_OBJECT(window), "destroy",
                         G_CALLBACK(gtk_widget_destroyed), &window);
        gtk_container_set_border_width(GTK_CONTAINER(window), 10);

        vbox = gtk_vbox_new(FALSE, 10);
        gtk_container_add(GTK_CONTAINER(window), vbox);

        filename_hbox = gtk_hbox_new(FALSE, 5);
        gtk_box_pack_start(GTK_BOX(vbox), filename_hbox, FALSE, TRUE, 0);

        label = gtk_label_new(_("Filename:"));
        gtk_box_pack_start(GTK_BOX(filename_hbox), label, FALSE, TRUE, 0);

        filename_entry = gtk_entry_new();
        gtk_editable_set_editable(GTK_EDITABLE(filename_entry), FALSE);
        gtk_box_pack_start(GTK_BOX(filename_hbox), filename_entry, TRUE, TRUE, 0);

        hbox = gtk_hbox_new(FALSE, 10);
        gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, TRUE, 0);

        left_vbox = gtk_vbox_new(FALSE, 10);
        gtk_box_pack_start(GTK_BOX(hbox), left_vbox, FALSE, FALSE, 0);

        tag_frame = gtk_frame_new(_("Tags:"));
        gtk_box_pack_start(GTK_BOX(left_vbox), tag_frame, FALSE, FALSE, 0);

        table = gtk_table_new(6, 4, FALSE);
        gtk_container_set_border_width(GTK_CONTAINER(table), 5);
        gtk_container_add(GTK_CONTAINER(tag_frame), table);

        title_entry    = ffmpeg_info_entry(table, _("Title:"), 1, 4, 0, -1);
        artist_entry   = ffmpeg_info_entry(table, _("Artist:"), 1, 4, 1, -1);
        album_entry    = ffmpeg_info_entry(table, _("Album:"), 1, 4, 2, -1);
        comment_entry  = ffmpeg_info_entry(table, _("Comment:"), 1, 4, 3, -1);
        year_entry     = ffmpeg_info_entry(table, _("Year:"), 1, 2, 4, 40);
        tracknum_entry = ffmpeg_info_entry(table, _("Track number:"), 3, 4, 4, 40);
        genre_entry    = ffmpeg_info_entry(table, _("Genre:"), 1, 2, 5, 40);

        bbox           = gtk_hbutton_box_new();
        gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
        gtk_box_set_spacing(GTK_BOX(bbox), 5);
        gtk_box_pack_start(GTK_BOX(left_vbox), bbox, FALSE, FALSE, 0);

        OK = gtk_button_new_with_label(_("OK"));
        g_signal_connect_swapped(G_OBJECT(OK), "clicked",
                                 G_CALLBACK(gtk_widget_destroy), G_OBJECT(window));
        gtk_widget_set_can_default(OK, TRUE);
        gtk_box_pack_start(GTK_BOX(bbox), OK, TRUE, TRUE, 0);

        info_frame = gtk_frame_new(_("Stream Info:"));
        gtk_box_pack_start(GTK_BOX(hbox), info_frame, FALSE, FALSE, 0);

        info_box = gtk_vbox_new(FALSE, 0);
        gtk_container_add(GTK_CONTAINER(info_frame), info_box);
        gtk_container_set_border_width(GTK_CONTAINER(info_box), 10);

        info_format     = ffmpeg_info_label(info_box);
        info_codec      = ffmpeg_info_label(info_box);
        info_channels   = ffmpeg_info_label(info_box);
        info_bits       = ffmpeg_info_label(info_box);
        info_samplerate = ffmpeg_info_label(info_box);
        info_bitrate    = ffmpeg_info_label(info_box);
        info_length     = ffmpeg_info_label(info_box);
        info_filesize   = ffmpeg_info_label(info_box);
        info_mpeg       = ffmpeg_info_label(info_box);
        info_replaygain = ffmpeg_info_label(info_box);
        info_encoder    = ffmpeg_info_label(info_box);
        gtk_label_set_line_wrap(GTK_LABEL(info_encoder), TRUE);
        gtk_widget_set_margin_top(info_mpeg, 8);
        gtk_widget_set_margin_top(info_replaygain, 8);
        gtk_widget_set_margin_top(info_encoder, 8);
        gtk_widget_set_size_request(info_format, 200, -1);
        gtk_label_set_line_wrap(GTK_LABEL(info_format), TRUE);
        gtk_label_set_line_wrap(GTK_LABEL(info_codec), TRUE);

        gtk_widget_show_all(window);
    }

    title = g_strdup_printf(_("File Info - %s"), g_basename(filename));
    gtk_window_set_title(GTK_WINDOW(window), title);
    g_free(title);

    gtk_entry_set_text(GTK_ENTRY(filename_entry), filename);
    gtk_editable_set_position(GTK_EDITABLE(filename_entry), -1);

    if ((fmt = ffmpeg_open_input(filename)) != NULL)
    {
        stream = ffmpeg_audio_stream(fmt, TRUE);
    }

    ffmpeg_set_entry(title_entry, fmt, stream, "title", NULL);
    ffmpeg_set_entry(artist_entry, fmt, stream, "artist", "album_artist");
    ffmpeg_set_entry(album_entry, fmt, stream, "album", NULL);
    ffmpeg_set_entry(comment_entry, fmt, stream, "comment", "description");
    ffmpeg_set_entry(year_entry, fmt, stream, "date", "year");
    ffmpeg_set_entry(tracknum_entry, fmt, stream, "track", "tracknumber");
    ffmpeg_set_entry(genre_entry, fmt, stream, "genre", NULL);

    if (fmt && stream >= 0)
    {
        const AVCodecParameters* par  = fmt->streams[stream]->codecpar;
        const AVCodecDescriptor* desc = avcodec_descriptor_get(par->codec_id);
        int                      bits = par->bits_per_raw_sample;
        gint                     ms   = ffmpeg_length(fmt, stream);
        gint64                   rate = fmt->bit_rate > 0 ? fmt->bit_rate : par->bit_rate;
        gchar*                   mpeg = NULL;
        gchar*                   enc;
        gboolean                 vbr  = FALSE;
        GStatBuf                 st;

        ffmpeg_set_label(info_format, g_strdup_printf(_("Format: %s"),
                                                      fmt->iformat->long_name ? fmt->iformat->long_name : fmt->iformat->name));
        ffmpeg_set_label(info_codec, g_strdup_printf(_("Codec: %s"),
                                                     desc ? (desc->long_name ? desc->long_name : desc->name) : "?"));
        ffmpeg_set_label(info_channels, g_strdup_printf(_("Channels: %d"),
                                                        par->ch_layout.nb_channels));
        ffmpeg_set_label(info_bits, bits > 0 ? g_strdup_printf(_("Bits per sample: %d"), bits) :
                         g_strdup(_("Bits per sample: lossy")));
        ffmpeg_set_label(info_samplerate, g_strdup_printf(_("Samplerate: %d Hz"),
                                                          par->sample_rate));
        ffmpeg_set_label(info_length, ms >= 0 ?
                         g_strdup_printf(_("Length: %d:%02d"), ms / 60000, ms / 1000 % 60) :
                         NULL);
        ffmpeg_set_label(info_filesize, g_stat(filename, &st) == 0 ?
                         g_strdup_printf(_("File size: %" G_GINT64_FORMAT " B"),
                                         (gint64) st.st_size) : NULL);
        ffmpeg_set_label(info_replaygain, ffmpeg_replaygain_info(fmt, stream));
        enc = ffmpeg_tag_get2(fmt, stream, "encoder", "encoded_by");
        ffmpeg_set_label(info_encoder, enc ? g_strdup_printf(_("Encoder: %s"), enc) : NULL);
        g_free(enc);

        /* Reads frames: after everything that needs the tags */
        if (par->codec_id == AV_CODEC_ID_MP1 || par->codec_id == AV_CODEC_ID_MP2 ||
            par->codec_id == AV_CODEC_ID_MP3)
        {
            mpeg = ffmpeg_mpeg_info(fmt, stream, &vbr);
        }

        ffmpeg_set_label(info_mpeg, mpeg);

        if (rate <= 0)
        {
            ffmpeg_set_label(info_bitrate, NULL);
        }
        else if (vbr)
        {
            ffmpeg_set_label(info_bitrate,
                             g_strdup_printf(_("Bitrate: variable, average %" G_GINT64_FORMAT
                                               " kbit/s"), (gint64) ((rate + 500) / 1000)));
        }
        else if (par->codec_id == AV_CODEC_ID_VORBIS && par->bit_rate > 0 &&
                 fmt->bit_rate > 0)
        {
            ffmpeg_set_label(info_bitrate,
                             g_strdup_printf(_("Bitrate: %" G_GINT64_FORMAT " kbit/s "
                                               "(nominal %" G_GINT64_FORMAT ")"),
                                             (gint64) ((fmt->bit_rate + 500) / 1000),
                                             (gint64) ((par->bit_rate + 500) / 1000)));
        }
        else
        {
            ffmpeg_set_label(info_bitrate,
                             g_strdup_printf(_("Bitrate: %" G_GINT64_FORMAT " kbit/s"),
                                             (gint64) ((rate + 500) / 1000)));
        }
    }
    else
    {
        ffmpeg_set_label(info_format, NULL);
        ffmpeg_set_label(info_codec, NULL);
        ffmpeg_set_label(info_channels, NULL);
        ffmpeg_set_label(info_bits, NULL);
        ffmpeg_set_label(info_samplerate, NULL);
        ffmpeg_set_label(info_bitrate, NULL);
        ffmpeg_set_label(info_length, NULL);
        ffmpeg_set_label(info_filesize, NULL);
        ffmpeg_set_label(info_mpeg, NULL);
        ffmpeg_set_label(info_replaygain, NULL);
        ffmpeg_set_label(info_encoder, NULL);
    }

    if (fmt)
    {
        avformat_close_input(&fmt);
    }
}
