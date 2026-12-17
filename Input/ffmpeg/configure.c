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

#include <math.h>

#include "ffmpeg.h"

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>

#define FFMPEG_DEFAULT_TITLE_FORMAT "%p - %t"

/* ------------------------------------------------------------------ */
/* Configuration file                                                 */

/* Read a string setting; an earlier value is freed, a missing key keeps it */
static void ffmpeg_cfg_read_string(ConfigFile* cfgfile, const gchar* section,
                                   const gchar* key, gchar** value)
{
    gchar* str = NULL;

    if (xmms_cfg_read_string(cfgfile, (gchar*) section, (gchar*) key, &str))
    {
        g_free(*value);
        *value = str;
    }
}

/*
 * Settings of the former mp3, Ogg Vorbis and FLAC plugins, used until the
 * FFmpeg settings are saved for the first time: their users keep their
 * title format, ReplayGain, streaming and proxy settings when this
 * plugin takes over their files.  Each group comes from one plugin, so
 * proxy host and port, for example, stay together.  File type detection
 * isn't taken over: "by content" here means all files, not only that
 * plugin's.
 */
static void ffmpeg_migrate_config(ConfigFile* cfgfile, gint* mode, gchar** preamp)
{
    static const struct
    {
        const gchar* section, * override, * format;
    }
                              titles[] =
    {
        {"MPG123", "title_override", "id3_format"  },
        {"FLAC",   "title_override", "title_format"},
        {"vorbis", "tag_override",   "tag_format"  }
    };
    static const gchar* const streaming[] = {"MPG123", "vorbis"};
    gboolean                  override;
    guint                     i;

    /* Title format: the first plugin that overrides the general one */
    for (i = 0; i < G_N_ELEMENTS(titles); i++)
    {
        if (xmms_cfg_read_boolean(cfgfile, (gchar*) titles[i].section,
                                  (gchar*) titles[i].override, &override) && override)
        {
            ffmpeg_cfg.title_override = TRUE;
            ffmpeg_cfg_read_string(cfgfile, titles[i].section, titles[i].format,
                                   &ffmpeg_cfg.title_format);
            break;
        }
    }

    /* ReplayGain: FLAC has the same settings, Ogg Vorbis fewer */
    if (xmms_cfg_read_boolean(cfgfile, "FLAC", "replaygain", &ffmpeg_cfg.replaygain))
    {
        xmms_cfg_read_int(cfgfile, "FLAC", "replaygain_mode", mode);
        ffmpeg_cfg_read_string(cfgfile, "FLAC", "replaygain_preamp", preamp);
        xmms_cfg_read_boolean(cfgfile, "FLAC", "prevent_clipping", &ffmpeg_cfg.prevent_clipping);
        xmms_cfg_read_boolean(cfgfile, "FLAC", "dither", &ffmpeg_cfg.dither);
    }
    else if (xmms_cfg_read_boolean(cfgfile, "vorbis", "use_replaygain", &ffmpeg_cfg.replaygain))
    {
        xmms_cfg_read_int(cfgfile, "vorbis", "replaygain_mode", mode);
        xmms_cfg_read_boolean(cfgfile, "vorbis", "use_anticlip", &ffmpeg_cfg.prevent_clipping);
    }

    /* Streaming and proxy: mp3, else Ogg Vorbis */
    for (i = 0; i < G_N_ELEMENTS(streaming); i++)
    {
        gchar* sec = (gchar*) streaming[i];

        if (xmms_cfg_read_int(cfgfile, sec, "http_buffer_size", &ffmpeg_cfg.http_buffer_size))
        {
            xmms_cfg_read_int(cfgfile, sec, "http_prebuffer", &ffmpeg_cfg.http_prebuffer);
            xmms_cfg_read_boolean(cfgfile, sec, "save_http_stream", &ffmpeg_cfg.save_http_stream);
            ffmpeg_cfg_read_string(cfgfile, sec, "save_http_path", &ffmpeg_cfg.save_http_path);
            xmms_cfg_read_boolean(cfgfile, sec, "use_proxy", &ffmpeg_cfg.use_proxy);
            ffmpeg_cfg_read_string(cfgfile, sec, "proxy_host", &ffmpeg_cfg.proxy_host);
            xmms_cfg_read_int(cfgfile, sec, "proxy_port", &ffmpeg_cfg.proxy_port);
            xmms_cfg_read_boolean(cfgfile, sec, "proxy_use_auth", &ffmpeg_cfg.proxy_use_auth);
            ffmpeg_cfg_read_string(cfgfile, sec, "proxy_user", &ffmpeg_cfg.proxy_user);
            ffmpeg_cfg_read_string(cfgfile, sec, "proxy_pass", &ffmpeg_cfg.proxy_pass);
            xmms_cfg_read_boolean(cfgfile, sec, "cast_title_streaming", &ffmpeg_cfg.icy_titles);
            break;
        }
    }
}

