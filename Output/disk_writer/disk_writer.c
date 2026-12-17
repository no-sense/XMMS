/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2004  Peter Alm, Mikael Alm, Olle Hallnas,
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

#include "config.h"

#include "xmms/i18n.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "xmms/plugin.h"
#include "libxmms/xmmsctrl.h"
#include "libxmms/dirbrowser.h"
#include "libxmms/configfile.h"
#include "libxmms/util.h"
#include "libxmms/xconvert.h"

/*
 * WAV header, PCM and WAVE_FORMAT_EXTENSIBLE (example: 24-bit stereo,
 * 44.1 kHz).  All values little-endian.
 *
 * PCM  EXT  struct          field                     size  PCM (tag 1)  EXTENSIBLE (0xFFFE)
 * ---  ---  --------------  ------------------------  ----  -----------  ------------------------
 *   0    0  main_chunk      "RIFF"                       4  RIFF         RIFF
 *   4    4  length          RIFF length                  4  data + 36    data + 60
 *   8    8  chunk_type      "WAVE"                       4  WAVE         WAVE
 *  12   12  sub_chunk       "fmt "                       4  fmt          fmt
 *  16   16  sc_len          fmt chunk size               4  16           40
 *  20   20  format          format tag                   2  1            0xFFFE
 *  22   22  modus           channels                     2  2            2
 *  24   24  sample_fq       sample rate                  4  44100        44100
 *  28   28  byte_p_sec      bytes/sec                    4  264600       264600
 *  32   32  byte_p_spl      block align                  2  6            6
 *  34   34  bit_p_spl       bits/sample (container)      2  24           24
 *   -   36  cbSize          cbSize                       2  -            22
 *   -   38  val_bit_p_spl   Valid bits per sample        2  -            24
 *   -   40  dwChannelMask   dwChannelMask                4  -            0x3 (FL FR)
 *   -   44  subFormat       SubFormat GUID              16  -            KSDATAFORMAT_SUBTYPE_PCM
 *  36   60  data_chunk      "data"                       4  data         data
 *  40   64  data_length     data length                  4  data         data
 *  44   68                  samples start
 *
 * RIFF length = header size - 8 + data length (+ 1 pad byte if the data
 * length is odd; the pad byte is not counted in the data length).
 *
 * KSDATAFORMAT_SUBTYPE_PCM {00000001-0000-0010-8000-00aa00389b71} as
 * stored in the file:
 *   01 00 00 00 00 00 10 00 80 00 00 AA 00 38 9B 71
 *
 * byte_p_sec: sample_fq * byte_p_spl
 * byte_p_spl: modus * ( bit_p_spl >> 3 )
 * val_bit_p_spl: here, always bit_p_spl
 *
 * dwChannelMask: see below
 */

static const guint8 KSDATAFORMAT_SUBTYPE_PCM[16] = {
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
};

/*
 * | channels | layout                   | mask  |
 * |----------|--------------------------|-------|
 * | 1        | FC                       | 0x4   |
 * | 2        | FL FR                    | 0x3   |
 * | 3        | FL FR FC                 | 0x7   |
 * | 4        | FL FR BL BR              | 0x33  |
 * | 5        | FL FR FC BL BR           | 0x37  |
 * | 6        | FL FR FC LFE BL BR       | 0x3F  |
 * | 7        | FL FR FC LFE BC SL SR    | 0x70F |
 * | 8        | FL FR FC LFE BL BR SL SR | 0x63F |
 */
static const guint32 channelmask[9] = {
    0,      /* 0 channels - won't happen */
    0x4,    /* mono */
    0x3,    /* stereo - 2.0 */
    0x7,    /* 3.0 */
    0x33,   /* 4.0 */
    0x37,   /* 5.0 */
    0x3f,   /* 5.1 */
    0x70f,  /* 6.1 */
    0x63f   /* 7.1 */
};

struct wavhead
{
    guint32 main_chunk;
    guint32 length;
    guint32 chunk_type;
    guint32 sub_chunk;
    guint32 sc_len;
    guint16 format;
    guint16 modus;
    guint32 sample_fq;
    guint32 byte_p_sec;
    guint16 byte_p_spl;
    guint16 bit_p_spl;
    guint32 data_chunk;
    guint32 data_length;
};

