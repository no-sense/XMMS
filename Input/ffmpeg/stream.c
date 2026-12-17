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
 * HTTP and HTTPS streams.  FFmpeg does the network part (TLS, redirects,
 * proxy, ICY metadata); a reader thread fills a ring buffer of the
 * configured size, saves the stream if asked and picks up the ICY
 * stream titles.  libavformat reads from the ring buffer, which is
 * pre-buffered at the start and after an underrun.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>

#include "ffmpeg.h"

#include <libavformat/avformat.h>
#include <libavutil/opt.h>

/* Bytes read from the network at a time */
#define STREAM_READ_SIZE  4096
/* Buffer libavformat reads through; small, so titles change in time */
#define STREAM_AVIO_SIZE  4096
/* Network timeout */
#define STREAM_TIMEOUT_US "15000000"

struct FfStream
{
    gboolean*       going;               /* FALSE: stop (owned by the player, atomic) */
    gboolean        stop;                /* closing (atomic) */

    AVIOContext*    in;                  /* FFmpeg's HTTP(S) connection */
    AVIOContext*    pb;                  /* what libavformat reads */
    pthread_t       thread;
    gboolean        thread_started;

    pthread_mutex_t lock;
    pthread_cond_t  cond;
    guchar*         ring;
    gsize           size;
    guint64         wr, rd;              /* bytes written / read in total */
    gboolean        eof;                 /* connection ended */
    gsize           prebuffer;           /* bytes wanted before playing */

    gboolean        output_open;         /* the player's output is open */

    gchar*          name;                /* icy-name, NULL if none */
    gchar*          icy_raw;             /* last metadata packet */
    gchar*          title;               /* last StreamTitle queued, NULL if none */
    GQueue          titles;              /* StreamTitle changes not played yet */

    FILE*           save;                /* stream copy, NULL if not saving */
    gchar*          save_name;           /* its name while the format is unknown */
    gchar*          save_base;           /* path and name without extension */
};

/* A title change at a position in the stream */
typedef struct
{
    guint64 pos;
    gchar*  title;
}
StreamTitle;

/* ------------------------------------------------------------------ */
/* Helpers                                                            */

static gboolean stream_running(const FfStream* s)
{
    return g_atomic_int_get(s->going) && !g_atomic_int_get(&s->stop);
}

/* Text from the server: UTF-8, or Latin-1 converted to UTF-8 */
static gchar* stream_text(const gchar* text, gssize len)
{
    if (len < 0)
    {
        len = strlen(text);
    }

    if (g_utf8_validate(text, len, NULL))
    {
        return g_strndup(text, len);
    }

    return g_convert(text, len, "UTF-8", "ISO-8859-1", NULL, NULL, NULL);
}

/* Value of header 'name' in the ICY headers ("icy-name: x\r\n...") */
static gchar* stream_icy_header(const gchar* headers, const gchar* name)
{
    gchar** lines;
    gchar*  value = NULL;
    gsize   len   = strlen(name);
    int     i;

    if (!headers)
    {
        return NULL;
    }

    lines = g_strsplit(headers, "\n", 0);

    for (i = 0; lines[i] && !value; i++)
    {
        if (!g_ascii_strncasecmp(lines[i], name, len) && lines[i][len] == ':')
        {
            gchar* v = g_strstrip(lines[i] + len + 1);

            if (*v)
            {
                value = stream_text(v, -1);
            }
        }
    }

    g_strfreev(lines);
    return value;
}

/* StreamTitle from an ICY metadata packet ("StreamTitle='x';StreamUrl='';") */
static gchar* stream_icy_title(const gchar* packet)
{
    const gchar* start = strstr(packet, "StreamTitle='");
    const gchar* end;

    if (!start)
    {
        return NULL;
    }

    start += 13;

    /* The title may contain quotes; it ends at "';" or at the end */
    if ((end = strstr(start, "';")) == NULL)
    {
        end = start + strlen(start);

        if (end > start && end[-1] == '\'')
        {
            end--;
        }
    }

    return end > start ? stream_text(start, end - start) : NULL;
}