void ffmpeg_read_config(void)
{
    ConfigFile* cfgfile;
    gint        mode   = FFMPEG_REPLAYGAIN_TRACK;
    gint        detect = FFMPEG_DETECT_EXTENSION;
    gchar*      preamp = NULL;

    ffmpeg_cfg.title_override    = FALSE;
    ffmpeg_cfg.title_format      = NULL;
    ffmpeg_cfg.replaygain        = FALSE;
    ffmpeg_cfg.replaygain_mode   = FFMPEG_REPLAYGAIN_TRACK;
    ffmpeg_cfg.replaygain_preamp = 0.0;
    ffmpeg_cfg.prevent_clipping  = TRUE;
    ffmpeg_cfg.dither            = TRUE;
    ffmpeg_cfg.detect_by         = FFMPEG_DETECT_EXTENSION;
    ffmpeg_cfg.http_buffer_size  = 128;
    ffmpeg_cfg.http_prebuffer    = 25;
    ffmpeg_cfg.icy_titles        = TRUE;
    ffmpeg_cfg.use_proxy         = FALSE;
    ffmpeg_cfg.proxy_host        = NULL;
    ffmpeg_cfg.proxy_port        = 8080;
    ffmpeg_cfg.proxy_use_auth    = FALSE;
    ffmpeg_cfg.proxy_user        = NULL;
    ffmpeg_cfg.proxy_pass        = NULL;
    ffmpeg_cfg.save_http_stream  = FALSE;
    ffmpeg_cfg.save_http_path    = NULL;
    ffmpeg_cfg.ca_file           = NULL;

    if ((cfgfile = xmms_cfg_open_default_file()) != NULL)
    {
        gint saved;

        /* detect_by is always saved: never saved, take the old plugins' settings */
        if (!xmms_cfg_read_int(cfgfile, "FFMPEG", "detect_by", &saved))
        {
            ffmpeg_migrate_config(cfgfile, &mode, &preamp);
        }

        xmms_cfg_read_boolean(cfgfile, "FFMPEG", "title_override", &ffmpeg_cfg.title_override);
        ffmpeg_cfg_read_string(cfgfile, "FFMPEG", "title_format", &ffmpeg_cfg.title_format);
        xmms_cfg_read_boolean(cfgfile, "FFMPEG", "replaygain", &ffmpeg_cfg.replaygain);
        xmms_cfg_read_int(cfgfile, "FFMPEG", "replaygain_mode", &mode);
        ffmpeg_cfg_read_string(cfgfile, "FFMPEG", "replaygain_preamp", &preamp);
        xmms_cfg_read_boolean(cfgfile, "FFMPEG", "prevent_clipping", &ffmpeg_cfg.prevent_clipping);
        xmms_cfg_read_boolean(cfgfile, "FFMPEG", "dither", &ffmpeg_cfg.dither);
        xmms_cfg_read_int(cfgfile, "FFMPEG", "detect_by", &detect);
        xmms_cfg_read_int(cfgfile, "FFMPEG", "http_buffer_size", &ffmpeg_cfg.http_buffer_size);
        xmms_cfg_read_int(cfgfile, "FFMPEG", "http_prebuffer", &ffmpeg_cfg.http_prebuffer);
        xmms_cfg_read_boolean(cfgfile, "FFMPEG", "icy_titles", &ffmpeg_cfg.icy_titles);
        xmms_cfg_read_boolean(cfgfile, "FFMPEG", "use_proxy", &ffmpeg_cfg.use_proxy);
        ffmpeg_cfg_read_string(cfgfile, "FFMPEG", "proxy_host", &ffmpeg_cfg.proxy_host);
        xmms_cfg_read_int(cfgfile, "FFMPEG", "proxy_port", &ffmpeg_cfg.proxy_port);
        xmms_cfg_read_boolean(cfgfile, "FFMPEG", "proxy_use_auth", &ffmpeg_cfg.proxy_use_auth);
        ffmpeg_cfg_read_string(cfgfile, "FFMPEG", "proxy_user", &ffmpeg_cfg.proxy_user);
        ffmpeg_cfg_read_string(cfgfile, "FFMPEG", "proxy_pass", &ffmpeg_cfg.proxy_pass);
        xmms_cfg_read_boolean(cfgfile, "FFMPEG", "save_http_stream", &ffmpeg_cfg.save_http_stream);
        ffmpeg_cfg_read_string(cfgfile, "FFMPEG", "save_http_path", &ffmpeg_cfg.save_http_path);
        ffmpeg_cfg_read_string(cfgfile, "FFMPEG", "ca_file", &ffmpeg_cfg.ca_file);
        xmms_cfg_free(cfgfile);
    }

    ffmpeg_cfg.http_buffer_size = CLAMP(ffmpeg_cfg.http_buffer_size, 4, 4096);
    ffmpeg_cfg.http_prebuffer   = CLAMP(ffmpeg_cfg.http_prebuffer, 0, 90);
    ffmpeg_cfg.proxy_port       = CLAMP(ffmpeg_cfg.proxy_port, 1, 65535);

    if (!ffmpeg_cfg.proxy_host)
    {
        ffmpeg_cfg.proxy_host = g_strdup("localhost");
    }

    if (!ffmpeg_cfg.save_http_path)
    {
        ffmpeg_cfg.save_http_path = g_strdup(g_get_home_dir());
    }

    if (!ffmpeg_cfg.title_format)
    {
        ffmpeg_cfg.title_format = g_strdup(FFMPEG_DEFAULT_TITLE_FORMAT);
    }

    ffmpeg_cfg.detect_by = detect == FFMPEG_DETECT_CONTENT ? FFMPEG_DETECT_CONTENT :
                           detect == FFMPEG_DETECT_BOTH ? FFMPEG_DETECT_BOTH :
                           FFMPEG_DETECT_EXTENSION;

    ffmpeg_cfg.replaygain_mode = mode == FFMPEG_REPLAYGAIN_ALBUM ?
                                 FFMPEG_REPLAYGAIN_ALBUM : FFMPEG_REPLAYGAIN_TRACK;

    if (preamp)
    {
        ffmpeg_cfg.replaygain_preamp = CLAMP(g_ascii_strtod(preamp, NULL), -15.0, 15.0);

        if (!isfinite(ffmpeg_cfg.replaygain_preamp))
        {
            ffmpeg_cfg.replaygain_preamp = 0.0;
        }

        g_free(preamp);
    }
}