struct wavhead_ext
{
    guint32 main_chunk;
    guint32 length;
    guint32 chunk_type;
    guint32 sub_chunk;
    guint32 sc_len;
    guint16 format;
    guint16 modus;
    guint32 sample_fq;
    guint32 byte_p_sec;
    guint16 byte_p_spl;
    guint16 bit_p_spl;
    guint16 cbSize;
    guint16 val_bit_p_spl;
    guint32 dwChannelMask;
    guint8  subFormat[16];
    guint32 data_chunk;
    guint32 data_length;
};

static GtkWidget*         configure_win = NULL, * configure_vbox;
static GtkWidget*         path_hbox, * path_label, * path_entry, * path_browse, * path_dirbrowser = NULL;
static GtkWidget*         configure_separator;
static GtkWidget*         configure_bbox, * configure_ok, * configure_cancel;

static gchar*             file_path   = NULL;
static FILE*              output_file = NULL;
static struct wavhead     header;
static struct wavhead_ext header_ext;
static gboolean           use_extformat;
static guint64            written = 0;    /* bytes written to the file */
static AFormat            afmt;           /* sample format of the file */

/*
 * Effect plugins.  When enabled, the active effect plugin is applied
 * to the data before it is written.  The file is created in the
 * format the effect produces, which may differ from the format XMMS
 * opened the output with (the "input" format).
 */
static gboolean   use_effects = FALSE;
static GtkWidget* effects_check;

/*
 * only_16bit: write 24-bit audio as 16-bit WAV files (setting);
 * write16: this file is written that way.
 */
static gboolean                     only_16bit = FALSE, write16;
static GtkWidget*                   only_16bit_check;
static struct xmms_convert_buffers* convert16_buffers;
static AFormat                      in_fmt;
static gint                         in_rate, in_nch, in_bps;
static guint64                      in_written;         /* bytes received from XMMS */
static gint                         time_offset;        /* ms: position of the last seek */
static gint                         file_rate, file_nch;
static gboolean                     effect_warned;
static GThread*                     main_thread = NULL; /* the GTK thread, set in disk_init() */
gint        ctrlsocket_get_session_id(void);            /* FIXME */

static void disk_init(void);
static gint disk_open(AFormat fmt, gint rate, gint nch);
static void disk_write(void* ptr, gint length);
static void disk_close(void);
static void disk_flush(gint time);
static void disk_pause(short p);
static gint disk_free(void);
static gint disk_playing(void);
static gint disk_get_written_time(void);
static gint disk_get_output_time(void);
static void disk_configure(void);

OutputPlugin disk_op =
{
    NULL,
    NULL,
    NULL,                       /* Description */
    disk_init,
    NULL,                       /* about */
    disk_configure,             /* configure */
    NULL,                       /* get_volume */
    NULL,                       /* set_volume */
    disk_open,
    disk_write,
    disk_close,
    disk_flush,
    disk_pause,
    disk_free,
    disk_playing,
    disk_get_output_time,
    disk_get_written_time,
};

OutputPlugin* get_oplugin_info(void)
{
    disk_op.description = g_strdup_printf(_("Disk Writer Plugin %s"), VERSION);
    return &disk_op;
}

static void disk_init(void)
{
    ConfigFile* cfgfile;

    /* Plugins are initialised from the GTK main thread */
    main_thread = g_thread_self();

    cfgfile     = xmms_cfg_open_default_file();

    if (cfgfile)
    {
        xmms_cfg_read_string(cfgfile, "disk_writer", "file_path", &file_path);
        xmms_cfg_read_boolean(cfgfile, "disk_writer", "use_effects", &use_effects);
        xmms_cfg_read_boolean(cfgfile, "disk_writer", "only_16bit", &only_16bit);
        xmms_cfg_free(cfgfile);
    }

    if (!file_path)
    {
        file_path = g_strdup(g_get_home_dir());
    }
}

/*
 * "Overwrite?" question.
 *
 * disk_open() is called from the GTK main thread by some input plugins
 * (wav) and from their decoder thread by others (ffmpeg).
 * In the main thread the dialog is run directly; the caller holds the
 * GDK lock there and gtk_dialog_run() releases it while it waits.  In
 * any other thread the dialog is handed to the main loop and the
 * thread waits until it has been answered.
 */