/* "http://user:pass@host:port/" for FFmpeg's http_proxy option */
static gchar* stream_proxy_url(void)
{
    gchar* user, * pass, * url;

    if (!ffmpeg_cfg.use_proxy || !ffmpeg_cfg.proxy_host || !*ffmpeg_cfg.proxy_host)
    {
        return NULL;
    }

    if (ffmpeg_cfg.proxy_use_auth && ffmpeg_cfg.proxy_user && *ffmpeg_cfg.proxy_user)
    {
        user = g_uri_escape_string(ffmpeg_cfg.proxy_user, NULL, FALSE);
        pass = g_uri_escape_string(ffmpeg_cfg.proxy_pass ? ffmpeg_cfg.proxy_pass : "", NULL, FALSE);
        url  = g_strdup_printf("http://%s:%s@%s:%d/", user, pass,
                               ffmpeg_cfg.proxy_host, ffmpeg_cfg.proxy_port);
        g_free(user);
        g_free(pass);
    }
    else
    {
        url = g_strdup_printf("http://%s:%d/", ffmpeg_cfg.proxy_host, ffmpeg_cfg.proxy_port);
    }

    return url;
}

/* ------------------------------------------------------------------ */
/* Saving the stream                                                  */

/*
 * The file is created at the start with a temporary extension; when the
 * format is known, ffmpeg_stream_set_format() gives it the right one.
 */
static void stream_save_open(FfStream* s, const gchar* url)
{
    const gchar* base;
    gchar*       name, * p, * q;
    int          fd = -1, i;

    if (!ffmpeg_cfg.save_http_stream || !ffmpeg_cfg.save_http_path || !*ffmpeg_cfg.save_http_path)
    {
        return;
    }

    /* Station name, else the last part of the URL path, else the host */
    if (s->name)
    {
        name = g_strdup(s->name);
    }
    else
    {
        base = strstr(url, "://") + 3;
        name = g_strdup(base);

        if ((p = strpbrk(name, "?#")) != NULL)
        {
            *p = '\0';
        }

        while ((p = strrchr(name, '/')) != NULL && p[1] == '\0')
        {
            *p = '\0';
        }

        if ((p = strrchr(name, '/')) != NULL)
        {
            memmove(name, p + 1, strlen(p + 1) + 1);
        }

        if ((p = strrchr(name, '.')) != NULL && p != name)
        {
            *p = '\0';
        }
    }

    /* Only characters that are safe in a file name */
    for (p = q = name; *p; p++)
    {
        *q++ = (*p == '/' || *p == '\\' || (guchar) * p < 0x20) ? '_' : *p;
    }

    *q = '\0';

    if (!*name || !strcmp(name, ".") || !strcmp(name, ".."))
    {
        g_free(name);
        name = g_strdup("stream");
    }

    for (i = 0; fd < 0 && i < 10000; i++)
    {
        g_free(s->save_base);
        s->save_base = i ? g_strdup_printf("%s/%s-%d", ffmpeg_cfg.save_http_path, name, i) :
                       g_strdup_printf("%s/%s", ffmpeg_cfg.save_http_path, name);
        g_free(s->save_name);
        s->save_name = g_strconcat(s->save_base, ".part", NULL);
        fd           = open(s->save_name, O_WRONLY | O_CREAT | O_EXCL, 0644);

        if (fd < 0 && errno != EEXIST)
        {
            break;
        }
    }

    g_free(name);

    if (fd < 0 || (s->save = fdopen(fd, "wb")) == NULL)
    {
        g_warning("FFmpeg: unable to save the stream in %s: %s",
                  ffmpeg_cfg.save_http_path, g_strerror(errno));

        if (fd >= 0)
        {
            close(fd);
        }
    }
}

/* Extension for a saved stream of this format */
static const gchar* stream_save_extension(const AVFormatContext* fmt, int stream)
{
    const char*    name = fmt->iformat->name;
    enum AVCodecID id   = stream >= 0 ? fmt->streams[stream]->codecpar->codec_id : AV_CODEC_ID_NONE;

    if (!strcmp(name, "mp3"))
    {
        return id == AV_CODEC_ID_MP2 ? "mp2" : id == AV_CODEC_ID_MP1 ? "mp1" : "mp3";
    }

    if (!strcmp(name, "ogg"))
    {
        return id == AV_CODEC_ID_OPUS ? "opus" : id == AV_CODEC_ID_FLAC ? "oga" : "ogg";
    }

    if (!strncmp(name, "mov,", 4))
    {
        return "m4a";
    }

    if (!strncmp(name, "matroska", 8))
    {
        return "mka";
    }

    if (!strcmp(name, "asf"))
    {
        return "wma";
    }

    return NULL;                /* the format name, see below */
}