static void ffmpeg_save_config(void)
{
    ConfigFile* cfgfile;
    gchar       preamp[G_ASCII_DTOSTR_BUF_SIZE];

    if ((cfgfile = xmms_cfg_open_default_file()) == NULL)
    {
        cfgfile = xmms_cfg_new();
    }

    g_ascii_dtostr(preamp, sizeof(preamp), ffmpeg_cfg.replaygain_preamp);

    xmms_cfg_write_boolean(cfgfile, "FFMPEG", "title_override", ffmpeg_cfg.title_override);
    xmms_cfg_write_string(cfgfile, "FFMPEG", "title_format", ffmpeg_cfg.title_format);
    xmms_cfg_write_boolean(cfgfile, "FFMPEG", "replaygain", ffmpeg_cfg.replaygain);
    xmms_cfg_write_int(cfgfile, "FFMPEG", "replaygain_mode", ffmpeg_cfg.replaygain_mode);
    xmms_cfg_write_string(cfgfile, "FFMPEG", "replaygain_preamp", preamp);
    xmms_cfg_write_boolean(cfgfile, "FFMPEG", "prevent_clipping", ffmpeg_cfg.prevent_clipping);
    xmms_cfg_write_boolean(cfgfile, "FFMPEG", "dither", ffmpeg_cfg.dither);
    xmms_cfg_write_int(cfgfile, "FFMPEG", "detect_by", ffmpeg_cfg.detect_by);
    xmms_cfg_write_int(cfgfile, "FFMPEG", "http_buffer_size", ffmpeg_cfg.http_buffer_size);
    xmms_cfg_write_int(cfgfile, "FFMPEG", "http_prebuffer", ffmpeg_cfg.http_prebuffer);
    xmms_cfg_write_boolean(cfgfile, "FFMPEG", "icy_titles", ffmpeg_cfg.icy_titles);
    xmms_cfg_write_boolean(cfgfile, "FFMPEG", "use_proxy", ffmpeg_cfg.use_proxy);
    xmms_cfg_write_string(cfgfile, "FFMPEG", "proxy_host", ffmpeg_cfg.proxy_host);
    xmms_cfg_write_int(cfgfile, "FFMPEG", "proxy_port", ffmpeg_cfg.proxy_port);
    xmms_cfg_write_boolean(cfgfile, "FFMPEG", "proxy_use_auth", ffmpeg_cfg.proxy_use_auth);
    xmms_cfg_write_string(cfgfile, "FFMPEG", "proxy_user",
                          ffmpeg_cfg.proxy_user ? ffmpeg_cfg.proxy_user : "");
    xmms_cfg_write_string(cfgfile, "FFMPEG", "proxy_pass",
                          ffmpeg_cfg.proxy_pass ? ffmpeg_cfg.proxy_pass : "");
    xmms_cfg_write_boolean(cfgfile, "FFMPEG", "save_http_stream", ffmpeg_cfg.save_http_stream);
    xmms_cfg_write_string(cfgfile, "FFMPEG", "save_http_path", ffmpeg_cfg.save_http_path);
    xmms_cfg_write_default_file(cfgfile);
    xmms_cfg_free(cfgfile);
}