typedef struct
{
    const gchar* filename;
    gint         answer;                       /* -1: not answered yet */
    GMutex       lock;
    GCond        cond;
}
OverwriteQuery;

static gint overwrite_dialog_run(const gchar* filename)
{
    GtkWidget* dialog;
    gchar*     name;
    gint       response;

    name   = g_filename_display_name(filename);
    dialog = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                    GTK_BUTTONS_YES_NO,
                                    _("The file \"%s\" already exists.\n"
                                      "Do you want to overwrite it?"), name);
    g_free(name);

    gtk_window_set_title(GTK_WINDOW(dialog), _("Disk Writer"));
    gtk_window_set_keep_above(GTK_WINDOW(dialog), TRUE);
    /* Don't overwrite by just pressing Enter */
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_NO);

    response = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);

    return (response == GTK_RESPONSE_YES) ? 1 : 0;
}

/* Runs in the main thread; gdk_threads_add_idle() holds the GDK lock */
static gboolean overwrite_dialog_idle(gpointer data)
{
    OverwriteQuery* query = data;
    gint            answer;

    answer = overwrite_dialog_run(query->filename);

    g_mutex_lock(&query->lock);
    query->answer = answer;
    g_cond_signal(&query->cond);
    g_mutex_unlock(&query->lock);

    return FALSE;
}

/* Returns 1 to overwrite, 0 to leave the file alone */
static gint ask_overwrite(const gchar* filename)
{
    OverwriteQuery query;

    if (main_thread == NULL || g_thread_self() == main_thread)
    {
        return overwrite_dialog_run(filename);
    }

    query.filename = filename;
    query.answer   = -1;
    g_mutex_init(&query.lock);
    g_cond_init(&query.cond);

    gdk_threads_add_idle(overwrite_dialog_idle, &query);

    g_mutex_lock(&query.lock);

    while (query.answer < 0)
    {
        g_cond_wait(&query.cond, &query.lock);
    }

    g_mutex_unlock(&query.lock);

    g_cond_clear(&query.cond);
    g_mutex_clear(&query.lock);

    return query.answer;
}

static int check_file(const gchar* filename)
{
    struct stat buf;

    int         ret = stat(filename, &buf);

    if (ret < 0)
    {
        /* ENOENT means file doesn't exists which
         * is fine. Reject file on all other errors
         * (like too long name, no valid directory etc)
         */
        return (errno == ENOENT) ? 1 : 0;
    }

    /* The file exists: ask before overwriting it (blocks until answered) */
    return ask_overwrite(filename);
}