void ffmpeg_stream_set_format(FfStream* s, const AVFormatContext* fmt, int stream)
{
    const gchar* ext;
    gchar*       final, * owned = NULL;
    int          i;

    if (!s->save || !s->save_name)
    {
        return;
    }

    if ((ext = stream_save_extension(fmt, stream)) == NULL)
    {
        /* First name of the demuxer ("aac", "ac3", "flac", ...) */
        owned                      = g_strdup(fmt->iformat->name);
        owned[strcspn(owned, ",")] = '\0';
        ext                        = owned;
    }

    /* link() never replaces an existing file */
    for (i = 0; i < 10000; i++)
    {
        final = i ? g_strdup_printf("%s-%d.%s", s->save_base, i, ext) :
                g_strdup_printf("%s.%s", s->save_base, ext);

        if (link(s->save_name, final) == 0)
        {
            unlink(s->save_name);
            g_free(final);
            break;
        }

        g_free(final);

        if (errno != EEXIST)
        {
            break;
        }
    }

    g_free(owned);
    g_free(s->save_name);
    s->save_name = NULL;
}

/* ------------------------------------------------------------------ */
/* Reader thread                                                      */

static void stream_check_title(FfStream* s)
{
    uint8_t* packet = NULL;

    if (av_opt_get(s->in, "icy_metadata_packet", AV_OPT_SEARCH_CHILDREN, &packet) < 0 || !packet)
    {
        return;
    }

    if (*packet && (!s->icy_raw || strcmp((char*) packet, s->icy_raw)))
    {
        gchar* title = stream_icy_title((char*) packet);

        g_free(s->icy_raw);
        s->icy_raw = g_strdup((char*) packet);

        pthread_mutex_lock(&s->lock);

        /* Shown when playback gets here, not when the data arrives */
        if (title && (!s->title || strcmp(title, s->title)))
        {
            StreamTitle* t = g_new(StreamTitle, 1);

            t->pos   = s->wr;
            t->title = g_strdup(title);
            g_queue_push_tail(&s->titles, t);
            g_free(s->title);
            s->title = title;
            title    = NULL;
        }

        pthread_mutex_unlock(&s->lock);
        g_free(title);
    }

    av_free(packet);
}

static void* stream_reader(void* arg)
{
    FfStream* s     = arg;
    guchar    data[STREAM_READ_SIZE];
    guint64   total = 0;
    int       n;

    while (stream_running(s))
    {
        gsize space, pos, first;

        pthread_mutex_lock(&s->lock);

        while ((space = s->size - (gsize) (s->wr - s->rd)) == 0 && stream_running(s))
        {
            struct timespec ts;

            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 100000000;

            if (ts.tv_nsec >= 1000000000)
            {
                ts.tv_sec++;
                ts.tv_nsec -= 1000000000;
            }

            pthread_cond_timedwait(&s->cond, &s->lock, &ts);
        }

        pthread_mutex_unlock(&s->lock);

        if (!stream_running(s))
        {
            break;
        }

        if ((n = avio_read_partial(s->in, data, MIN(space, sizeof(data)))) <= 0)
        {
            /*
             * Without a length, the end of a stream is reported as an
             * error (EIO); only mention it if nothing came at all.
             */
            if (n < 0 && n != AVERROR_EOF && n != AVERROR_EXIT && total == 0)
            {
                g_message("FFmpeg: stream: %s", av_err2str(n));
            }

            break;
        }

        total += n;

        if (s->save && fwrite(data, 1, n, s->save) != (size_t) n)
        {
            g_warning("FFmpeg: unable to save the stream: %s", g_strerror(errno));
            fclose(s->save);
            s->save = NULL;
        }

        if (ffmpeg_cfg.icy_titles)
        {
            stream_check_title(s);
        }

        pthread_mutex_lock(&s->lock);
        pos   = (gsize) (s->wr % s->size);
        first = MIN((gsize) n, s->size - pos);
        memcpy(s->ring + pos, data, first);
        memcpy(s->ring, data + first, n - first);
        s->wr += n;
        pthread_cond_broadcast(&s->cond);
        pthread_mutex_unlock(&s->lock);
    }

    pthread_mutex_lock(&s->lock);
    s->eof = TRUE;
    pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->lock);
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Reading                                                            */

/*
 * Wait until 'want' bytes are buffered, the stream ended or playback
 * stops; shows the progress while pre-buffering.  Called locked.
 */
