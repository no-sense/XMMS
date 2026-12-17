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
#ifndef XMMS_FFMPEG_H
#define XMMS_FFMPEG_H

#include "config.h"

#include <gtk/gtk.h>

#include "xmms/i18n.h"
#include "xmms/plugin.h"
#include "libxmms/configfile.h"
#include "libxmms/titlestring.h"
#include "libxmms/util.h"

typedef enum
{
    FFMPEG_REPLAYGAIN_TRACK,
    FFMPEG_REPLAYGAIN_ALBUM
}
FfmpegReplayGainMode;

/* How files are recognised */
typedef enum
{
    FFMPEG_DETECT_EXTENSION,              /* known extensions */
    FFMPEG_DETECT_CONTENT,                /* opened and probed by libavformat */
    FFMPEG_DETECT_BOTH                    /* extension, else content */
}
FfmpegDetect;

typedef struct
{
    gboolean             title_override;    /* use title_format instead of the generic one */
    gchar*               title_format;
    gboolean             replaygain;        /* apply ReplayGain tags */
    FfmpegReplayGainMode replaygain_mode;
    gdouble              replaygain_preamp; /* dB, added to the ReplayGain value */
    gboolean             prevent_clipping;  /* limit the gain using the peak tags */
    gboolean             dither;            /* dither after ReplayGain */
    FfmpegDetect         detect_by;         /* file type detection */

    /* HTTP and HTTPS streams */
    gint     http_buffer_size;              /* KB */
    gint     http_prebuffer;                /* percent of the buffer */
    gboolean icy_titles;                    /* ask for and show ICY stream titles */
    gboolean use_proxy;
    gchar*   proxy_host;
    gint     proxy_port;
    gboolean proxy_use_auth;
    gchar*   proxy_user;
    gchar*   proxy_pass;
    gboolean save_http_stream;
    gchar*   save_http_path;
    gchar*   ca_file;                       /* extra CA file, no dialog entry */
}
FfmpegConfig;

extern FfmpegConfig ffmpeg_cfg;
extern InputPlugin  ffmpeg_ip;

/* stream.c */
typedef struct FfStream FfStream;
struct AVIOContext;
struct AVFormatContext;

gboolean            ffmpeg_is_stream(const char* filename);
FfStream*           ffmpeg_stream_open(const char* url, gboolean* going);
struct AVIOContext* ffmpeg_stream_pb(FfStream* s);
const gchar*        ffmpeg_stream_name(FfStream* s);
gchar*              ffmpeg_stream_take_title(FfStream* s);
void                ffmpeg_stream_output_open(FfStream* s, gboolean open);
void                ffmpeg_stream_set_format(FfStream* s, const struct AVFormatContext* fmt,
                                             int stream);
void                ffmpeg_stream_close(FfStream* s);

/* eq.c */
void     ffmpeg_set_eq(int on, float preamp, float* band);
void     ffmpeg_eq_setup(int rate, int channels);
void     ffmpeg_eq_reset(void);
gboolean ffmpeg_eq_active(void);
void     ffmpeg_eq_process(gdouble* samples, int frames);

void     ffmpeg_read_config(void);
void     ffmpeg_configure(void);
void     ffmpeg_about(void);

#endif