static gint disk_open(AFormat fmt, gint rate, gint nch)
{
    gchar* filename, * title, * temp;
    gint   pos, bytes;

    if (nch == 0 || nch > 8)
    {
        return 0;
    }

    if (xmms_format_bytes(fmt) == 0)
    {
        return 0;
    }

    written       = 0;
    in_written    = 0;
    time_offset   = 0;
    effect_warned = FALSE;
    in_fmt        = fmt;
    in_rate       = rate;
    in_nch        = nch;
    in_bps        = rate * nch * xmms_format_bytes(fmt);

    /* The file gets the format the effect plugin produces */
    if (use_effects && effects_enabled())
    {
        EffectPlugin* ep = get_current_effect_plugin();

        if (ep && ep->mod_samples && ep->query_format)
        {
            ep->query_format(&fmt, &rate, &nch);
        }
    }

    afmt      = fmt;
    file_rate = rate;
    file_nch  = nch;

    if (xmms_check_realtime_priority())
    {
        xmms_show_error_message(_("You cannot use the Disk Writer plugin\n"
                                  "when you're running in realtime mode."));
        return 0;
    }

    pos   = xmms_remote_get_playlist_pos(ctrlsocket_get_session_id());
    title = xmms_remote_get_playlist_file(ctrlsocket_get_session_id(), pos);

    if (title != NULL && (temp = strrchr(title, '.')) != NULL)
    {
        *temp = '\0';
    }

    if (title == NULL || strlen(g_basename(title)) == 0)
    {
        g_free(title);
        /* No filename, lets try title instead */
        title = xmms_remote_get_playlist_title(ctrlsocket_get_session_id(), pos);

        while (title != NULL && (temp = strchr(title, '/')) != NULL)
        {
            *temp = '-';
        }

        if (title == NULL || strlen(g_basename(title)) == 0)
        {
            g_free(title);
            /* No title either.  Just set it to something. */
            title = g_strdup_printf("xmms-%d", pos);
        }
    }

    filename = g_strdup_printf("%s/%s.wav", file_path, g_basename(title));
    g_free(title);

    if (check_file(filename) == 0)
    {
        g_free(filename);
        return 0;
    }

    output_file = fopen(filename, "wb");
    g_free(filename);

    if (!output_file)
    {
        return 0;
    }

    bytes   = MIN(xmms_format_bytes(fmt), 3);

    write16 = only_16bit && (bytes > 2);

    if (write16)
    {
        bytes = 2;
    }

    use_extformat = (nch > 2) || (bytes > 2);

    memset(&header, 0, sizeof(struct wavhead));
    memset(&header_ext, 0, sizeof(struct wavhead_ext));

    if (use_extformat)
    {
        memcpy(&header_ext.main_chunk, "RIFF", 4);
        header_ext.length = GUINT32_TO_LE(0);
        memcpy(&header_ext.chunk_type, "WAVE", 4);
        memcpy(&header_ext.sub_chunk, "fmt ", 4);
        header_ext.sc_len        = GUINT32_TO_LE(40);
        header_ext.format        = GUINT16_TO_LE(0xFFFE);
        header_ext.modus         = GUINT16_TO_LE(nch);
        header_ext.sample_fq     = GUINT32_TO_LE(rate);

        header_ext.bit_p_spl     = GUINT16_TO_LE(8 * bytes);
        header_ext.byte_p_sec    = GUINT32_TO_LE(rate * nch * bytes);
        header_ext.byte_p_spl    = GUINT16_TO_LE(nch * bytes);

        header_ext.cbSize        = GUINT16_TO_LE(22);
        header_ext.val_bit_p_spl = header_ext.bit_p_spl;
        header_ext.dwChannelMask = GUINT32_TO_LE(channelmask[nch]);
        memcpy(&header_ext.subFormat, KSDATAFORMAT_SUBTYPE_PCM, 16);

        memcpy(&header_ext.data_chunk, "data", 4);
        header_ext.data_length = GUINT32_TO_LE(0);
        fwrite(&header_ext, sizeof(struct wavhead_ext), 1, output_file);
    }
    else
    {
        memcpy(&header.main_chunk, "RIFF", 4);
        header.length = GUINT32_TO_LE(0);
        memcpy(&header.chunk_type, "WAVE", 4);
        memcpy(&header.sub_chunk, "fmt ", 4);
        header.sc_len     = GUINT32_TO_LE(16);
        header.format     = GUINT16_TO_LE(1);
        header.modus      = GUINT16_TO_LE(nch);
        header.sample_fq  = GUINT32_TO_LE(rate);

        header.bit_p_spl  = GUINT16_TO_LE(8 * bytes);
        header.byte_p_sec = GUINT32_TO_LE(rate * nch * bytes);
        header.byte_p_spl = GUINT16_TO_LE(nch * bytes);

        memcpy(&header.data_chunk, "data", 4);
        header.data_length = GUINT32_TO_LE(0);
        fwrite(&header, sizeof(struct wavhead), 1, output_file);
    }

    return 1;
}