static void stream_wait(FfStream* s, gsize want, gboolean show)
{
    gsize shown = (gsize) - 1;

    while ((gsize) (s->wr - s->rd) < want && !s->eof && stream_running(s))
    {
        struct timespec ts;
        gsize           used = (gsize) (s->wr - s->rd);

        if (show && used / 1024 != shown)
        {
            gchar* text = g_strdup_printf(_("PRE-BUFFERING: %dKB/%dKB"),
                                          (int) (used / 1024), (int) (want / 1024));

            shown = used / 1024;
            pthread_mutex_unlock(&s->lock);
            ffmpeg_ip.set_info_text(text);
            pthread_mutex_lock(&s->lock);
            g_free(text);
        }

        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 100000000;

        if (ts.tv_nsec >= 1000000000)
        {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000;
        }

        pthread_cond_timedwait(&s->cond, &s->lock, &ts);
    }

    if (show && shown != (gsize) - 1)
    {
        pthread_mutex_unlock(&s->lock);
        ffmpeg_ip.set_info_text(NULL);
        pthread_mutex_lock(&s->lock);
    }
}

static int stream_read(void* opaque, uint8_t* buf, int size)
{
    FfStream* s = opaque;
    gsize     n, pos, first;

    pthread_mutex_lock(&s->lock);

    /* Buffer ran empty and the output played everything: pre-buffer again */
    if (s->wr == s->rd && !s->eof && s->output_open &&
        !ffmpeg_ip.output->buffer_playing())
    {
        stream_wait(s, s->prebuffer, TRUE);
    }
    else
    {
        stream_wait(s, 1, FALSE);
    }

    if (!stream_running(s))
    {
        pthread_mutex_unlock(&s->lock);
        return AVERROR_EXIT;
    }

    if ((n = MIN((gsize) size, (gsize) (s->wr - s->rd))) == 0)
    {
        pthread_mutex_unlock(&s->lock);
        return AVERROR_EOF;
    }

    pos   = (gsize) (s->rd % s->size);
    first = MIN(n, s->size - pos);
    memcpy(buf, s->ring + pos, first);
    memcpy(buf + first, s->ring, n - first);
    s->rd += n;
    pthread_cond_broadcast(&s->cond);
    pthread_mutex_unlock(&s->lock);
    return (int) n;
}

static int stream_interrupt(void* opaque)
{
    FfStream* s = opaque;

    return !stream_running(s);
}

/* ------------------------------------------------------------------ */
/* Public functions                                                   */

gboolean ffmpeg_is_stream(const char* filename)
{
    return !g_ascii_strncasecmp(filename, "http://", 7) ||
           !g_ascii_strncasecmp(filename, "https://", 8);
}