/* ------------------------------------------------------------------ */
/* About box                                                          */

void ffmpeg_about(void)
{
    static GtkWidget* dialog;
    gchar*            text;

    if (dialog != NULL)
    {
        return;
    }

    text = g_strdup_printf(
        _("XMMS FFmpeg driver\n\n"
          "Plays the audio formats of FFmpeg (libavformat %s, libavcodec %s)\n"
          "that the other input plugins don't handle: AAC, ALAC, AC-3, Opus,\n"
          "Musepack, Monkey's Audio, WMA, RealAudio, VQF, WavPack and more.\n\n"
          "This program is free software; you can redistribute it and/or modify\n"
          "it under the terms of the GNU General Public License as published by\n"
          "the Free Software Foundation; either version 2 of the License, or\n"
          "(at your option) any later version.\n"
          "Author: Eric Koldeweij (eric@no-sense.net)"),
        AV_STRINGIFY(LIBAVFORMAT_VERSION), AV_STRINGIFY(LIBAVCODEC_VERSION));
    dialog = xmms_show_message(_("About FFmpeg Input Plugin"), text, _("Ok"), FALSE, NULL, NULL);
    g_free(text);
    g_signal_connect(G_OBJECT(dialog), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), &dialog);
}

/* ------------------------------------------------------------------ */
/* Configuration dialog                                               */

static GtkWidget* configure_win;
static GtkWidget* title_override_check, * title_format_entry, * title_box;
static GtkWidget* rg_check, * rg_track_radio, * rg_album_radio, * rg_preamp_spin;
static GtkWidget* rg_clipping_check, * rg_box;
static GtkWidget* dither_check;
static GtkWidget* detect_content_radio, * detect_extension_radio, * detect_both_radio;
static GtkWidget* buffer_spin, * prebuffer_spin, * icy_check;
static GtkWidget* proxy_check, * proxy_box, * proxy_host_entry, * proxy_port_spin;
static GtkWidget* proxy_auth_check, * proxy_auth_box, * proxy_user_entry, * proxy_pass_entry;
static GtkWidget* save_check, * save_box, * save_path_chooser;

static void title_override_toggled(GtkToggleButton* button, gpointer data)
{
    (void) data;

    gtk_widget_set_sensitive(title_box, gtk_toggle_button_get_active(button));
}