static void convert_buffer(gpointer buffer, gint length)
{
    gint i;

    if (afmt == FMT_S8)
    {
        guint8* ptr1 = buffer;
        gint8*  ptr2 = buffer;

        for (i = 0; i < length; i++)
        {
            *(ptr1++) = *(ptr2++) ^ 128;
        }
    }

    if (afmt == FMT_S16_BE)
    {
        gint16* ptr = buffer;

        for (i = 0; i < length >> 1; i++, ptr++)
        {
            *ptr = GUINT16_SWAP_LE_BE(*ptr);
        }
    }

    if (afmt == FMT_S16_NE)
    {
        gint16* ptr = buffer;

        for (i = 0; i < length >> 1; i++, ptr++)
        {
            *ptr = GINT16_TO_LE(*ptr);
        }
    }

    if (afmt == FMT_U16_BE)
    {
        gint16*  ptr1 = buffer;
        guint16* ptr2 = buffer;

        for (i = 0; i < length >> 1; i++, ptr2++)
        {
            *(ptr1++) = GINT16_TO_LE(GUINT16_FROM_BE(*ptr2) ^ 32768);
        }
    }

    if (afmt == FMT_U16_LE)
    {
        gint16*  ptr1 = buffer;
        guint16* ptr2 = buffer;

        for (i = 0; i < length >> 1; i++, ptr2++)
        {
            *(ptr1++) = GINT16_TO_LE(GUINT16_FROM_LE(*ptr2) ^ 32768);
        }
    }

    if (afmt == FMT_U16_NE)
    {
        gint16*  ptr1 = buffer;
        guint16* ptr2 = buffer;

        for (i = 0; i < length >> 1; i++, ptr2++)
        {
            *(ptr1++) = GINT16_TO_LE((*ptr2) ^ 32768);
        }
    }
}

/*
 * Pack 32-bit samples (24-bit audio) in place into 24-bit little-endian
 * PCM.  Returns the new length.
 */
static gint pack_s32_to_24le(gpointer buffer, gint length)
{
    guint8*  in = buffer, * out = buffer;
    gint     i, n = length / 4;
    gboolean big_endian = afmt == FMT_S32_BE ||
                          (afmt == FMT_S32_NE && G_BYTE_ORDER == G_BIG_ENDIAN);

    for (i = 0; i < n; i++, in += 4, out += 3)
    {
        guint8 a = in[0], b = in[1], c = in[2], d = in[3];

        if (big_endian)
        {
            out[0] = c;
            out[1] = b;
            out[2] = a;
        }
        else
        {
            out[0] = b;
            out[1] = c;
            out[2] = d;
        }
    }

    return n * 3;
}

static void disk_write(void* ptr, gint length)
{
    gboolean applied = FALSE;

    in_written += length;

    if (use_effects && effects_enabled())
    {
        EffectPlugin* ep = get_current_effect_plugin();

        if (ep && ep->mod_samples)
        {
            AFormat f = in_fmt;
            gint    r = in_rate, c = in_nch;

            if (ep->query_format)
            {
                ep->query_format(&f, &r, &c);
            }

            /* A WAV file can't change its format halfway */
            if (f == afmt && r == file_rate && c == file_nch)
            {
                length  = ep->mod_samples(&ptr, length, in_fmt, in_rate, in_nch);
                applied = TRUE;
            }
            else if (!effect_warned)
            {
                g_warning("Disk Writer: the effect plugin's output format changed; "
                          "the effect is not applied to the rest of this file");
                effect_warned = TRUE;
            }
        }
    }

    if (!applied && (in_fmt != afmt || in_rate != file_rate || in_nch != file_nch))
    {
        /*
         * The file was started in the effect's format and the effect
         * has been switched off since; this data doesn't fit the file.
         */
        if (!effect_warned)
        {
            g_warning("Disk Writer: the effect plugin was changed while writing; "
                      "the rest of this song is not written");
            effect_warned = TRUE;
        }

        return;
    }

    if (length <= 0)
    {
        return;
    }

    switch (afmt)
    {
    case FMT_U8:
    case FMT_S8:
    case FMT_U16_LE:
    case FMT_U16_BE:
    case FMT_U16_NE:
    case FMT_S16_LE:
    case FMT_S16_BE:
    case FMT_S16_NE:
        convert_buffer(ptr, length);
        break;
    case FMT_S32_LE:
    case FMT_S32_BE:
    case FMT_S32_NE:

        if (write16)
        {
            convert_func_t f = xmms_convert_get_func(FMT_S16_LE, afmt);

            if (!convert16_buffers)
            {
                convert16_buffers = xmms_convert_buffers_new();
            }

            length = f(convert16_buffers, &ptr, length);
        }
        else
        {
            length = pack_s32_to_24le(ptr, length);
        }

        break;
    default:
        g_warning("Disk Writer: unknown format: %d", afmt);
        break;
    }

    written += fwrite(ptr, 1, length, output_file);
}