FfStream* ffmpeg_stream_open(const char* url, gboolean* going)
{
    FfStream*       s    = g_new0(FfStream, 1);
    AVDictionary*   opts = NULL;
    AVIOInterruptCB cb;
    gchar*          proxy, * agent, * headers = NULL;
    guchar*         avio_buf;
    int             ret;

    s->going = going;
    g_queue_init(&s->titles);
    pthread_mutex_init(&s->lock, NULL);
    pthread_cond_init(&s->cond, NULL);

    s->size      = (gsize) CLAMP(ffmpeg_cfg.http_buffer_size, 4, 4096) * 1024;
    s->prebuffer = s->size * CLAMP(ffmpeg_cfg.http_prebuffer, 0, 90) / 100;
    s->ring      = g_malloc(s->size);

    /*
     * Only HTTP(S): a redirect can't lead to a local file or another
     * protocol.  Certificates are checked against the system's CAs.
     */
    agent = g_strdup_printf("%s/%s", PACKAGE, VERSION);
    av_dict_set(&opts, "protocol_whitelist", "http,https,tls,tcp,httpproxy", 0);
    av_dict_set(&opts, "user_agent", agent, 0);
    av_dict_set(&opts, "icy", ffmpeg_cfg.icy_titles ? "1" : "0", 0);
    av_dict_set(&opts, "tls_verify", "1", 0);
    av_dict_set(&opts, "rw_timeout", STREAM_TIMEOUT_US, 0);
    /*
     * Resume files of known length after a dropped connection.  Not
     * reconnect_streamed: that restarts a live stream the server ended,
     * forever; the end of a stream ends the song.
     */
    av_dict_set(&opts, "reconnect", "1", 0);
    av_dict_set(&opts, "reconnect_delay_max", "10", 0);
    g_free(agent);

    if (ffmpeg_cfg.ca_file && *ffmpeg_cfg.ca_file)
    {
        av_dict_set(&opts, "ca_file", ffmpeg_cfg.ca_file, 0);
    }

    if ((proxy = stream_proxy_url()) != NULL)
    {
        av_dict_set(&opts, "http_proxy", proxy, 0);
        g_free(proxy);
    }

    cb.callback = stream_interrupt;
    cb.opaque   = s;

    ffmpeg_ip.set_info_text(_("CONNECTING"));
    ret = avio_open2(&s->in, url, AVIO_FLAG_READ, &cb, &opts);
    av_dict_free(&opts);
    ffmpeg_ip.set_info_text(NULL);

    if (ret < 0)
    {
        if (g_atomic_int_get(going))
        {
            /* FFmpeg's log is off; a failed TLS handshake only gives EIO */
            g_message("FFmpeg: unable to open %s: %s", url,
                      ret == AVERROR(EIO) && !g_ascii_strncasecmp(url, "https://", 8) ?
                      "connection or certificate check failed" : av_err2str(ret));
        }

        ffmpeg_stream_close(s);
        return NULL;
    }

    if (av_opt_get(s->in, "icy_metadata_headers", AV_OPT_SEARCH_CHILDREN,
                   (uint8_t**) &headers) >= 0)
    {
        s->name = stream_icy_header(headers, "icy-name");
        av_free(headers);
    }

    stream_save_open(s, url);

    if (pthread_create(&s->thread, NULL, stream_reader, s) != 0)
    {
        ffmpeg_stream_close(s);
        return NULL;
    }

    s->thread_started = TRUE;

    pthread_mutex_lock(&s->lock);
    stream_wait(s, MAX(s->prebuffer, 1), TRUE);
    pthread_mutex_unlock(&s->lock);

    avio_buf = av_malloc(STREAM_AVIO_SIZE);
    s->pb    = avio_buf ? avio_alloc_context(avio_buf, STREAM_AVIO_SIZE, 0, s,
                                             stream_read, NULL, NULL) : NULL;

    if (!s->pb)
    {
        av_free(avio_buf);
        ffmpeg_stream_close(s);
        return NULL;
    }

    s->pb->seekable = 0;
    return s;
}

AVIOContext* ffmpeg_stream_pb(FfStream* s)
{
    return s->pb;
}

const gchar* ffmpeg_stream_name(FfStream* s)
{
    return s->name;
}

/*
 * The StreamTitle that playback has reached, if it changed since the
 * last call, else NULL.
 */
gchar* ffmpeg_stream_take_title(FfStream* s)
{
    StreamTitle* t;
    gchar*       title = NULL;

    pthread_mutex_lock(&s->lock);

    while ((t = g_queue_peek_head(&s->titles)) != NULL && t->pos <= s->rd)
    {
        g_queue_pop_head(&s->titles);
        g_free(title);
        title = t->title;
        g_free(t);
    }

    pthread_mutex_unlock(&s->lock);
    return title;
}

void ffmpeg_stream_output_open(FfStream* s, gboolean open)
{
    pthread_mutex_lock(&s->lock);
    s->output_open = open;
    pthread_mutex_unlock(&s->lock);
}

void ffmpeg_stream_close(FfStream* s)
{
    if (!s)
    {
        return;
    }

    g_atomic_int_set(&s->stop, TRUE);

    if (s->thread_started)
    {
        pthread_mutex_lock(&s->lock);
        pthread_cond_broadcast(&s->cond);
        pthread_mutex_unlock(&s->lock);
        pthread_join(s->thread, NULL);
    }

    if (s->pb)
    {
        av_freep(&s->pb->buffer);
        avio_context_free(&s->pb);
    }

    avio_closep(&s->in);

    if (s->save)
    {
        fclose(s->save);
    }

    /* Never got a format: nothing playable was saved */
    if (s->save_name)
    {
        unlink(s->save_name);
    }

    pthread_mutex_destroy(&s->lock);
    pthread_cond_destroy(&s->cond);
    g_free(s->ring);
    g_free(s->name);
    g_free(s->icy_raw);
    g_free(s->title);

    while (!g_queue_is_empty(&s->titles))
    {
        StreamTitle* t = g_queue_pop_head(&s->titles);

        g_free(t->title);
        g_free(t);
    }

    g_free(s->save_name);
    g_free(s->save_base);
    g_free(s);
}