static void replaygain_toggled(GtkToggleButton* button, gpointer data)
{
    (void) data;

    gtk_widget_set_sensitive(rg_box, gtk_toggle_button_get_active(button));
}

static void sensitive_toggled(GtkToggleButton* button, gpointer box)
{
    gtk_widget_set_sensitive(GTK_WIDGET(box), gtk_toggle_button_get_active(button));
}

static void set_string(gchar** value, GtkWidget* entry)
{
    g_free(*value);
    *value = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));
}

static void configure_ok_cb(GtkWidget* w, gpointer data)
{
    gchar* path;

    (void) w;
    (void) data;

    ffmpeg_cfg.title_override  = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(title_override_check));
    g_free(ffmpeg_cfg.title_format);
    ffmpeg_cfg.title_format    = g_strdup(gtk_entry_get_text(GTK_ENTRY(title_format_entry)));

    ffmpeg_cfg.replaygain      = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(rg_check));
    ffmpeg_cfg.replaygain_mode =
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(rg_album_radio)) ?
        FFMPEG_REPLAYGAIN_ALBUM : FFMPEG_REPLAYGAIN_TRACK;
    ffmpeg_cfg.replaygain_preamp = gtk_spin_button_get_value(GTK_SPIN_BUTTON(rg_preamp_spin));
    ffmpeg_cfg.prevent_clipping  = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(rg_clipping_check));

    ffmpeg_cfg.dither            = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(dither_check));

    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(detect_content_radio)))
    {
        ffmpeg_cfg.detect_by = FFMPEG_DETECT_CONTENT;
    }
    else if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(detect_both_radio)))
    {
        ffmpeg_cfg.detect_by = FFMPEG_DETECT_BOTH;
    }
    else
    {
        ffmpeg_cfg.detect_by = FFMPEG_DETECT_EXTENSION;
    }

    ffmpeg_cfg.http_buffer_size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(buffer_spin));
    ffmpeg_cfg.http_prebuffer   = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(prebuffer_spin));
    ffmpeg_cfg.icy_titles       = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(icy_check));
    ffmpeg_cfg.use_proxy        = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(proxy_check));
    set_string(&ffmpeg_cfg.proxy_host, proxy_host_entry);
    ffmpeg_cfg.proxy_port       = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(proxy_port_spin));
    ffmpeg_cfg.proxy_use_auth   = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(proxy_auth_check));
    set_string(&ffmpeg_cfg.proxy_user, proxy_user_entry);
    set_string(&ffmpeg_cfg.proxy_pass, proxy_pass_entry);
    ffmpeg_cfg.save_http_stream = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(save_check));

    if ((path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(save_path_chooser))) != NULL)
    {
        g_free(ffmpeg_cfg.save_http_path);
        ffmpeg_cfg.save_http_path = path;
    }

    ffmpeg_save_config();
    gtk_widget_destroy(configure_win);
}

static GtkWidget* add_frame(GtkWidget* vbox, const gchar* title)
{
    GtkWidget* frame, * box;

    frame = gtk_frame_new(title);
    gtk_box_pack_start(GTK_BOX(vbox), frame, FALSE, FALSE, 0);
    box   = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_container_set_border_width(GTK_CONTAINER(box), 5);
    gtk_container_add(GTK_CONTAINER(frame), box);
    return box;
}

/* Label and widget in a row of a grid */
static void grid_row(GtkWidget* grid, int row, const gchar* text, GtkWidget* widget)
{
    GtkWidget* label = gtk_label_new(text);

    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), widget, 1, row, 1, 1);
}

static GtkWidget* new_grid(GtkWidget* box)
{
    GtkWidget* grid = gtk_grid_new();

    gtk_grid_set_row_spacing(GTK_GRID(grid), 5);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 5);
    gtk_box_pack_start(GTK_BOX(box), grid, FALSE, FALSE, 0);
    return grid;
}