static void disk_close(void)
{
    if (output_file)
    {
        ssize_t adj = 0;

        if (written % 2)
        {
            adj = (fputc(0, output_file) == 0) ? 1 : 0;
        }

        if (use_extformat)
        {
            header_ext.length      = GUINT32_TO_LE(written + sizeof(struct wavhead_ext) - 8 + adj);
            header_ext.data_length = GUINT32_TO_LE(written);

            fseek(output_file, 0, SEEK_SET);
            fwrite(&header_ext, sizeof(struct wavhead_ext), 1, output_file);
        }
        else
        {
            header.length      = GUINT32_TO_LE(written + sizeof(struct wavhead) - 8 + adj);
            header.data_length = GUINT32_TO_LE(written);

            fseek(output_file, 0, SEEK_SET);
            fwrite(&header, sizeof(struct wavhead), 1, output_file);
        }

        fclose(output_file);
        written = 0;
    }

    output_file       = NULL;
    xmms_convert_buffers_destroy(convert16_buffers);
    convert16_buffers = NULL;
}

/*
 * Called after a seek: the file just goes on (it gets what was played),
 * but the time counts from the new position.
 */
static void disk_flush(gint time)
{
    in_written  = 0;
    time_offset = MAX(time, 0);
}

static void disk_pause(short p)
{
    (void) p;
}

static gint disk_free(void)
{
    return 1000000;
}

static gint disk_playing(void)
{
    return 0;
}

static gint disk_get_written_time(void)
{
    /* Based on what XMMS wrote; an effect may change the amount of data */
    if (in_bps != 0)
    {
        return time_offset + (gint) ((in_written * 1000) / in_bps);
    }

    return time_offset;
}

static gint disk_get_output_time(void)
{
    return disk_get_written_time();
}

static void path_dirbrowser_cb(gchar* dir)
{
    gtk_entry_set_text(GTK_ENTRY(path_entry), dir);
}

static void path_browse_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;

    if (!path_dirbrowser)
    {
        path_dirbrowser = xmms_create_dir_browser(_("Select the directory where you want to store the output files:"),
                                                  file_path,
                                                  GTK_SELECTION_SINGLE,
                                                  path_dirbrowser_cb);
        g_signal_connect(G_OBJECT(path_dirbrowser), "destroy", G_CALLBACK(gtk_widget_destroyed), &path_dirbrowser);
        gtk_window_set_transient_for(GTK_WINDOW(path_dirbrowser), GTK_WINDOW(configure_win));
        gtk_widget_show(path_dirbrowser);
    }
}

static void configure_ok_cb(gpointer data)
{
    (void) data;
    ConfigFile* cfgfile;

    if (file_path)
    {
        g_free(file_path);
    }

    file_path = g_strdup(gtk_entry_get_text(GTK_ENTRY(path_entry)));

    cfgfile   = xmms_cfg_open_default_file();

    if (!cfgfile)
    {
        cfgfile = xmms_cfg_new();
    }

    use_effects = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(effects_check));
    only_16bit  = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(only_16bit_check));

    xmms_cfg_write_string(cfgfile, "disk_writer", "file_path", file_path);
    xmms_cfg_write_boolean(cfgfile, "disk_writer", "use_effects", use_effects);
    xmms_cfg_write_boolean(cfgfile, "disk_writer", "only_16bit", only_16bit);
    xmms_cfg_write_default_file(cfgfile);
    xmms_cfg_free(cfgfile);

    gtk_widget_destroy(configure_win);

    if (path_dirbrowser)
    {
        gtk_widget_destroy(path_dirbrowser);
    }
}

static void configure_destroy(void)
{
    if (path_dirbrowser)
    {
        gtk_widget_destroy(path_dirbrowser);
    }
}