static GtkWidget* streaming_page(void)
{
    GtkWidget* page, * box, * grid;

    page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_set_border_width(GTK_CONTAINER(page), 5);

    /* Buffering */
    box         = add_frame(page, _("Buffering:"));
    grid        = new_grid(box);
    buffer_spin = gtk_spin_button_new_with_range(4, 4096, 4);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(buffer_spin), ffmpeg_cfg.http_buffer_size);
    grid_row(grid, 0, _("Buffer size (kb):"), buffer_spin);
    prebuffer_spin = gtk_spin_button_new_with_range(0, 90, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(prebuffer_spin), ffmpeg_cfg.http_prebuffer);
    grid_row(grid, 1, _("Pre-buffer (percent):"), prebuffer_spin);

    /* Proxy */
    box         = add_frame(page, _("Proxy:"));
    proxy_check = gtk_check_button_new_with_label(_("Use proxy"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(proxy_check), ffmpeg_cfg.use_proxy);
    gtk_box_pack_start(GTK_BOX(box), proxy_check, FALSE, FALSE, 0);

    proxy_box        = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_box_pack_start(GTK_BOX(box), proxy_box, FALSE, FALSE, 0);
    grid             = new_grid(proxy_box);
    proxy_host_entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(proxy_host_entry), ffmpeg_cfg.proxy_host);
    gtk_widget_set_hexpand(proxy_host_entry, TRUE);
    grid_row(grid, 0, _("Host:"), proxy_host_entry);
    proxy_port_spin = gtk_spin_button_new_with_range(1, 65535, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(proxy_port_spin), ffmpeg_cfg.proxy_port);
    gtk_widget_set_halign(proxy_port_spin, GTK_ALIGN_START);
    grid_row(grid, 1, _("Port:"), proxy_port_spin);

    proxy_auth_check = gtk_check_button_new_with_label(_("Use authentication"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(proxy_auth_check), ffmpeg_cfg.proxy_use_auth);
    gtk_box_pack_start(GTK_BOX(proxy_box), proxy_auth_check, FALSE, FALSE, 0);

    proxy_auth_box   = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_box_pack_start(GTK_BOX(proxy_box), proxy_auth_box, FALSE, FALSE, 0);
    grid             = new_grid(proxy_auth_box);
    proxy_user_entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(proxy_user_entry), ffmpeg_cfg.proxy_user ? ffmpeg_cfg.proxy_user : "");
    gtk_widget_set_hexpand(proxy_user_entry, TRUE);
    grid_row(grid, 0, _("Username:"), proxy_user_entry);
    proxy_pass_entry = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(proxy_pass_entry), FALSE);
    gtk_entry_set_text(GTK_ENTRY(proxy_pass_entry), ffmpeg_cfg.proxy_pass ? ffmpeg_cfg.proxy_pass : "");
    grid_row(grid, 1, _("Password:"), proxy_pass_entry);

    g_signal_connect(G_OBJECT(proxy_check), "toggled", G_CALLBACK(sensitive_toggled), proxy_box);
    g_signal_connect(G_OBJECT(proxy_auth_check), "toggled", G_CALLBACK(sensitive_toggled),
                     proxy_auth_box);
    gtk_widget_set_sensitive(proxy_box, ffmpeg_cfg.use_proxy);
    gtk_widget_set_sensitive(proxy_auth_box, ffmpeg_cfg.proxy_use_auth);

    /* Saving */
    box        = add_frame(page, _("Save stream to disk:"));
    save_check = gtk_check_button_new_with_label(_("Save stream to disk"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(save_check), ffmpeg_cfg.save_http_stream);
    gtk_widget_set_tooltip_text(save_check,
                                _("The stream is saved as received, named after the "
                                  "station or the URL, with the extension of its "
                                  "format"));
    gtk_box_pack_start(GTK_BOX(box), save_check, FALSE, FALSE, 0);
    save_box          = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_box_pack_start(GTK_BOX(box), save_box, FALSE, FALSE, 0);
    grid              = new_grid(save_box);
    save_path_chooser = gtk_file_chooser_button_new(_("Select directory"),
                                                    GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
    gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(save_path_chooser), ffmpeg_cfg.save_http_path);
    gtk_widget_set_hexpand(save_path_chooser, TRUE);
    grid_row(grid, 0, _("Path:"), save_path_chooser);
    g_signal_connect(G_OBJECT(save_check), "toggled", G_CALLBACK(sensitive_toggled), save_box);
    gtk_widget_set_sensitive(save_box, ffmpeg_cfg.save_http_stream);

    /* Titles */
    box       = add_frame(page, _("Stream titles:"));
    icy_check = gtk_check_button_new_with_label(_("Show SHOUTcast/Icecast stream titles"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(icy_check), ffmpeg_cfg.icy_titles);
    gtk_box_pack_start(GTK_BOX(box), icy_check, FALSE, FALSE, 0);

    return page;
}

void ffmpeg_configure(void)
{
    GtkWidget*     vbox, * page, * notebook, * box, * grid, * label, * hbox, * bbox, * ok, * cancel;
    GtkAdjustment* adj;

    if (configure_win)
    {
        gtk_window_present(GTK_WINDOW(configure_win));
        return;
    }

    configure_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(configure_win), _("FFmpeg Configuration"));
    gtk_window_set_resizable(GTK_WINDOW(configure_win), FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(configure_win), 10);
    g_signal_connect(G_OBJECT(configure_win), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), &configure_win);

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_add(GTK_CONTAINER(configure_win), vbox);

    notebook = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(vbox), notebook, TRUE, TRUE, 0);
    page     = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_set_border_width(GTK_CONTAINER(page), 5);
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), page, gtk_label_new(_("General")));
    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), streaming_page(), gtk_label_new(_("Streaming")));

    /* Title */
    box                  = add_frame(page, _("Title:"));
    title_override_check = gtk_check_button_new_with_label(_("Override generic titles"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(title_override_check), ffmpeg_cfg.title_override);
    g_signal_connect(G_OBJECT(title_override_check), "toggled",
                     G_CALLBACK(title_override_toggled), NULL);
    gtk_box_pack_start(GTK_BOX(box), title_override_check, FALSE, FALSE, 0);

    title_box          = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_box_pack_start(GTK_BOX(box), title_box, FALSE, FALSE, 0);
    hbox               = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_box_pack_start(GTK_BOX(title_box), hbox, FALSE, FALSE, 0);
    label              = gtk_label_new(_("Title format:"));
    gtk_box_pack_start(GTK_BOX(hbox), label, FALSE, FALSE, 0);
    title_format_entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(title_format_entry), ffmpeg_cfg.title_format);
    gtk_box_pack_start(GTK_BOX(hbox), title_format_entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(title_box), xmms_titlestring_descriptions("pafFetnygdc", 2),
                       FALSE, FALSE, 0);
    gtk_widget_set_sensitive(title_box, ffmpeg_cfg.title_override);

    /* ReplayGain */
    box      = add_frame(page, _("ReplayGain:"));
    rg_check = gtk_check_button_new_with_label(_("Use ReplayGain information from the tags"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(rg_check), ffmpeg_cfg.replaygain);
    gtk_widget_set_tooltip_text(rg_check,
                                _("REPLAYGAIN_* tags, Opus R128 gain tags and the "
                                  "gain fields in Musepack headers"));
    g_signal_connect(G_OBJECT(rg_check), "toggled", G_CALLBACK(replaygain_toggled), NULL);
    gtk_box_pack_start(GTK_BOX(box), rg_check, FALSE, FALSE, 0);

    rg_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_box_pack_start(GTK_BOX(box), rg_box, FALSE, FALSE, 0);
    grid   = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 5);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 5);
    gtk_box_pack_start(GTK_BOX(rg_box), grid, FALSE, FALSE, 0);

    label = gtk_label_new(_("Gain:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 0, 1, 1);
    rg_track_radio = gtk_radio_button_new_with_label(NULL, _("Track"));
    rg_album_radio = gtk_radio_button_new_with_label_from_widget(GTK_RADIO_BUTTON(rg_track_radio),
                                                                 _("Album"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ffmpeg_cfg.replaygain_mode == FFMPEG_REPLAYGAIN_ALBUM ?
                                                   rg_album_radio : rg_track_radio), TRUE);
    gtk_widget_set_tooltip_text(rg_track_radio,
                                _("Falls back to the album gain if a file has no track gain"));
    gtk_widget_set_tooltip_text(rg_album_radio,
                                _("Falls back to the track gain if a file has no album gain"));
    hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_pack_start(GTK_BOX(hbox), rg_track_radio, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hbox), rg_album_radio, FALSE, FALSE, 0);
    gtk_grid_attach(GTK_GRID(grid), hbox, 1, 0, 1, 1);

    label = gtk_label_new(_("Preamp (dB):"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 1, 1, 1);
    adj            = gtk_adjustment_new(ffmpeg_cfg.replaygain_preamp, -15.0, 15.0, 0.5, 3.0, 0);
    rg_preamp_spin = gtk_spin_button_new(adj, 0.5, 1);
    gtk_widget_set_tooltip_text(rg_preamp_spin,
                                _("Added to the ReplayGain value; files without "
                                  "ReplayGain tags are not changed"));
    gtk_widget_set_halign(rg_preamp_spin, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), rg_preamp_spin, 1, 1, 1, 1);

    rg_clipping_check = gtk_check_button_new_with_label(_("Prevent clipping (uses the peak tags)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(rg_clipping_check), ffmpeg_cfg.prevent_clipping);
    gtk_box_pack_start(GTK_BOX(rg_box), rg_clipping_check, FALSE, FALSE, 0);
    gtk_widget_set_sensitive(rg_box, ffmpeg_cfg.replaygain);

    /* Output */
    box          = add_frame(page, _("Output:"));
    dither_check = gtk_check_button_new_with_label(_("Dither after ReplayGain and equalizer"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(dither_check), ffmpeg_cfg.dither);
    gtk_widget_set_tooltip_text(dither_check,
                                _("Lossless files are played at their own bit depth, "
                                  "lossy files at 24 bit.  When ReplayGain or the "
                                  "equalizer change the samples, they are dithered "
                                  "instead of rounded."));
    gtk_box_pack_start(GTK_BOX(box), dither_check, FALSE, FALSE, 0);

    /* File type detection */
    box                    = add_frame(page, _("Detect file type by:"));
    detect_content_radio   = gtk_radio_button_new_with_label(NULL, _("Content"));
    detect_extension_radio = gtk_radio_button_new_with_label_from_widget(
        GTK_RADIO_BUTTON(detect_content_radio), _("Extension"));
    detect_both_radio      = gtk_radio_button_new_with_label_from_widget(
        GTK_RADIO_BUTTON(detect_content_radio), _("Extension and content"));
    gtk_widget_set_tooltip_text(detect_content_radio,
                                _("Open every file added to the playlist and let "
                                  "FFmpeg look for an audio stream.  Finds files with "
                                  "any name, but adding large directories is slow.  "
                                  "WAV and module files are then played by FFmpeg "
                                  "too."));
    gtk_widget_set_tooltip_text(detect_both_radio,
                                _("Files with a known extension are accepted by name, "
                                  "all other files are opened and checked."));

    switch (ffmpeg_cfg.detect_by)
    {
    case FFMPEG_DETECT_CONTENT:
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(detect_content_radio), TRUE);
        break;
    case FFMPEG_DETECT_BOTH:
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(detect_both_radio), TRUE);
        break;
    case FFMPEG_DETECT_EXTENSION:
    default:
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(detect_extension_radio), TRUE);
        break;
    }

    gtk_box_pack_start(GTK_BOX(box), detect_content_radio, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), detect_extension_radio, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), detect_both_radio, FALSE, FALSE, 0);

    /* Buttons */
    bbox = gtk_button_box_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bbox), 5);
    gtk_box_pack_start(GTK_BOX(vbox), bbox, FALSE, FALSE, 0);

    ok = gtk_button_new_with_label(_("Ok"));
    g_signal_connect(G_OBJECT(ok), "clicked", G_CALLBACK(configure_ok_cb), NULL);
    gtk_widget_set_can_default(ok, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), ok, TRUE, TRUE, 0);

    cancel = gtk_button_new_with_label(_("Cancel"));
    g_signal_connect_swapped(G_OBJECT(cancel), "clicked",
                             G_CALLBACK(gtk_widget_destroy), configure_win);
    gtk_widget_set_can_default(cancel, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), cancel, TRUE, TRUE, 0);

    gtk_widget_grab_default(ok);
    gtk_widget_show_all(configure_win);
}