static void disk_configure(void)
{
    if (!configure_win)
    {
        configure_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);

        g_signal_connect(G_OBJECT(configure_win), "destroy", G_CALLBACK(configure_destroy), NULL);
        g_signal_connect(G_OBJECT(configure_win), "destroy", G_CALLBACK(gtk_widget_destroyed), &configure_win);
        gtk_window_set_title(GTK_WINDOW(configure_win), _("Disk Writer Configuration"));
        gtk_window_set_position(GTK_WINDOW(configure_win), GTK_WIN_POS_MOUSE);

        gtk_container_set_border_width(GTK_CONTAINER(configure_win), 10);

        configure_vbox = gtk_vbox_new(FALSE, 10);
        gtk_container_add(GTK_CONTAINER(configure_win), configure_vbox);

        path_hbox = gtk_hbox_new(FALSE, 5);
        gtk_box_pack_start(GTK_BOX(configure_vbox), path_hbox, FALSE, FALSE, 0);

        path_label = gtk_label_new(_("Path:"));
        gtk_box_pack_start(GTK_BOX(path_hbox), path_label, FALSE, FALSE, 0);
        gtk_widget_show(path_label);

        path_entry = gtk_entry_new();

        if (file_path)
        {
            gtk_entry_set_text(GTK_ENTRY(path_entry), file_path);
        }

        gtk_widget_set_size_request(path_entry, 200, -1);
        gtk_box_pack_start(GTK_BOX(path_hbox), path_entry, TRUE, TRUE, 0);
        gtk_widget_show(path_entry);

        path_browse = gtk_button_new_with_label(_("Browse"));
        g_signal_connect(G_OBJECT(path_browse), "clicked", G_CALLBACK(path_browse_cb), NULL);
        gtk_box_pack_start(GTK_BOX(path_hbox), path_browse, FALSE, FALSE, 0);
        gtk_widget_show(path_browse);

        gtk_widget_show(path_hbox);

        effects_check = gtk_check_button_new_with_label(_("Apply the active effect plugin"));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(effects_check), use_effects);
        gtk_widget_set_tooltip_text(effects_check,
                                    _("Write the audio as processed by the effect plugin "
                                      "selected in the preferences.  Takes effect from "
                                      "the next song."));
        gtk_box_pack_start(GTK_BOX(configure_vbox), effects_check, FALSE, FALSE, 0);
        gtk_widget_show(effects_check);

        only_16bit_check = gtk_check_button_new_with_label(_("Write 16-bit WAV files only"));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(only_16bit_check), only_16bit);
        gtk_widget_set_tooltip_text(only_16bit_check,
                                    _("Convert 24-bit audio to 16 bit instead of writing "
                                      "24-bit WAV files.  Takes effect from the next song."));
        gtk_box_pack_start(GTK_BOX(configure_vbox), only_16bit_check, FALSE, FALSE, 0);
        gtk_widget_show(only_16bit_check);

        configure_separator = gtk_hseparator_new();
        gtk_box_pack_start(GTK_BOX(configure_vbox), configure_separator, FALSE, FALSE, 0);
        gtk_widget_show(configure_separator);

        configure_bbox = gtk_hbutton_box_new();
        gtk_button_box_set_layout(GTK_BUTTON_BOX(configure_bbox), GTK_BUTTONBOX_END);
        gtk_box_set_spacing(GTK_BOX(configure_bbox), 5);
        gtk_box_pack_start(GTK_BOX(configure_vbox), configure_bbox, FALSE, FALSE, 0);

        configure_ok = gtk_button_new_with_label(_("Ok"));
        g_signal_connect(G_OBJECT(configure_ok), "clicked", G_CALLBACK(configure_ok_cb), NULL);
        gtk_widget_set_can_default(configure_ok, TRUE);
        gtk_box_pack_start(GTK_BOX(configure_bbox), configure_ok, TRUE, TRUE, 0);
        gtk_widget_show(configure_ok);
        gtk_widget_grab_default(configure_ok);

        configure_cancel = gtk_button_new_with_label(_("Cancel"));
        g_signal_connect_swapped(G_OBJECT(configure_cancel), "clicked", G_CALLBACK(gtk_widget_destroy),
                                 G_OBJECT(configure_win));
        gtk_widget_set_can_default(configure_cancel, TRUE);
        gtk_box_pack_start(GTK_BOX(configure_bbox), configure_cancel, TRUE, TRUE, 0);
        gtk_widget_show(configure_cancel);
        gtk_widget_show(configure_bbox);
        gtk_widget_show(configure_vbox);
        gtk_widget_show(configure_win);
    }
}
