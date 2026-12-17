/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2003  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
 *  Copyright (C) 1999-2004  Haavard Kvaalen
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public Licensse as published by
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
#include "xmms.h"

#include <gdk/gdkx.h>
#include <gdk/gdk.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <getopt.h>
#include <signal.h>
#include <ctype.h>
#ifdef HAVE_SCHED_H
#include <sched.h>
#elif defined HAVE_SYS_SCHED_H
#include <sys/sched.h>
#endif
#include "libxmms/configfile.h"
#include "libxmms/xmmsctrl.h"
#include "libxmms/util.h"
#include "libxmms/dirbrowser.h"
#ifdef HAVE_MPRIS
#include "mpris.h"
#endif
#include "xmms_mini.xpm"

GtkWidget*       mainwin, * mainwin_url_window = NULL, * mainwin_dir_browser = NULL;
GtkWidget*       mainwin_jtt = NULL, * mainwin_jtf = NULL;
GtkApplication*  xmms_app;
GMenuModel*      mainwin_options_menu, * mainwin_songname_menu, * mainwin_vis_menu;
GMenuModel*      mainwin_general_menu;
cairo_surface_t* mainwin_bg = NULL;
XmmsGC*          mainwin_gc;

gboolean         mainwin_focus  = FALSE;
gboolean         setting_volume = FALSE;
gint             mainwin_timeout_tag;

PButton*         mainwin_menubtn, * mainwin_minimize, * mainwin_shade, * mainwin_close;
PButton*         mainwin_rew, * mainwin_play, * mainwin_pause, * mainwin_stop, * mainwin_fwd,
       * mainwin_eject;
SButton*         mainwin_srew, * mainwin_splay, * mainwin_spause, * mainwin_sstop,
       * mainwin_sfwd, * mainwin_seject, * mainwin_about;
TButton*         mainwin_shuffle, * mainwin_repeat, * mainwin_eq, * mainwin_pl;
TextBox*         mainwin_info, * mainwin_rate_text, * mainwin_freq_text, * mainwin_stime_min,
       * mainwin_stime_sec;
MenuRow*         mainwin_menurow;
HSlider*         mainwin_volume, * mainwin_balance, * mainwin_position, * mainwin_sposition = NULL;
MonoStereo*      mainwin_monostereo;
PlayStatus*      mainwin_playstatus;
Number*          mainwin_minus_num, * mainwin_10min_num, * mainwin_min_num, * mainwin_10sec_num,
      * mainwin_sec_num;
Vis*             mainwin_vis;
SVis*            mainwin_svis;

GList*           mainwin_wlist     = NULL;
GList*           disabled_iplugins = NULL;

GList*           dock_window_list  = NULL;

static int       bitrate = 0, frequency = 0, numchannels = 0;

#ifndef __SANITIZE_ADDRESS__
static gchar* segvmsg = NULL;
#endif

Config          cfg;

static gboolean mainwin_force_redraw     = FALSE;
static gchar*   mainwin_title_text       = NULL;
static gboolean mainwin_info_text_locked = FALSE;

/* For x11r5 session management */
static char**          restart_argv;
static int             restart_argc;

Vis*                   active_vis;
static gint            balance;
gboolean               pposition_broken = FALSE;
static pthread_mutex_t title_mutex      = PTHREAD_MUTEX_INITIALIZER;

extern gchar*          plugin_dir_list[];

enum
{
    VOLSET_STARTUP, VOLSET_UPDATE, VOLUME_ADJUSTED, VOLUME_SET
};

void read_volume(gint when);

const GtkTargetEntry _xmms_drop_types[] =
{
    {"text/plain",    0, XMMS_DROP_PLAINTEXT },
    {"text/uri-list", 0, XMMS_DROP_URLENCODED},
    {"STRING",        0, XMMS_DROP_STRING    }
};

void        mainwin_volume_motioncb(gint pos);
static void set_timer_mode_menu_cb(TimerMode mode);

static void make_xmms_dir(void)
{
    gchar* filename;

    /* Private: the config may contain passwords (e.g. the proxy password) */
    filename = g_strconcat(g_get_home_dir(), "/.xmms", NULL);
    mkdir(filename, S_IRWXU);
    g_free(filename);
    filename = g_strconcat(g_get_home_dir(), "/.xmms/Skins", NULL);
    mkdir(filename, S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH);
    g_free(filename);
    filename = g_strconcat(g_get_home_dir(), "/.xmms/Plugins", NULL);
    mkdir(filename, S_IRWXU | S_IRGRP | S_IXGRP | S_IROTH | S_IXOTH);
    g_free(filename);
}

static void read_config(void)
{
    ConfigFile* cfgfile;
    gchar*      filename;
    gint        i, length;

    memset(&cfg, 0, sizeof(Config));
    cfg.autoscroll               = TRUE;
    cfg.player_x                 = 20;
    cfg.player_y                 = 20;
    cfg.always_on_top            = FALSE;
    cfg.sticky                   = FALSE;
    cfg.always_show_cb           = TRUE;
    cfg.convert_underscore       = TRUE;
    cfg.convert_twenty           = TRUE;
    cfg.show_numbers_in_pl       = TRUE;
    cfg.snap_windows             = TRUE;
    cfg.save_window_position     = TRUE;
    cfg.dim_titlebar             = TRUE;
    cfg.get_info_on_load         = FALSE;
    cfg.get_info_on_demand       = TRUE;
    cfg.eq_doublesize_linked     = TRUE;
    cfg.player_visible           = TRUE;
    cfg.no_playlist_advance      = FALSE;
    cfg.smooth_title_scroll      = TRUE;
    cfg.random_skin_on_play      = FALSE;
    cfg.mainwin_use_xfont        = FALSE;
    cfg.use_pl_metadata          = TRUE;

    cfg.playlist_x               = 295;
    cfg.playlist_y               = 20;
    cfg.playlist_width           = 300;
    cfg.playlist_height          = 232;
    cfg.playlist_transparent     = FALSE;
    cfg.mpris                    = TRUE;

    cfg.filesel_path             = NULL;
    cfg.playlist_path            = NULL;

    cfg.equalizer_x              = 20;
    cfg.equalizer_y              = 136;

    cfg.snap_distance            = 10;
    cfg.pause_between_songs_time = 2;

    cfg.vis_type                 = VIS_ANALYZER;
    cfg.analyzer_mode            = ANALYZER_NORMAL;
    cfg.analyzer_type            = ANALYZER_BARS;
    cfg.analyzer_peaks           = TRUE;
    cfg.scope_mode               = SCOPE_DOT;
    cfg.vu_mode                  = VU_SMOOTH;
    cfg.vis_refresh              = REFRESH_FULL;
    cfg.analyzer_falloff         = FALLOFF_FAST;
    cfg.peaks_falloff            = FALLOFF_SLOW;
    cfg.disabled_iplugins        = NULL;
    cfg.enabled_gplugins         = NULL;
    cfg.mouse_change             = 8;

    cfg.gentitle_format          = NULL;

    filename                     = g_strconcat(g_get_home_dir(), "/.xmms/config", NULL);
    cfgfile                      = xmms_cfg_open_file(filename);

    if (cfgfile)
    {
        xmms_cfg_read_boolean(cfgfile, "xmms", "allow_multiple_instances", &cfg.allow_multiple_instances);
        xmms_cfg_read_boolean(cfgfile, "xmms", "use_realtime", &cfg.use_realtime);
        xmms_cfg_read_boolean(cfgfile, "xmms", "always_show_cb", &cfg.always_show_cb);
        xmms_cfg_read_boolean(cfgfile, "xmms", "convert_underscore", &cfg.convert_underscore);
        xmms_cfg_read_boolean(cfgfile, "xmms", "convert_%20", &cfg.convert_twenty);
        xmms_cfg_read_boolean(cfgfile, "xmms", "show_numbers_in_pl", &cfg.show_numbers_in_pl);
        xmms_cfg_read_boolean(cfgfile, "xmms", "snap_windows", &cfg.snap_windows);
        xmms_cfg_read_boolean(cfgfile, "xmms", "save_window_positions", &cfg.save_window_position);
        xmms_cfg_read_boolean(cfgfile, "xmms", "dim_titlebar", &cfg.dim_titlebar);
        xmms_cfg_read_boolean(cfgfile, "xmms", "get_info_on_load", &cfg.get_info_on_load);
        xmms_cfg_read_boolean(cfgfile, "xmms", "get_info_on_demand", &cfg.get_info_on_demand);
        xmms_cfg_read_boolean(cfgfile, "xmms", "eq_doublesize_linked", &cfg.eq_doublesize_linked);
        xmms_cfg_read_boolean(cfgfile, "xmms", "no_playlist_advance", &cfg.no_playlist_advance);
        xmms_cfg_read_boolean(cfgfile, "xmms", "sort_jump_to_file", &cfg.sort_jump_to_file);
        xmms_cfg_read_boolean(cfgfile, "xmms", "use_pl_metadata", &cfg.use_pl_metadata);
        xmms_cfg_read_boolean(cfgfile, "xmms", "smooth_title_scroll", &cfg.smooth_title_scroll);
        xmms_cfg_read_boolean(cfgfile, "xmms", "use_backslash_as_dir_delimiter", &cfg.use_backslash_as_dir_delimiter);
        xmms_cfg_read_int(cfgfile, "xmms", "player_x", &cfg.player_x);
        xmms_cfg_read_int(cfgfile, "xmms", "player_y", &cfg.player_y);
        xmms_cfg_read_boolean(cfgfile, "xmms", "player_shaded", &cfg.player_shaded);
        xmms_cfg_read_boolean(cfgfile, "xmms", "player_visible", &cfg.player_visible);
        xmms_cfg_read_boolean(cfgfile, "xmms", "shuffle", &cfg.shuffle);
        xmms_cfg_read_boolean(cfgfile, "xmms", "repeat", &cfg.repeat);
        xmms_cfg_read_boolean(cfgfile, "xmms", "doublesize", &cfg.doublesize);
        xmms_cfg_read_boolean(cfgfile, "xmms", "autoscroll_songname", &cfg.autoscroll);
        xmms_cfg_read_int(cfgfile, "xmms", "timer_mode", &cfg.timer_mode);
        xmms_cfg_read_int(cfgfile, "xmms", "vis_type", &cfg.vis_type);
        xmms_cfg_read_int(cfgfile, "xmms", "analyzer_mode", &cfg.analyzer_mode);
        xmms_cfg_read_int(cfgfile, "xmms", "analyzer_type", &cfg.analyzer_type);
        xmms_cfg_read_boolean(cfgfile, "xmms", "analyzer_peaks", &cfg.analyzer_peaks);
        xmms_cfg_read_int(cfgfile, "xmms", "scope_mode", &cfg.scope_mode);
        xmms_cfg_read_int(cfgfile, "xmms", "vu_mode", &cfg.vu_mode);
        xmms_cfg_read_int(cfgfile, "xmms", "vis_refresh_rate", &cfg.vis_refresh);
        xmms_cfg_read_int(cfgfile, "xmms", "analyzer_falloff", &cfg.analyzer_falloff);
        xmms_cfg_read_int(cfgfile, "xmms", "peaks_falloff", &cfg.peaks_falloff);
        xmms_cfg_read_int(cfgfile, "xmms", "playlist_x", &cfg.playlist_x);
        xmms_cfg_read_int(cfgfile, "xmms", "playlist_y", &cfg.playlist_y);
        xmms_cfg_read_int(cfgfile, "xmms", "playlist_width", &cfg.playlist_width);
        xmms_cfg_read_int(cfgfile, "xmms", "playlist_height", &cfg.playlist_height);
        xmms_cfg_read_boolean(cfgfile, "xmms", "playlist_shaded", &cfg.playlist_shaded);
        xmms_cfg_read_boolean(cfgfile, "xmms", "playlist_visible", &cfg.playlist_visible);
        xmms_cfg_read_boolean(cfgfile, "xmms", "playlist_transparent", &cfg.playlist_transparent);
        xmms_cfg_read_boolean(cfgfile, "xmms", "mpris", &cfg.mpris);
        xmms_cfg_read_string(cfgfile, "xmms", "playlist_font", &cfg.playlist_font);
        xmms_cfg_read_boolean(cfgfile, "xmms", "use_fontsets", &cfg.use_fontsets);
        xmms_cfg_read_boolean(cfgfile, "xmms", "mainwin_use_xfont", &cfg.mainwin_use_xfont);
        xmms_cfg_read_string(cfgfile, "xmms", "mainwin_font", &cfg.mainwin_font);
        xmms_cfg_read_int(cfgfile, "xmms", "playlist_position", &cfg.playlist_position);
        xmms_cfg_read_int(cfgfile, "xmms", "equalizer_x", &cfg.equalizer_x);
        xmms_cfg_read_int(cfgfile, "xmms", "equalizer_y", &cfg.equalizer_y);
        xmms_cfg_read_int(cfgfile, "xmms", "snap_distance", &cfg.snap_distance);
        xmms_cfg_read_boolean(cfgfile, "xmms", "equalizer_visible", &cfg.equalizer_visible);
        xmms_cfg_read_boolean(cfgfile, "xmms", "equalizer_active", &cfg.equalizer_active);
        xmms_cfg_read_boolean(cfgfile, "xmms", "equalizer_shaded", &cfg.equalizer_shaded);
        xmms_cfg_read_boolean(cfgfile, "xmms", "equalizer_autoload", &cfg.equalizer_autoload);
        xmms_cfg_read_boolean(cfgfile, "xmms", "easy_move", &cfg.easy_move);
        xmms_cfg_read_float(cfgfile, "xmms", "equalizer_preamp", &cfg.equalizer_preamp);

        for (i = 0; i < 10; i++)
        {
            gchar eqtext[18];

            sprintf(eqtext, "equalizer_band%d", i);
            xmms_cfg_read_float(cfgfile, "xmms", eqtext, &cfg.equalizer_bands[i]);
        }

        xmms_cfg_read_string(cfgfile, "xmms", "eqpreset_default_file", &cfg.eqpreset_default_file);
        xmms_cfg_read_string(cfgfile, "xmms", "eqpreset_extension", &cfg.eqpreset_extension);
        xmms_cfg_read_string(cfgfile, "xmms", "skin", &cfg.skin);
        xmms_cfg_read_string(cfgfile, "xmms", "output_plugin", &cfg.outputplugin);
        xmms_cfg_read_string(cfgfile, "xmms", "enabled_gplugins", &cfg.enabled_gplugins);
        xmms_cfg_read_string(cfgfile, "xmms", "enabled_vplugins", &cfg.enabled_vplugins);
        xmms_cfg_read_string(cfgfile, "xmms", "enabled_eplugins", &cfg.enabled_eplugins);
        xmms_cfg_read_string(cfgfile, "xmms", "filesel_path", &cfg.filesel_path);
        xmms_cfg_read_string(cfgfile, "xmms", "playlist_path", &cfg.playlist_path);
        xmms_cfg_read_string(cfgfile, "xmms", "disabled_iplugins", &cfg.disabled_iplugins);
        xmms_cfg_read_boolean(cfgfile, "xmms", "use_eplugins", &cfg.use_eplugins);
        xmms_cfg_read_boolean(cfgfile, "xmms", "always_on_top", &cfg.always_on_top);
        xmms_cfg_read_boolean(cfgfile, "xmms", "sticky", &cfg.sticky);
        xmms_cfg_read_boolean(cfgfile, "xmms", "random_skin_on_play", &cfg.random_skin_on_play);
        xmms_cfg_read_boolean(cfgfile, "xmms", "pause_between_songs", &cfg.pause_between_songs);
        xmms_cfg_read_int(cfgfile, "xmms", "pause_between_songs_time", &cfg.pause_between_songs_time);
        xmms_cfg_read_int(cfgfile, "xmms", "mouse_wheel_change", &cfg.mouse_change);
        xmms_cfg_read_boolean(cfgfile, "xmms", "show_wm_decorations", &cfg.show_wm_decorations);

        /* sanitize some values */
        cfg.pause_between_songs_time = CLAMP(cfg.pause_between_songs_time, 0, 1000);

        if (xmms_cfg_read_int(cfgfile, "xmms", "url_history_length", &length))
        {
            for (i = 1; i <= length; i++)
            {
                gchar str[19], * temp;

                g_snprintf(str, 19, "url_history%d", i);

                if (xmms_cfg_read_string(cfgfile, "xmms", str, &temp))
                {
                    cfg.url_history = g_list_append(cfg.url_history, temp);
                }
            }
        }

        xmms_cfg_read_string(cfgfile, "xmms", "generic_title_format", &cfg.gentitle_format);

        xmms_cfg_free(cfgfile);
    }

    if (cfg.playlist_font && strlen(cfg.playlist_font) == 0)
    {
        g_free(cfg.playlist_font);
        cfg.playlist_font = NULL;
    }

    if (cfg.mainwin_font && strlen(cfg.mainwin_font) == 0)
    {
        g_free(cfg.mainwin_font);
        cfg.mainwin_font = NULL;
    }

    if (cfg.playlist_font == NULL)
    {
        cfg.playlist_font = g_strdup("Sans Bold 7.5");
    }

    if (cfg.mainwin_font == NULL)
    {
        cfg.mainwin_font = g_strdup("Sans 6");
    }

    if (cfg.gentitle_format == NULL)
    {
        cfg.gentitle_format = g_strdup("%p - %t");
    }

    if (cfg.outputplugin == NULL)
    {
#ifdef HAVE_OSS
        cfg.outputplugin = g_strdup_printf("%s/%s/libOSS.so", PLUGIN_DIR, plugin_dir_list[0]);
#elif defined(sun)
        cfg.outputplugin = g_strdup_printf("%s/%s/libSolaris.so", PLUGIN_DIR, plugin_dir_list[0]);
#else
        /*
         * FIXME: This implisitly means the output plugin that is first
         * in the alphabet will be used (usually the disk writer plugin)
         */
        cfg.outputplugin = g_strdup("");
#endif
    }

    if (cfg.eqpreset_default_file == NULL)
    {
        cfg.eqpreset_default_file = g_strdup("dir_default.preset");
    }

    if (cfg.eqpreset_extension == NULL)
    {
        cfg.eqpreset_extension = g_strdup("preset");
    }

    g_free(filename);
}

void save_config(void)
{
    GList*      d_iplist, * node;
    gchar*      temp;
    gchar*      filename, * str;
    gint        i;
    ConfigFile* cfgfile;

    if (cfg.disabled_iplugins)
    {
        g_free(cfg.disabled_iplugins);
    }

    if (disabled_iplugins && (g_list_length(disabled_iplugins) > 0))
    {
        d_iplist              = disabled_iplugins;
        cfg.disabled_iplugins = g_strdup(g_basename(((InputPlugin*) d_iplist->data)->filename));
        d_iplist              = d_iplist->next;

        while (d_iplist != NULL)
        {
            temp                  = cfg.disabled_iplugins;
            cfg.disabled_iplugins = g_strconcat(temp, ",", g_basename(((InputPlugin*) d_iplist->data)->filename), NULL);
            g_free(temp);
            d_iplist              = d_iplist->next;
        }
    }
    else
    {
        cfg.disabled_iplugins = g_strdup("");
    }

    filename = g_strconcat(g_get_home_dir(), "/.xmms/config", NULL);
    cfgfile  = xmms_cfg_open_file(filename);

    if (!cfgfile)
    {
        cfgfile = xmms_cfg_new();
    }

    xmms_cfg_write_boolean(cfgfile, "xmms", "allow_multiple_instances", cfg.allow_multiple_instances);
    xmms_cfg_write_boolean(cfgfile, "xmms", "use_realtime", cfg.use_realtime);
    xmms_cfg_write_boolean(cfgfile, "xmms", "always_show_cb", cfg.always_show_cb);
    xmms_cfg_write_boolean(cfgfile, "xmms", "convert_underscore", cfg.convert_underscore);
    xmms_cfg_write_boolean(cfgfile, "xmms", "convert_%20", cfg.convert_twenty);
    xmms_cfg_write_boolean(cfgfile, "xmms", "show_numbers_in_pl", cfg.show_numbers_in_pl);
    xmms_cfg_write_boolean(cfgfile, "xmms", "snap_windows", cfg.snap_windows);
    xmms_cfg_write_boolean(cfgfile, "xmms", "save_window_positions", cfg.save_window_position);
    xmms_cfg_write_boolean(cfgfile, "xmms", "dim_titlebar", cfg.dim_titlebar);
    xmms_cfg_write_boolean(cfgfile, "xmms", "use_pl_metadata", cfg.use_pl_metadata);
    xmms_cfg_write_boolean(cfgfile, "xmms", "get_info_on_load", cfg.get_info_on_load);
    xmms_cfg_write_boolean(cfgfile, "xmms", "get_info_on_demand", cfg.get_info_on_demand);
    xmms_cfg_write_boolean(cfgfile, "xmms", "eq_doublesize_linked", cfg.eq_doublesize_linked);
    xmms_cfg_write_boolean(cfgfile, "xmms", "no_playlist_advance", cfg.no_playlist_advance);
    xmms_cfg_write_boolean(cfgfile, "xmms", "sort_jump_to_file", cfg.sort_jump_to_file);
    xmms_cfg_write_boolean(cfgfile, "xmms", "smooth_title_scroll", cfg.smooth_title_scroll);
    xmms_cfg_write_boolean(cfgfile, "xmms", "use_backslash_as_dir_delimiter", cfg.use_backslash_as_dir_delimiter);
    /*  dock_get_widget_pos(mainwin, &cfg.player_x, &cfg.player_y); */
    xmms_cfg_write_int(cfgfile, "xmms", "player_x", cfg.player_x);
    xmms_cfg_write_int(cfgfile, "xmms", "player_y", cfg.player_y);
    xmms_cfg_write_boolean(cfgfile, "xmms", "player_shaded", cfg.player_shaded);
    xmms_cfg_write_boolean(cfgfile, "xmms", "player_visible", cfg.player_visible);
    xmms_cfg_write_boolean(cfgfile, "xmms", "shuffle", mainwin_shuffle->tb_selected);
    xmms_cfg_write_boolean(cfgfile, "xmms", "repeat", mainwin_repeat->tb_selected);
    xmms_cfg_write_boolean(cfgfile, "xmms", "doublesize", cfg.doublesize);
    xmms_cfg_write_boolean(cfgfile, "xmms", "autoscroll_songname", cfg.autoscroll);
    xmms_cfg_write_int(cfgfile, "xmms", "timer_mode", cfg.timer_mode);
    xmms_cfg_write_int(cfgfile, "xmms", "vis_type", cfg.vis_type);
    xmms_cfg_write_int(cfgfile, "xmms", "analyzer_mode", cfg.analyzer_mode);
    xmms_cfg_write_int(cfgfile, "xmms", "analyzer_type", cfg.analyzer_type);
    xmms_cfg_write_boolean(cfgfile, "xmms", "analyzer_peaks", cfg.analyzer_peaks);
    xmms_cfg_write_int(cfgfile, "xmms", "scope_mode", cfg.scope_mode);
    xmms_cfg_write_int(cfgfile, "xmms", "vu_mode", cfg.vu_mode);
    xmms_cfg_write_int(cfgfile, "xmms", "vis_refresh_rate", cfg.vis_refresh);
    xmms_cfg_write_int(cfgfile, "xmms", "analyzer_falloff", cfg.analyzer_falloff);
    xmms_cfg_write_int(cfgfile, "xmms", "peaks_falloff", cfg.peaks_falloff);
    /*  dock_get_widget_pos(playlistwin, &cfg.playlist_x, &cfg.playlist_y); */
    xmms_cfg_write_int(cfgfile, "xmms", "playlist_x", cfg.playlist_x);
    xmms_cfg_write_int(cfgfile, "xmms", "playlist_y", cfg.playlist_y);
    xmms_cfg_write_int(cfgfile, "xmms", "playlist_width", cfg.playlist_width);
    xmms_cfg_write_int(cfgfile, "xmms", "playlist_height", cfg.playlist_height);
    xmms_cfg_write_boolean(cfgfile, "xmms", "playlist_shaded", cfg.playlist_shaded);
    xmms_cfg_write_boolean(cfgfile, "xmms", "playlist_visible", cfg.playlist_visible);
    xmms_cfg_write_boolean(cfgfile, "xmms", "playlist_transparent", cfg.playlist_transparent);
    xmms_cfg_write_boolean(cfgfile, "xmms", "mpris", cfg.mpris);
    xmms_cfg_write_string(cfgfile, "xmms", "playlist_font", cfg.playlist_font);
    xmms_cfg_write_boolean(cfgfile, "xmms", "use_fontsets", cfg.use_fontsets);
    xmms_cfg_write_boolean(cfgfile, "xmms", "mainwin_use_xfont", cfg.mainwin_use_xfont);
    xmms_cfg_write_string(cfgfile, "xmms", "mainwin_font", cfg.mainwin_font);
    xmms_cfg_write_int(cfgfile, "xmms", "playlist_position", get_playlist_position());
    /*  dock_get_widget_pos(equalizerwin, &cfg.equalizer_x, &cfg.equalizer_y); */
    xmms_cfg_write_int(cfgfile, "xmms", "equalizer_x", cfg.equalizer_x);
    xmms_cfg_write_int(cfgfile, "xmms", "equalizer_y", cfg.equalizer_y);
    xmms_cfg_write_int(cfgfile, "xmms", "snap_distance", cfg.snap_distance);
    xmms_cfg_write_boolean(cfgfile, "xmms", "equalizer_visible", cfg.equalizer_visible);
    xmms_cfg_write_boolean(cfgfile, "xmms", "equalizer_shaded", cfg.equalizer_shaded);
    xmms_cfg_write_boolean(cfgfile, "xmms", "equalizer_active", cfg.equalizer_active);
    xmms_cfg_write_boolean(cfgfile, "xmms", "equalizer_autoload", cfg.equalizer_autoload);
    xmms_cfg_write_boolean(cfgfile, "xmms", "easy_move", cfg.easy_move);
    xmms_cfg_write_boolean(cfgfile, "xmms", "use_eplugins", cfg.use_eplugins);
    xmms_cfg_write_boolean(cfgfile, "xmms", "always_on_top", cfg.always_on_top);
    xmms_cfg_write_boolean(cfgfile, "xmms", "sticky", cfg.sticky);
    xmms_cfg_write_float(cfgfile, "xmms", "equalizer_preamp", cfg.equalizer_preamp);
    xmms_cfg_write_boolean(cfgfile, "xmms", "random_skin_on_play", cfg.random_skin_on_play);
    xmms_cfg_write_boolean(cfgfile, "xmms", "pause_between_songs", cfg.pause_between_songs);
    xmms_cfg_write_int(cfgfile, "xmms", "pause_between_songs_time", cfg.pause_between_songs_time);
    xmms_cfg_write_int(cfgfile, "xmms", "mouse_wheel_change", cfg.mouse_change);
    xmms_cfg_write_boolean(cfgfile, "xmms", "show_wm_decorations", cfg.show_wm_decorations);
    xmms_cfg_write_string(cfgfile, "xmms", "eqpreset_default_file", cfg.eqpreset_default_file);
    xmms_cfg_write_string(cfgfile, "xmms", "eqpreset_extension", cfg.eqpreset_extension);

    for (i = 0; i < 10; i++)
    {
        str = g_strdup_printf("equalizer_band%d", i);
        xmms_cfg_write_float(cfgfile, "xmms", str, cfg.equalizer_bands[i]);
        g_free(str);
    }

    if (skin->path)
    {
        xmms_cfg_write_string(cfgfile, "xmms", "skin", skin->path);
    }
    else
    {
        xmms_cfg_remove_key(cfgfile, "xmms", "skin");
    }

    if (get_current_output_plugin())
    {
        xmms_cfg_write_string(cfgfile, "xmms", "output_plugin", get_current_output_plugin()->filename);
    }
    else
    {
        xmms_cfg_remove_key(cfgfile, "xmms", "output_plugin");
    }

    str = general_stringify_enabled_list();

    if (str)
    {
        xmms_cfg_write_string(cfgfile, "xmms", "enabled_gplugins", str);
        g_free(str);
    }
    else
    {
        xmms_cfg_remove_key(cfgfile, "xmms", "enabled_gplugins");
    }

    str = vis_stringify_enabled_list();

    if (str)
    {
        xmms_cfg_write_string(cfgfile, "xmms", "enabled_vplugins", str);
        g_free(str);
    }
    else
    {
        xmms_cfg_remove_key(cfgfile, "xmms", "enabled_vplugins");
    }

    str = effect_stringify_enabled_list();

    if (str)
    {
        xmms_cfg_write_string(cfgfile, "xmms", "enabled_eplugins", str);
        g_free(str);
    }
    else
    {
        xmms_cfg_remove_key(cfgfile, "xmms", "enabled_eplugins");
    }

    xmms_cfg_write_string(cfgfile, "xmms", "disabled_iplugins", cfg.disabled_iplugins);

    if (cfg.filesel_path)
    {
        xmms_cfg_write_string(cfgfile, "xmms", "filesel_path", cfg.filesel_path);
    }

    if (cfg.playlist_path)
    {
        xmms_cfg_write_string(cfgfile, "xmms", "playlist_path", cfg.playlist_path);
    }

    xmms_cfg_write_int(cfgfile, "xmms", "url_history_length", g_list_length(cfg.url_history));

    for (node = cfg.url_history, i = 1; node; node = g_list_next(node), i++)
    {
        str = g_strdup_printf("url_history%d", i);
        xmms_cfg_write_string(cfgfile, "xmms", str, node->data);
        g_free(str);
    }

    xmms_cfg_write_string(cfgfile, "xmms", "generic_title_format", cfg.gentitle_format);

    xmms_cfg_write_file(cfgfile, filename);
    xmms_cfg_free(cfgfile);

    g_free(filename);
    filename = g_strconcat(g_get_home_dir(), "/.xmms/xmms.m3u", NULL);
    playlist_save(filename, FALSE);
    g_free(filename);
}

gchar* xmms_get_gentitle_format(void)
{
    return cfg.gentitle_format;
}

void mainwin_set_always_on_top(gboolean always)
{
    mainwin_menurow->mr_always_selected = always;
    util_action_set_active("always-on-top", mainwin_menurow->mr_always_selected);
}

void mainwin_set_shape_mask(void)
{
    if (!cfg.player_visible || cfg.show_wm_decorations)
    {
        return;
    }

    gtk_widget_shape_combine_region(mainwin, skin_get_mask(SKIN_MASK_MAIN, cfg.doublesize, cfg.player_shaded));
}

void set_doublesize(gboolean ds)
{
    gint height;

    cfg.doublesize = ds;

    if (cfg.player_shaded)
    {
        height = 14;
    }
    else
    {
        height = 116;
    }

    mainwin_set_shape_mask();

    if (cfg.doublesize)
    {
        dock_resize(dock_window_list, mainwin, 550, height * 2);
    }
    else
    {
        dock_resize(dock_window_list, mainwin, 275, height);
    }

    draw_main_window(TRUE);
    vis_set_doublesize(mainwin_vis, ds);

    if (cfg.eq_doublesize_linked)
    {
        equalizerwin_set_doublesize(ds);
    }
}

void mainwin_set_shade(gboolean shaded)
{
    util_action_set_active("shade", shaded);
}

void mainwin_set_shade_menu_cb(gboolean shaded)
{
    cfg.player_shaded = shaded;

    mainwin_set_shape_mask();

    if (shaded)
    {
        dock_shade(dock_window_list, mainwin, 14 * (cfg.doublesize + 1));

        show_widget(mainwin_svis);
        vis_clear_data(mainwin_vis);

        show_widget(mainwin_srew);
        show_widget(mainwin_splay);
        show_widget(mainwin_spause);
        show_widget(mainwin_sstop);
        show_widget(mainwin_sfwd);
        show_widget(mainwin_seject);

        show_widget(mainwin_stime_min);
        show_widget(mainwin_stime_sec);

        if (get_input_playing() && playlist_get_current_length() != -1)
        {
            show_widget(mainwin_sposition);
        }

        mainwin_shade->pb_ny = mainwin_shade->pb_py = 27;
    }
    else
    {
        dock_shade(dock_window_list, mainwin, 116 * (cfg.doublesize + 1));

        hide_widget(mainwin_svis);
        svis_clear_data(mainwin_svis);

        hide_widget(mainwin_srew);
        hide_widget(mainwin_splay);
        hide_widget(mainwin_spause);
        hide_widget(mainwin_sstop);
        hide_widget(mainwin_sfwd);
        hide_widget(mainwin_seject);

        hide_widget(mainwin_stime_min);
        hide_widget(mainwin_stime_sec);
        hide_widget(mainwin_sposition);

        mainwin_shade->pb_ny = mainwin_shade->pb_py = 18;
    }

    draw_main_window(TRUE);
}

enum
{
    MAINWIN_VIS_ACTIVE_MAINWIN, MAINWIN_VIS_ACTIVE_PLAYLISTWIN
};

void mainwin_vis_set_active_vis(gint new_vis)
{
    switch (new_vis)
    {
    case MAINWIN_VIS_ACTIVE_MAINWIN:
        playlistwin_vis_disable();
        active_vis = mainwin_vis;
        break;
    case MAINWIN_VIS_ACTIVE_PLAYLISTWIN:
        playlistwin_vis_enable();
        active_vis = playlistwin_vis;
        break;
    }
}

void mainwin_vis_set_refresh(RefreshRate rate)
{
    cfg.vis_refresh = rate;
}

void mainwin_vis_set_afalloff(FalloffSpeed speed)
{
    cfg.analyzer_falloff = speed;
}

void mainwin_vis_set_pfalloff(FalloffSpeed speed)
{
    cfg.peaks_falloff = speed;
}

void mainwin_vis_set_analyzer_mode(AnalyzerMode mode)
{
    cfg.analyzer_mode = mode;
}

void mainwin_vis_set_analyzer_type(AnalyzerType mode)
{
    cfg.analyzer_type = mode;
}

void mainwin_vis_set_type(VisType mode)
{
    g_action_group_change_action_state(G_ACTION_GROUP(xmms_app), "vis-mode",
                                       g_variant_new_int32(mode));
}

static void mainwin_vis_set_type_menu_cb(VisType mode)
{
    cfg.vis_type = mode;

    if (mode == VIS_OFF)
    {
        if (cfg.player_shaded && cfg.player_visible)
        {
            svis_clear(mainwin_svis);
        }
        else
        {
            vis_clear(active_vis);
        }
    }

    if (mode == VIS_ANALYZER)
    {
        vis_clear_data(active_vis);
        svis_clear_data(mainwin_svis);
    }
}

void mainwin_menubtn_cb(void)
{
    gint x, y;
    dock_get_widget_pos(mainwin, &x, &y);
    util_menu_popup(mainwin_general_menu, x + 6 * (1 + cfg.doublesize),
                    y + 14 * (1 + cfg.doublesize), 1, GDK_CURRENT_TIME);
}

void mainwin_minimize_cb(void)
{
    if (!gtk_widget_get_realized(mainwin))
    {
        return;
    }

    gtk_window_iconify(GTK_WINDOW(mainwin));
}

void mainwin_shade_toggle(void)
{
    mainwin_set_shade(!cfg.player_shaded);
}

void mainwin_quit_cb(void)
{
    input_stop();
    gtk_widget_hide(equalizerwin);
    gtk_widget_hide(playlistwin);
    gtk_widget_hide(mainwin);
    gdk_flush();
    util_dump_menu_rc();
    g_source_remove(mainwin_timeout_tag);
    util_set_cursor(NULL);
    save_config();
#ifdef HAVE_MPRIS
    mpris_set_enabled(FALSE);
#endif
    cleanup_ctrlsocket();
    playlist_add_stop_thread();
    playlist_stop_get_info_thread();
    playlist_clear();
    cleanup_plugins();
    sm_cleanup();
    exit(0);
}

void mainwin_destroy(GtkWidget* widget, gpointer data)
{
    (void) widget;
    (void) data;
    mainwin_quit_cb();
}

void draw_mainwin_titlebar(int focus)
{
    if (focus || !cfg.dim_titlebar)
    {
        skin_draw_pixmap(mainwin_bg, mainwin_gc, SKIN_TITLEBAR,
                         27, 29 * cfg.player_shaded, 0, 0, 275, 14);
    }
    else
    {
        skin_draw_pixmap(mainwin_bg, mainwin_gc, SKIN_TITLEBAR,
                         27, (27 * cfg.player_shaded) + 15, 0, 0, 275, 14);
    }
}

void draw_main_window(gboolean force)
{
    GList*   wl;
    Widget*  w;
    gboolean redraw;

    if (!cfg.player_visible)
    {
        return;
    }

    lock_widget_list(mainwin_wlist);

    if (force)
    {
        skin_draw_pixmap(mainwin_bg, mainwin_gc, SKIN_MAIN,
                         0, 0, 0, 0, 275, cfg.player_shaded ? 14 : 116);
        draw_mainwin_titlebar(mainwin_focus);
        draw_widget_list(mainwin_wlist, &redraw, TRUE);
    }
    else
    {
        draw_widget_list(mainwin_wlist, &redraw, FALSE);
    }

    if (redraw || force)
    {
        /*
         * The widgets have drawn into the 1x backing surface;
         * invalidate the changed parts of the window so that
         * mainwin_draw() paints them (scaled in doublesize mode).
         */
        if (force)
        {
            gtk_widget_queue_draw(mainwin);
        }
        else
        {
            for (wl = mainwin_wlist; wl; wl = wl->next)
            {
                w = (Widget*) wl->data;

                if (w->redraw && w->visible)
                {
                    xmms_window_invalidate(mainwin, w->x, w->y, w->width, w->height, cfg.doublesize);
                    w->redraw = FALSE;
                }
            }
        }
    }

    unlock_widget_list(mainwin_wlist);
}

static gboolean mainwin_draw(GtkWidget* widget, cairo_t* cr, gpointer data)
{
    (void) widget;
    (void) data;
    xmms_paint_surface(cr, mainwin_bg, cfg.doublesize);
    return TRUE;
}

void mainwin_set_info_text(void)
{
    gchar* text;

    if (mainwin_info_text_locked)
    {
        return;
    }

    if ((text = input_get_info_text()) != NULL)
    {
        textbox_set_text(mainwin_info, text);
        g_free(text);
    }
    else if ((text = playlist_get_info_text()) != NULL)
    {
        textbox_set_text(mainwin_info, text);
        g_free(text);
    }
    else
    {
        text = g_strdup_printf("%s %s", PACKAGE, VERSION);
        textbox_set_text(mainwin_info, text);
        g_free(text);
    }
}

void mainwin_lock_info_text(gchar* text)
{
    mainwin_info_text_locked = TRUE;
    textbox_set_text(mainwin_info, text);
}

void mainwin_release_info_text(void)
{
    mainwin_info_text_locked = FALSE;
    mainwin_set_info_text();
}

void mainwin_set_song_info(int rate, int freq, int nch)
{
    char* tmp;

    bitrate     = rate;
    frequency   = freq;
    numchannels = nch;

    tmp         = playlist_get_info_text();

    pthread_mutex_lock(&title_mutex);
    g_free(mainwin_title_text);

    if (tmp != NULL)
    {
        mainwin_title_text = g_strdup_printf("XMMS - %s", tmp);
        g_free(tmp);
    }
    else
    {
        mainwin_title_text = g_strdup("XMMS");
    }

    pthread_mutex_unlock(&title_mutex);
}

void mainwin_get_song_info(int* rate, int* freq, int* nch)
{
    *rate = bitrate;
    *freq = frequency;
    *nch  = numchannels;
}

static void mainwin_update_song_info(void)
{
    char text[10];

    if (bitrate != -1)
    {
        int rate = bitrate / 1000;

        if (rate < 1000)
        {
            sprintf(text, "%3d", rate);
            textbox_set_text(mainwin_rate_text, text);
        }
        else
        {
            rate /= 100;
            sprintf(text, "%2dH", rate);
            textbox_set_text(mainwin_rate_text, text);
        }
    }
    else
    {
        textbox_set_text(mainwin_rate_text, "VBR");
    }

    sprintf(text, "%2d", frequency / 1000);
    textbox_set_text(mainwin_freq_text, text);
    monostereo_set_num_channels(mainwin_monostereo, numchannels);

    show_widget(mainwin_minus_num);
    show_widget(mainwin_10min_num);
    show_widget(mainwin_min_num);
    show_widget(mainwin_10sec_num);
    show_widget(mainwin_sec_num);

    if (!get_input_paused())
    {
        playstatus_set_status(mainwin_playstatus, STATUS_PLAY);
    }

    if (playlist_get_current_length() != -1)
    {
        if (cfg.player_shaded)
        {
            show_widget(mainwin_sposition);
        }

        show_widget(mainwin_position);
    }
    else
    {
        hide_widget(mainwin_position);
        hide_widget(mainwin_sposition);
        mainwin_force_redraw = TRUE;
    }
}

void mainwin_clear_song_info(void)
{
    pthread_mutex_lock(&title_mutex);
    g_free(mainwin_title_text);
    mainwin_title_text = NULL;
    pthread_mutex_unlock(&title_mutex);

    bitrate                       = 0;
    frequency                     = 0;
    numchannels                   = 0;

    mainwin_position->hs_pressed  = FALSE;
    mainwin_sposition->hs_pressed = FALSE;
    textbox_set_text(mainwin_rate_text, "   ");
    textbox_set_text(mainwin_freq_text, "  ");
    monostereo_set_num_channels(mainwin_monostereo, 0);
    playstatus_set_status(mainwin_playstatus, STATUS_STOP);
    hide_widget(mainwin_minus_num);
    hide_widget(mainwin_10min_num);
    hide_widget(mainwin_min_num);
    hide_widget(mainwin_10sec_num);
    hide_widget(mainwin_sec_num);
    textbox_set_text(mainwin_stime_min, "   ");
    textbox_set_text(mainwin_stime_sec, "  ");
    hide_widget(mainwin_position);
    hide_widget(mainwin_sposition);
    playlistwin_hide_timer();
    draw_main_window(TRUE);
    vis_clear(active_vis);
    gtk_window_set_title(GTK_WINDOW(mainwin), "XMMS");
}

void mainwin_disable_seekbar(void)
{
    /*
     * We dont call draw_main_window() here so this will not
     * remove them visually.  It will only prevent us from sending
     * any seek calls to the input plugin before the input plugin
     * calls ->set_info().
     */
    hide_widget(mainwin_position);
    hide_widget(mainwin_sposition);
}

gboolean mainwin_release(GtkWidget* widget, GdkEventButton* event, gpointer callback_data)
{
    (void) callback_data;
    gdk_pointer_ungrab(GDK_CURRENT_TIME);

    /*
     * The gdk_flush() is just for making sure that the pointer really
     * gets ungrabbed before calling any button callbacks
     *
     */

    gdk_flush();

    if (dock_is_moving(mainwin))
    {
        dock_move_release(mainwin);
    }

    if (mainwin_menurow->mr_doublesize_selected)
    {
        event->x /= 2;
        event->y /= 2;
    }

    handle_release_cb(mainwin_wlist, widget, event);

    draw_main_window(FALSE);
    return TRUE;
}

gboolean mainwin_motion(GtkWidget* widget, GdkEventMotion* event, gpointer callback_data)
{
    (void) callback_data;

    if (cfg.doublesize)
    {
        event->x /= 2;
        event->y /= 2;
    }

    if (dock_is_moving(mainwin))
    {
        dock_move_motion(mainwin, event);
    }
    else
    {
        handle_motion_cb(mainwin_wlist, widget, event);
        draw_main_window(FALSE);
    }

    gdk_flush();
    return TRUE;
}

static gboolean inside_sensitive_widgets(gint x, gint y)
{
    return (inside_widget(x, y, mainwin_menubtn) || inside_widget(x, y, mainwin_minimize) ||
            inside_widget(x, y, mainwin_shade) || inside_widget(x, y, mainwin_close) ||
            inside_widget(x, y, mainwin_rew) || inside_widget(x, y, mainwin_play) ||
            inside_widget(x, y, mainwin_pause) || inside_widget(x, y, mainwin_stop) ||
            inside_widget(x, y, mainwin_fwd) || inside_widget(x, y, mainwin_eject) ||
            inside_widget(x, y, mainwin_shuffle) || inside_widget(x, y, mainwin_repeat) ||
            inside_widget(x, y, mainwin_pl) || inside_widget(x, y, mainwin_eq) ||
            inside_widget(x, y, mainwin_info) || inside_widget(x, y, mainwin_menurow) ||
            inside_widget(x, y, mainwin_volume) || inside_widget(x, y, mainwin_balance) ||
            (inside_widget(x, y, mainwin_position) && ((Widget*) mainwin_position)->visible) ||
            inside_widget(x, y, mainwin_minus_num) || inside_widget(x, y, mainwin_10min_num) ||
            inside_widget(x, y, mainwin_min_num) || inside_widget(x, y, mainwin_10sec_num) ||
            inside_widget(x, y, mainwin_sec_num) || inside_widget(x, y, mainwin_vis) ||
            inside_widget(x, y, mainwin_minimize) || inside_widget(x, y, mainwin_shade) ||
            inside_widget(x, y, mainwin_close) || inside_widget(x, y, mainwin_menubtn) ||
            inside_widget(x, y, mainwin_sposition) || inside_widget(x, y, mainwin_stime_min) ||
            inside_widget(x, y, mainwin_stime_sec) || inside_widget(x, y, mainwin_srew) ||
            inside_widget(x, y, mainwin_splay) || inside_widget(x, y, mainwin_spause) ||
            inside_widget(x, y, mainwin_sstop) || inside_widget(x, y, mainwin_sfwd) ||
            inside_widget(x, y, mainwin_seject) || inside_widget(x, y, mainwin_svis) ||
            inside_widget(x, y, mainwin_about));
}

gboolean mainwin_scroll(GtkWidget* widget, GdkEventScroll* event, gpointer callback_data)
{
    (void) widget;
    (void) callback_data;
    GdkScrollDirection direction = event->direction;

    if (direction == GDK_SCROLL_UP || direction == GDK_SCROLL_DOWN)
    {
        /* Handle mouse wheel events */
        int d = cfg.mouse_change;

        if (direction == GDK_SCROLL_DOWN)
        {
            d *= -1;
        }

        mainwin_set_volume_diff(d);
    }
    else if (direction == GDK_SCROLL_LEFT || direction == GDK_SCROLL_RIGHT)
    {
        int length = playlist_get_current_length();

        /* Horizontal scrolling seeks */
        int d = cfg.mouse_change * 1000;

        if (direction == GDK_SCROLL_LEFT)
        {
            d *= -1;
        }

        if (length != -1)
        {
            input_seek(CLAMP(input_get_time() + d, 0, length) / 1000);
        }
    }
    else
    {
        return FALSE;
    }

    return TRUE;
}

gboolean mainwin_press(GtkWidget* widget, GdkEventButton* event, gpointer callback_data)
{
    (void) callback_data;
    gboolean grab = TRUE;

    if (cfg.doublesize)
    {
        /*
         * A hack to make doublesize transparent to callbacks.
         * We should make a copy of this data instead of
         * tampering with the data we get from gtk+
         */
        event->x /= 2;
        event->y /= 2;
    }

    if (event->button == 1 && event->type == GDK_BUTTON_PRESS &&
        !inside_sensitive_widgets(event->x, event->y) &&
        (cfg.easy_move || event->y < 14))
    {
        gtk_window_present(GTK_WINDOW(mainwin));
        equalizerwin_raise();
        playlistwin_raise();
        dock_move_press(dock_window_list, mainwin, event, TRUE);
    }
    else if (event->button == 1 && event->type == GDK_2BUTTON_PRESS &&
             event->y < 14 && !inside_sensitive_widgets(event->x, event->y))
    {
        mainwin_set_shade(!cfg.player_shaded);

        if (dock_is_moving(mainwin))
        {
            dock_move_release(mainwin);
        }
    }
    else if (event->button == 1 && event->type == GDK_2BUTTON_PRESS &&
             inside_widget(event->x, event->y, mainwin_info))
    {
        playlist_fileinfo_current();
    }
    else
    {
        handle_press_cb(mainwin_wlist, widget, event);
        draw_main_window(FALSE);
    }

    if ((event->button == 1) && event->type != GDK_2BUTTON_PRESS &&
        (inside_widget(event->x, event->y, mainwin_vis) ||
         inside_widget(event->x, event->y, mainwin_svis)))
    {
        cfg.vis_type++;

        if (cfg.vis_type > VIS_OFF)
        {
            cfg.vis_type = VIS_ANALYZER;
        }

        mainwin_vis_set_type(cfg.vis_type);
    }

    if (event->button == 3)
    {
        if (inside_widget(event->x, event->y, mainwin_info))
        {
            util_menu_popup(mainwin_songname_menu,
                            event->x_root, event->y_root,
                            3, event->time);
            grab = FALSE;
        }
        else if (inside_widget(event->x, event->y, mainwin_vis) ||
                 inside_widget(event->x, event->y, mainwin_svis))
        {
            util_menu_popup(mainwin_vis_menu, event->x_root,
                            event->y_root, 3,
                            event->time);
            grab = FALSE;
        }
        else
        {
            /*
             * Pop up the main menu a few pixels down.
             * This will avoid that anything is selected
             * if one right-clicks to focus the window
             * without raising it.
             */
            util_menu_popup(mainwin_general_menu,
                            event->x_root,
                            event->y_root + 2,
                            3, event->time);
            grab = FALSE;
        }
    }

    if (event->button == 1)
    {
        if ((event->x > 35 && event->x < 100 &&
             event->y > 25 && event->y < 40) ||
            inside_widget(event->x, event->y, mainwin_stime_min) ||
            inside_widget(event->x, event->y, mainwin_stime_sec))
        {
            if (cfg.timer_mode == TIMER_ELAPSED)
            {
                set_timer_mode(TIMER_REMAINING);
            }
            else
            {
                set_timer_mode(TIMER_ELAPSED);
            }
        }
    }

    if (grab)
    {
        gdk_pointer_grab(gtk_widget_get_window(mainwin), FALSE,
                         GDK_BUTTON_MOTION_MASK |
                         GDK_BUTTON_RELEASE_MASK,
                         NULL, NULL, GDK_CURRENT_TIME);
    }

    return TRUE;
}

gboolean mainwin_focus_in(GtkWidget* widget, GdkEvent* event, gpointer callback_data)
{
    (void) widget;
    (void) event;
    (void) callback_data;
    mainwin_focus = 1;

    if (!cfg.player_visible)
    {
        if (cfg.playlist_visible)
        {
            playlistwin_raise();
        }
        else if (cfg.equalizer_visible)
        {
            equalizerwin_raise();
        }
    }

    mainwin_menubtn->pb_allow_draw  = TRUE;
    mainwin_minimize->pb_allow_draw = TRUE;
    mainwin_shade->pb_allow_draw    = TRUE;
    mainwin_close->pb_allow_draw    = TRUE;
    draw_main_window(TRUE);
    return FALSE;
}

gboolean mainwin_focus_out(GtkWidget* widget, GdkEventButton* event, gpointer callback_data)
{
    (void) widget;
    (void) event;
    (void) callback_data;
    mainwin_focus                   = 0;
    mainwin_menubtn->pb_allow_draw  = FALSE;
    mainwin_minimize->pb_allow_draw = FALSE;
    mainwin_shade->pb_allow_draw    = FALSE;
    mainwin_close->pb_allow_draw    = FALSE;
    draw_main_window(TRUE);
    return FALSE;
}

gboolean mainwin_keypress(GtkWidget* w, GdkEventKey* event, gpointer data)
{
    (void) w;
    (void) data;

    switch (event->keyval)
    {
    case GDK_KEY_AudioPlay:
        mainwin_pause_play(TRUE);
        break;
    case GDK_KEY_AudioPause:
        mainwin_pause_play(FALSE);
        break;
    case GDK_KEY_AudioStop:
        mainwin_stop_pushed();
        break;
    case GDK_KEY_AudioNext:
        playlist_next();
        break;
    case GDK_KEY_AudioPrev:
        playlist_prev();
        break;
    case GDK_KEY_Up:
    case GDK_KEY_KP_Up:
        mainwin_set_volume_diff(2);
        break;
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
        mainwin_set_volume_diff(-2);
        break;
    case GDK_KEY_Left:
    case GDK_KEY_KP_Left:
    case GDK_KEY_AudioRewind:

        if (playlist_get_current_length() != -1)
        {
            input_seek(CLAMP(input_get_time() - 5000, 0, playlist_get_current_length()) / 1000);
        }

        break;
    case GDK_KEY_Right:
    case GDK_KEY_KP_Right:
    case GDK_KEY_AudioForward:

        if (playlist_get_current_length() != -1)
        {
            input_seek(CLAMP(input_get_time() + 5000, 0, playlist_get_current_length()) / 1000);
        }

        break;
    default:
        /* Let GtkWindow handle the menu accelerators */
        return FALSE;
    }

    return TRUE;
}

void mainwin_jump_to_time_cb(GtkWidget* widget, GtkWidget* entry)
{
    (void) widget;
    guint min = 0, sec = 0, params, time;
    gchar timestr[6];

    g_strlcpy(timestr, gtk_entry_get_text(GTK_ENTRY(entry)), 6);

    params = sscanf(timestr, "%u:%u", &min, &sec);

    if (params == 2)
    {
        time = (min * 60) + sec;
    }
    else if (params == 1)
    {
        time = min;
    }
    else
    {
        return;
    }

    if (playlist_get_current_length() > -1 &&
        time <= ((guint)playlist_get_current_length() / 1000))
    {
        input_seek(time);
        gtk_widget_destroy(mainwin_jtt);
    }
}

void mainwin_jump_to_time(void)
{
    GtkWidget* vbox, * frame, * vbox_inside, * hbox_new, * hbox_total;
    GtkWidget* time_entry, * label, * bbox, * jump, * cancel;
    guint      len, tindex;
    gchar      timestr[10];

    if (!get_input_playing())
    {
        return;
    }

    mainwin_jtt = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(mainwin_jtt), _("Jump to time"));
    gtk_window_set_resizable(GTK_WINDOW(mainwin_jtt), FALSE);
    gtk_window_set_transient_for(GTK_WINDOW(mainwin_jtt), GTK_WINDOW(mainwin));
    g_signal_connect(G_OBJECT(mainwin_jtt), "destroy", G_CALLBACK(gtk_widget_destroyed), &mainwin_jtt);
    gtk_container_set_border_width(GTK_CONTAINER(mainwin_jtt), 10);

    vbox = gtk_vbox_new(FALSE, 5);
    gtk_container_add(GTK_CONTAINER(mainwin_jtt), vbox);
    gtk_widget_show(vbox);
    frame = gtk_frame_new(_("Jump to:"));
    gtk_box_pack_start(GTK_BOX(vbox), frame, TRUE, TRUE, 0);
    gtk_widget_set_size_request(frame, 250, -1);
    gtk_widget_show(frame);
    vbox_inside = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(frame), vbox_inside);
    gtk_widget_show(vbox_inside);

    hbox_new = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox_inside), hbox_new, TRUE, TRUE, 5);
    gtk_widget_show(hbox_new);
    time_entry = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(hbox_new), time_entry, FALSE, FALSE, 5);
    g_signal_connect(G_OBJECT(time_entry), "activate", G_CALLBACK(mainwin_jump_to_time_cb), time_entry);
    gtk_widget_show(time_entry);
    gtk_widget_set_size_request(time_entry, 70, -1);
    label = gtk_label_new(_("minutes:seconds"));
    gtk_box_pack_start(GTK_BOX(hbox_new), label, FALSE, FALSE, 5);
    gtk_widget_show(label);

    hbox_total = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox_inside), hbox_total, TRUE, TRUE, 5);
    gtk_widget_show(hbox_total);
    label = gtk_label_new(_("Track length:"));
    gtk_box_pack_start(GTK_BOX(hbox_total), label, FALSE, FALSE, 5);
    gtk_widget_show(label);
    len   = playlist_get_current_length() / 1000;
    g_snprintf(timestr, 10, "%u:%2.2u", len / 60, len % 60);
    label = gtk_label_new(timestr);
    gtk_box_pack_start(GTK_BOX(hbox_total), label, FALSE, FALSE, 10);
    gtk_widget_show(label);

    bbox = gtk_hbutton_box_new();
    gtk_box_pack_start(GTK_BOX(vbox), bbox, TRUE, TRUE, 0);
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bbox), 5);
    gtk_widget_show(bbox);
    jump = gtk_button_new_with_label(_("Jump"));
    gtk_widget_set_can_default(jump, TRUE);
    gtk_container_add(GTK_CONTAINER(bbox), jump);
    g_signal_connect(G_OBJECT(jump), "clicked", G_CALLBACK(mainwin_jump_to_time_cb), time_entry);
    gtk_widget_show(jump);
    cancel = gtk_button_new_with_label(_("Cancel"));
    gtk_widget_set_can_default(cancel, TRUE);
    gtk_container_add(GTK_CONTAINER(bbox), cancel);
    g_signal_connect_swapped(G_OBJECT(cancel), "clicked", G_CALLBACK(gtk_widget_destroy), G_OBJECT(mainwin_jtt));
    gtk_widget_show(cancel);

    tindex = input_get_time() / 1000;
    g_snprintf(timestr, 10, "%u:%2.2u", tindex / 60, tindex % 60);
    gtk_entry_set_text(GTK_ENTRY(time_entry), timestr);
    gtk_editable_select_region(GTK_EDITABLE(time_entry), 0, strlen(timestr));

    gtk_window_set_modal(GTK_WINDOW(mainwin_jtt), 1);
    gtk_widget_show(mainwin_jtt);
    gtk_widget_grab_focus(time_entry);
    gtk_widget_grab_default(jump);
}

/*
 * Jump to file dialog.  The list is a GtkTreeView over a
 * GtkListStore with the shown text in column 0 and the playlist
 * position in column 1.
 */

enum
{
    JTF_COLUMN_TEXT, JTF_COLUMN_POS, JTF_N_COLUMNS
};

static gint mainwin_jtf_selected_pos(GtkTreeView* view)
{
    GtkTreeModel* model;
    GtkTreeIter   iter;
    gint          pos;

    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(view), &model, &iter))
    {
        return -1;
    }

    gtk_tree_model_get(model, &iter, JTF_COLUMN_POS, &pos, -1);
    return pos;
}

static void mainwin_jtf_select_iter(GtkTreeView* view, GtkTreeIter* iter)
{
    GtkTreePath* path;

    path = gtk_tree_model_get_path(gtk_tree_view_get_model(view), iter);
    gtk_tree_view_set_cursor(view, path, NULL, FALSE);
    gtk_tree_view_scroll_to_cell(view, path, NULL, TRUE, 0.5, 0.0);
    gtk_tree_path_free(path);
}

static void mainwin_jump_to_file_real_cb(GtkTreeView* view)
{
    gint pos = mainwin_jtf_selected_pos(view);

    if (pos >= 0)
    {
        if (get_input_playing())
        {
            input_stop();
        }

        playlist_set_position(pos);
        playlist_play();
        gtk_widget_destroy(mainwin_jtf);
    }
}

static void mainwin_jtf_set_qbtn_label(GtkTreeView* view, GtkWidget* button)
{
    char* label = _("Queue");
    gint  pos   = mainwin_jtf_selected_pos(view);

    if (pos >= 0 && playlist_is_position_queued(pos))
    {
        label = _("Unqueue");
    }

    gtk_button_set_label(GTK_BUTTON(button), label);
}

static void mainwin_jump_to_file_selection_changed_cb(GtkTreeSelection* selection, gpointer cb_data)
{
    mainwin_jtf_set_qbtn_label(gtk_tree_selection_get_tree_view(selection), GTK_WIDGET(cb_data));
}

static void mainwin_jump_to_file_row_activated_cb(GtkTreeView* view, GtkTreePath* path,
                                                  GtkTreeViewColumn* column, gpointer cb_data)
{
    (void) path;
    (void) column;
    (void) cb_data;
    mainwin_jump_to_file_real_cb(view);
}

static gboolean mainwin_jump_to_file_keypress_cb(GtkWidget* widget, GdkEventKey* event, gpointer userdata)
{
    (void) widget;
    (void) userdata;

    if (event && (event->keyval == GDK_KEY_Escape))
    {
        gtk_widget_destroy(mainwin_jtf);
        return TRUE;
    }

    return FALSE;
}

static gboolean mainwin_jump_to_file_entry_keypress_cb(GtkWidget* widget, GdkEventKey* event, gpointer userdata)
{
    GtkTreeView* view = GTK_TREE_VIEW(userdata);

    if (!event)
    {
        return FALSE;
    }

    switch (event->keyval)
    {
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter:
        mainwin_jump_to_file_real_cb(view);
        return TRUE;
    case GDK_KEY_Escape:
        gtk_widget_destroy(mainwin_jtf);
        return TRUE;
    case GDK_KEY_Up:
    case GDK_KEY_Down:
    case GDK_KEY_Page_Up:
    case GDK_KEY_Page_Down:
    {
        gboolean ret;

        /* Let the list handle it, but keep the focus in the entry */
        gtk_widget_grab_focus(GTK_WIDGET(view));
        g_signal_emit_by_name(view, "key-press-event", event, &ret);
        gtk_widget_grab_focus(widget);
        gtk_editable_set_position(GTK_EDITABLE(widget), -1);
        return TRUE;
    }
    case GDK_KEY_BackSpace:
    case GDK_KEY_Delete:

        if (strlen(gtk_entry_get_text(GTK_ENTRY(widget))) == 0)
        {
            /* Optimization: Ignore delete keys if
             * the string already is empty */
            return TRUE;
        }

        break;
    }

    return FALSE;
}

static void mainwin_jump_to_file_jump_cb(GtkButton* widget, gpointer userdata)
{
    (void) widget;
    mainwin_jump_to_file_real_cb(GTK_TREE_VIEW(userdata));
}

static void mainwin_jump_to_file_queue_cb(GtkButton* widget, gpointer userdata)
{
    GtkTreeView* view = GTK_TREE_VIEW(userdata);
    gint         pos  = mainwin_jtf_selected_pos(view);

    if (pos >= 0)
    {
        playlist_queue_position(pos);
    }

    mainwin_jtf_set_qbtn_label(view, GTK_WIDGET(widget));
}

static int mainwin_jump_to_file_match(gchar* song, gchar* keys[], gint nw)
{
    gint i;

    for (i = 0; i < nw; i++)
    {
        if (!strstr(song, keys[i]))
        {
            return 0;
        }
    }

    return 1;
}

static const gchar* mainwin_jtf_description(PlaylistEntry* entry)
{
    if (entry->title)
    {
        return entry->title;
    }
    else if (strchr(entry->filename, '/'))
    {
        return strrchr(entry->filename, '/') + 1;
    }

    return entry->filename;
}

static void mainwin_jtf_append(GtkListStore* store, PlaylistEntry* entry, gint pos, GtkTreeIter* iter)
{
    gchar* utf8 = xmms_text_to_utf8(mainwin_jtf_description(entry));

    gtk_list_store_insert_with_values(store, iter, -1,
                                      JTF_COLUMN_TEXT, utf8,
                                      JTF_COLUMN_POS, pos, -1);
    g_free(utf8);
}

static void mainwin_jump_to_file_edit_cb(GtkWidget* widget, gpointer userdata)
{
    char*         key;
    GtkTreeView*  view = GTK_TREE_VIEW(userdata);
    GtkListStore* store;
    GtkTreeIter   iter;
    GList*        playlist;
    int           songnr = 0;

    char*         words[20];
    int           nw = 0, i;
    char*         ptr;

    PL_LOCK();
    playlist = get_playlist();
    key      = g_strdup(gtk_entry_get_text(GTK_ENTRY(widget)));
    store    = GTK_LIST_STORE(gtk_tree_view_get_model(view));

    /* lowercase the key string */
    g_strdown(key);

    /* Chop the key string into ' '-separeted key words */
    for (ptr = key; nw < 20; ptr = strchr(ptr, ' '))
    {
        if (!ptr)
        {
            break;
        }
        else if (*ptr == ' ')
        {
            while (*ptr == ' ')
            {
                *ptr = '\0';
                ptr++;
            }

            words[nw++] = ptr;
        }
        else
        {
            words[nw++] = ptr;
        }
    }

    gtk_list_store_clear(store);

    while (playlist)
    {
        int   match = 0;
        char* title, * filename;

        title    = ((PlaylistEntry*) playlist->data)->title;
        filename = ((PlaylistEntry*) playlist->data)->filename;

        /*
         * Optimize a little since the delay when beginning to
         * type is annoying.  We'll drop through if the key is
         * zero length, and if it is a single letter, we'll
         * take a shortcut and use strchr.  (Note that we cheat
         * and do not compare the one letter key
         * case-insensitively.)
         */
        if (nw == 0 ||                                   /* zero char key */
            (nw == 1 && words[0][0] == '\0') ||          /* zero char key */
            (nw == 1 && strlen(words[0]) == 1 &&         /* one char key */
             ((title && strchr(title, words[0][0])) ||
              strchr(filename, words[0][0]))))
        {
            match = 1;
        }
        else if (nw == 1 && strlen(words[0]) == 1)
        {
            match = 0;
        }
        else
        {
            char song[256];

            /* Cook up a lowercased string that contains
             * the filename and the (possible) title */
            for (ptr = title, i = 0; ptr && *ptr && i < 254; i++, ptr++)
            {
                song[i] = tolower((unsigned char)*ptr);
            }

            for (ptr = filename; *ptr && i < 254; i++, ptr++)
            {
                song[i] = tolower((unsigned char)*ptr);
            }

            song[i] = '\0';

            /* Compare the key words to the string - if
             * all the words match, add to the list */
            match = mainwin_jump_to_file_match(song, words, nw);
        }

        if (match)
        {
            mainwin_jtf_append(store, playlist->data, songnr, &iter);
        }

        songnr++;
        playlist = playlist->next;
    }

    PL_UNLOCK();

    if (gtk_tree_model_get_iter_first(GTK_TREE_MODEL(store), &iter))
    {
        mainwin_jtf_select_iter(view, &iter);
    }

    g_free(key);
}

static void mainwin_jump_to_file(void)
{
    GtkWidget*    vbox, * scrollwin, * view, * sep, * bbox, * jump, * queue, * cancel, * edit, * search_label, * hbox;
    GtkListStore* store;
    GtkTreeIter   iter, current;
    gboolean      have_current = FALSE;
    GList*        playlist;
    gint          row, position;

    PL_LOCK();
    playlist = get_playlist();

    if (!playlist)
    {
        PL_UNLOCK();
        return;
    }

    mainwin_jtf = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(mainwin_jtf), _("Jump to file"));
    gtk_window_set_transient_for(GTK_WINDOW(mainwin_jtf), GTK_WINDOW(mainwin));
    g_signal_connect(G_OBJECT(mainwin_jtf), "destroy", G_CALLBACK(gtk_widget_destroyed), &mainwin_jtf);
    gtk_container_set_border_width(GTK_CONTAINER(mainwin_jtf), 10);
    gtk_window_set_default_size(GTK_WINDOW(mainwin_jtf), 300, 350);

    vbox = gtk_vbox_new(FALSE, 5);
    gtk_container_add(GTK_CONTAINER(mainwin_jtf), vbox);
    gtk_widget_show(vbox);

    queue = gtk_button_new_with_label(_("Queue"));

    store = gtk_list_store_new(JTF_N_COLUMNS, G_TYPE_STRING, G_TYPE_INT);

    if (cfg.sort_jump_to_file)
    {
        gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(store), JTF_COLUMN_TEXT,
                                             GTK_SORT_ASCENDING);
    }

    view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(view), -1, _("Files"),
                                                gtk_cell_renderer_text_new(),
                                                "text", JTF_COLUMN_TEXT, NULL);
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(view), FALSE);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(view)), GTK_SELECTION_BROWSE);
    g_signal_connect(G_OBJECT(gtk_tree_view_get_selection(GTK_TREE_VIEW(view))), "changed",
                     G_CALLBACK(mainwin_jump_to_file_selection_changed_cb), queue);
    g_signal_connect(G_OBJECT(view), "row-activated", G_CALLBACK(mainwin_jump_to_file_row_activated_cb), NULL);
    g_signal_connect(G_OBJECT(view), "key_press_event", G_CALLBACK(mainwin_jump_to_file_keypress_cb), NULL);
    hbox = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 3);
    gtk_widget_show(hbox);

    search_label = gtk_label_new(_("Search: "));
    gtk_box_pack_start(GTK_BOX(hbox), search_label, FALSE, FALSE, 0);
    gtk_widget_show(search_label);

    edit = gtk_entry_new();
    gtk_editable_set_editable(GTK_EDITABLE(edit), TRUE);
    g_signal_connect(G_OBJECT(edit), "changed", G_CALLBACK(mainwin_jump_to_file_edit_cb), view);
    g_signal_connect(G_OBJECT(edit), "key_press_event", G_CALLBACK(mainwin_jump_to_file_entry_keypress_cb), view);
    gtk_box_pack_start(GTK_BOX(hbox), edit, TRUE, TRUE, 3);
    gtk_widget_show(edit);

    scrollwin = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scrollwin), view);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrollwin), GTK_POLICY_AUTOMATIC, GTK_POLICY_ALWAYS);
    gtk_box_pack_start(GTK_BOX(vbox), scrollwin, TRUE, TRUE, 0);
    gtk_widget_set_size_request(scrollwin, 330, 200);
    gtk_widget_show(view);
    gtk_widget_show(scrollwin);

    sep = gtk_hseparator_new();
    gtk_box_pack_start(GTK_BOX(vbox), sep, FALSE, FALSE, 0);
    gtk_widget_show(sep);

    bbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bbox), 5);
    gtk_box_pack_start(GTK_BOX(vbox), bbox, FALSE, FALSE, 0);

    jump = gtk_button_new_with_label(_("Jump"));
    gtk_box_pack_start(GTK_BOX(bbox), jump, FALSE, FALSE, 0);
    g_signal_connect(G_OBJECT(jump), "clicked", G_CALLBACK(mainwin_jump_to_file_jump_cb), view);
    gtk_widget_set_can_default(jump, TRUE);
    gtk_widget_show(jump);
    gtk_widget_grab_default(jump);

    gtk_box_pack_start(GTK_BOX(bbox), queue, FALSE, FALSE, 0);
    g_signal_connect(G_OBJECT(queue), "clicked", G_CALLBACK(mainwin_jump_to_file_queue_cb), view);
    gtk_widget_set_can_default(queue, TRUE);
    gtk_widget_show(queue);

    cancel = gtk_button_new_with_label(_("Close"));
    gtk_box_pack_start(GTK_BOX(bbox), cancel, FALSE, FALSE, 0);
    g_signal_connect_swapped(G_OBJECT(cancel), "clicked", G_CALLBACK(gtk_widget_destroy), G_OBJECT(mainwin_jtf));
    gtk_widget_set_can_default(cancel, TRUE);
    gtk_widget_show(cancel);
    gtk_widget_show(bbox);

    position = __get_playlist_position();

    for (row = 0; playlist; playlist = playlist->next, row++)
    {
        mainwin_jtf_append(store, playlist->data, row, &iter);

        if (row == position)
        {
            current      = iter;
            have_current = TRUE;
        }
    }

    PL_UNLOCK();

    gtk_window_set_modal(GTK_WINDOW(mainwin_jtf), 1);
    gtk_widget_show(mainwin_jtf);
    gtk_widget_grab_focus(edit);

    if (have_current)
    {
        mainwin_jtf_select_iter(GTK_TREE_VIEW(view), &current);
    }
}

static gboolean mainwin_configure(GtkWidget* window, GdkEventConfigure* event, gpointer data)
{
    (void) event;
    (void) data;

    if (!gtk_widget_get_visible(window))
    {
        return FALSE;
    }

    gdk_window_get_root_origin(gtk_widget_get_window(window),
                               &cfg.player_x, &cfg.player_y);
    return FALSE;
}

static void mainwin_drag_data_received(GtkWidget*        widget,
                                       GdkDragContext*   context,
                                       gint              x,
                                       gint              y,
                                       GtkSelectionData* selection_data,
                                       guint             info,
                                       guint             time,
                                       gpointer          user_data)
{
    (void) widget;
    (void) context;
    (void) x;
    (void) y;
    (void) info;
    (void) time;
    (void) user_data;

    if (gtk_selection_data_get_data(selection_data))
    {
        playlist_clear();
        playlist_add_url_string((gchar*) gtk_selection_data_get_data(selection_data));
        playlist_play();
    }
}

void mainwin_add_dir_handler(gchar* dir)
{
    if (cfg.filesel_path)
    {
        g_free(cfg.filesel_path);
    }

    cfg.filesel_path = g_strdup(dir);
    playlist_clear();
    playlist_add_dir(dir);
    playlist_play();
}

void mainwin_show_dirbrowser(void)
{
    if (!mainwin_dir_browser)
    {
        mainwin_dir_browser = xmms_create_dir_browser(_("Select directory to add:"),
                                                      cfg.filesel_path,
                                                      GTK_SELECTION_SINGLE,
                                                      mainwin_add_dir_handler);
        g_signal_connect(G_OBJECT(mainwin_dir_browser),
                         "destroy",
                         G_CALLBACK(gtk_widget_destroyed),
                         &mainwin_dir_browser);
        gtk_window_set_transient_for(GTK_WINDOW(mainwin_dir_browser), GTK_WINDOW(mainwin));
    }

    if (!gtk_widget_get_visible(mainwin_dir_browser))
    {
        gtk_widget_show(mainwin_dir_browser);
    }
}

void mainwin_url_ok_clicked(GtkWidget* w, GtkWidget* entry)
{
    (void) w;
    char* text = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));

    if (text && *text)
    {
        playlist_clear();
        g_strstrip(text);

        if (strstr(text, ":/") == NULL && text[0] != '/')
        {
            char* temp = g_strconcat("http://", text, NULL);
            playlist_add_url_string(temp);
            g_free(temp);
        }
        else
        {
            playlist_add_url_string(text);
        }

        playlist_play();
    }

    g_free(text);
    gtk_widget_destroy(mainwin_url_window);
}

void mainwin_url_enqueue_clicked(GtkWidget* w, GtkWidget* entry)
{
    (void) w;
    const gchar* text;

    text = gtk_entry_get_text(GTK_ENTRY(entry));

    if (text && *text)
    {
        playlist_add_url_string((gchar*) text);
    }

    gtk_widget_destroy(mainwin_url_window);
}

void mainwin_show_add_url_window(void)
{
    if (!mainwin_url_window)
    {
        mainwin_url_window = util_create_add_url_window(_("Enter location to play:"),
                                                        G_CALLBACK(mainwin_url_ok_clicked),
                                                        G_CALLBACK(mainwin_url_enqueue_clicked));
        gtk_window_set_transient_for(GTK_WINDOW(mainwin_url_window), GTK_WINDOW(mainwin));
        g_signal_connect(G_OBJECT(mainwin_url_window), "destroy", G_CALLBACK(gtk_widget_destroyed),
                         &mainwin_url_window);
        gtk_widget_show(mainwin_url_window);
    }
}

void mainwin_eject_pushed(void)
{
    static GtkWidget* filebrowser;

    if (filebrowser != NULL)
    {
        gtk_window_present(GTK_WINDOW(filebrowser));
        return;
    }

    filebrowser = util_create_filebrowser(TRUE);
    g_signal_connect(G_OBJECT(filebrowser), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), &filebrowser);
}

void mainwin_play_pushed(void)
{
    if (get_input_paused())
    {
        input_pause();
        return;
    }

    if (get_playlist_length())
    {
        playlist_play();
    }
    else
    {
        mainwin_eject_pushed();
    }
}

void mainwin_pause_play(gboolean toggle)
{
    if (get_input_playing())
    {
        if (toggle || !get_input_paused())
        {
            input_pause();
        }
    }
    else if (toggle)
    {
        mainwin_play_pushed();
    }
}

void mainwin_stop_pushed(void)
{
    mainwin_clear_song_info();
    input_stop();
}

void mainwin_shuffle_pushed(gboolean toggled)
{
    util_action_set_active("shuffle", toggled);
}

void mainwin_repeat_pushed(gboolean toggled)
{
    util_action_set_active("repeat", toggled);
}

void mainwin_pl_pushed(gboolean toggled)
{
    playlistwin_show(toggled);
}

gint mainwin_spos_frame_cb(gint pos)
{
    if (mainwin_sposition)
    {
        if (pos < 6)
        {
            mainwin_sposition->hs_knob_nx = mainwin_sposition->hs_knob_px = 17;
        }
        else if (pos < 9)
        {
            mainwin_sposition->hs_knob_nx = mainwin_sposition->hs_knob_px = 20;
        }
        else
        {
            mainwin_sposition->hs_knob_nx = mainwin_sposition->hs_knob_px = 23;
        }
    }

    return 1;
}

void mainwin_spos_motion_cb(gint pos)
{
    gint   time;
    gchar* tmp;

    pos--;

    time = ((playlist_get_current_length() / 1000) * pos) / 12;

    if (cfg.timer_mode == TIMER_REMAINING)
    {
        time = (playlist_get_current_length() / 1000) - time;
        tmp  = g_strdup_printf("-%2.2d", time / 60);
        textbox_set_text(mainwin_stime_min, tmp);
        g_free(tmp);
    }
    else
    {
        tmp = g_strdup_printf(" %2.2d", time / 60);
        textbox_set_text(mainwin_stime_min, tmp);
        g_free(tmp);
    }

    tmp = g_strdup_printf("%2.2d", time % 60);
    textbox_set_text(mainwin_stime_sec, tmp);
    g_free(tmp);
}

void mainwin_spos_release_cb(gint pos)
{
    input_seek(((playlist_get_current_length() / 1000) * (pos - 1)) / 12);
}

void mainwin_position_motioncb(gint pos)
{
    gint   length, time;
    gchar* buf;

    length = playlist_get_current_length() / 1000;
    time   = (length * pos) / 219;
    buf    = g_strdup_printf(_("SEEK TO: %d:%-2.2d/%d:%-2.2d (%d%%)"), time / 60, time % 60, length / 60, length % 60,
                             (length != 0) ? (time * 100) / length : 0);
    mainwin_lock_info_text(buf);
    g_free(buf);
}

void mainwin_position_releasecb(gint pos)
{
    int length, time;

    length = playlist_get_current_length() / 1000;
    time   = (length * pos) / 219;
    input_seek(time);
    mainwin_release_info_text();
}

gint mainwin_volume_framecb(gint pos)
{
    return (int) rint((pos / 52.0) * 28);
}

void mainwin_adjust_volume_motion(gint v)
{
    gchar* tmp;

    setting_volume = TRUE;
    tmp            = g_strdup_printf(_("VOLUME: %d%%"), v);
    mainwin_lock_info_text(tmp);
    g_free(tmp);

    if (balance < 0)
    {
        input_set_volume(v, (v * (100 - abs(balance))) / 100);
    }
    else if (balance > 0)
    {
        input_set_volume((v * (100 - abs(balance))) / 100, v);
    }
    else
    {
        input_set_volume(v, v);
    }
}

void mainwin_adjust_volume_release(void)
{
    mainwin_release_info_text();
    setting_volume = FALSE;
    read_volume(VOLUME_ADJUSTED);
}

void mainwin_adjust_balance_motion(gint b)
{
    char* tmp;
    gint  v, pvl, pvr;

    setting_volume = TRUE;
    balance        = b;
    input_get_volume(&pvl, &pvr);
    v              = MAX(pvl, pvr);

    if (b < 0)
    {
        tmp = g_strdup_printf(_("BALANCE: %d%% LEFT"), -b);
        input_set_volume(v, (int) rint(((100 + b) / 100.0) * v));
    }
    else if (b == 0)
    {
        tmp = g_strdup_printf(_("BALANCE: CENTER"));
        input_set_volume(v, v);
    }
    else     /* (b > 0) */
    {
        tmp = g_strdup_printf(_("BALANCE: %d%% RIGHT"), b);
        input_set_volume((int) rint(((100 - b) / 100.0) * v), v);
    }

    mainwin_lock_info_text(tmp);
    g_free(tmp);
}

void mainwin_adjust_balance_release(void)
{
    mainwin_release_info_text();
    setting_volume = FALSE;
    read_volume(VOLUME_ADJUSTED);
}

void mainwin_set_volume_slider(gint percent)
{
    hslider_set_position(mainwin_volume, (gint) rint((percent * 51) / 100.0));
}

void mainwin_set_balance_slider(gint percent)
{
    hslider_set_position(mainwin_balance, (gint) rint(((percent * 12) / 100.0) + 12));
}

void mainwin_volume_motioncb(gint pos)
{
    gint vol = (pos * 100) / 51;
    mainwin_adjust_volume_motion(vol);
    equalizerwin_set_volume_slider(vol);
}

void mainwin_volume_releasecb(gint pos)
{
    (void) pos;
    mainwin_adjust_volume_release();
}

gint mainwin_balance_framecb(gint pos)
{
    return ((abs(pos - 12) * 28) / 13);
}

void mainwin_balance_motioncb(gint pos)
{
    gint bal = ((pos - 12) * 100) / 12;
    mainwin_adjust_balance_motion(bal);
    equalizerwin_set_balance_slider(bal);
}

void mainwin_balance_releasecb(gint pos)
{
    (void) pos;
    mainwin_adjust_volume_release();
}

void mainwin_set_volume(gint percent)
{
    gint vol = CLAMP(percent, 0, 100);

    mainwin_adjust_volume_motion(vol);
    setting_volume = FALSE;
    mainwin_set_volume_slider(vol);
    equalizerwin_set_volume_slider(vol);
    read_volume(VOLUME_SET);
}

void mainwin_set_volume_diff(gint diff)
{
    gint vl, vr;
    input_get_volume(&vl, &vr);
    mainwin_set_volume(MAX(vl, vr) + diff);
}

void mainwin_set_balance_diff(gint diff)
{
    gint b;
    b              = CLAMP(balance + diff, -100, 100);
    mainwin_adjust_balance_motion(b);
    setting_volume = FALSE;
    mainwin_set_balance_slider(b);
    equalizerwin_set_balance_slider(b);
    read_volume(VOLUME_SET);
}

void mainwin_show(gboolean show)
{
    util_action_set_active("show-main-window", show);
}

void mainwin_real_show(void)
{
    cfg.player_visible = TRUE;

    if (cfg.player_shaded)
    {
        vis_clear_data(active_vis);
    }

    mainwin_vis_set_active_vis(MAINWIN_VIS_ACTIVE_MAINWIN);
    mainwin_set_shape_mask();

    if (!pposition_broken && cfg.player_x != -1 && cfg.save_window_position)
    {
        dock_set_uposition(mainwin, cfg.player_x, cfg.player_y);
    }

    gtk_widget_show(mainwin);

    if (pposition_broken && cfg.player_x != -1 && cfg.save_window_position)
    {
        dock_set_uposition(mainwin, cfg.player_x, cfg.player_y);
    }

    draw_main_window(TRUE);
    gtk_window_present(GTK_WINDOW(mainwin));
}

void mainwin_real_hide(void)
{
    /*          if (!cfg.player_visible) */
    /*                  return; */

    if (cfg.player_shaded)
    {
        svis_clear_data(mainwin_svis);
        vis_clear_data(playlistwin_vis);
    }

    gtk_widget_hide(mainwin);
    mainwin_vis_set_active_vis(MAINWIN_VIS_ACTIVE_PLAYLISTWIN);
    cfg.player_visible = FALSE;
}

void mainwin_mr_change(MenuRowItem i)
{
    switch (i)
    {
    case MENUROW_NONE:
        mainwin_set_info_text();
        break;
    case MENUROW_OPTIONS:
        mainwin_lock_info_text(_("OPTIONS MENU"));
        break;
    case MENUROW_ALWAYS:

        if (!hint_always_on_top_available())
        {
            if (mainwin_menurow->mr_always_selected)
            {
                mainwin_lock_info_text(_("DISABLE ALWAYS ON TOP (N/A)"));
            }
            else
            {
                mainwin_lock_info_text(_("ENABLE ALWAYS ON TOP (N/A)"));
            }
        }
        else if (mainwin_menurow->mr_always_selected)
        {
            mainwin_lock_info_text(_("DISABLE ALWAYS ON TOP"));
        }
        else
        {
            mainwin_lock_info_text(_("ENABLE ALWAYS ON TOP"));
        }

        break;
    case MENUROW_FILEINFOBOX:
        mainwin_lock_info_text(_("FILE INFO BOX"));
        break;
    case MENUROW_DOUBLESIZE:

        if (mainwin_menurow->mr_doublesize_selected)
        {
            mainwin_lock_info_text(_("DISABLE DOUBLESIZE"));
        }
        else
        {
            mainwin_lock_info_text(_("ENABLE DOUBLESIZE"));
        }

        break;
    case MENUROW_VISUALIZATION:
        mainwin_lock_info_text(_("VISUALIZATION MENU"));
        break;
    case MENUROW_ERROR:
    default:
        break;
    }
}

void mainwin_mr_release(MenuRowItem i)
{
    GdkModifierType modmask;
    gint            x, y;

    switch (i)
    {
    case MENUROW_OPTIONS:
        gdk_window_get_pointer(gdk_get_default_root_window(), &x, &y, &modmask);
        util_menu_popup(mainwin_options_menu, x, y, 1, GDK_CURRENT_TIME);
        break;
    case MENUROW_ALWAYS:
        util_action_set_active("always-on-top", mainwin_menurow->mr_always_selected);
        break;
    case MENUROW_FILEINFOBOX:
        playlist_fileinfo_current();
        break;
    case MENUROW_DOUBLESIZE:
        util_action_set_active("doublesize", mainwin_menurow->mr_doublesize_selected);
        break;
    case MENUROW_VISUALIZATION:
        gdk_window_get_pointer(gdk_get_default_root_window(), &x, &y, &modmask);
        util_menu_popup(mainwin_vis_menu, x, y, 1, GDK_CURRENT_TIME);
        break;
    case MENUROW_NONE:
        break;
    case MENUROW_ERROR:
    default:
        return;
    }

    mainwin_release_info_text();
}

#define VOLSET_DISP_TIMES 5

void read_volume(gint when)
{
    int             vl, vr, b, v;
    static int      pvl = 0, pvr = 0, times = VOLSET_DISP_TIMES;
    static gboolean changing = FALSE;

    input_get_volume(&vl, &vr);

    if (when == VOLSET_STARTUP)
    {
        vl  = CLAMP(vl, 0, 100);
        vr  = CLAMP(vr, 0, 100);
        pvl = vl;
        pvr = vr;
        v   = MAX(vl, vr);

        if (vl > vr)
        {
            b = (gint) rint(((gdouble) vr / vl) * 100) - 100;
        }
        else if (vl < vr)
        {
            b = 100 - (gint) rint(((gdouble) vl / vr) * 100);
        }
        else
        {
            b = 0;
        }

        balance = b;
        mainwin_set_volume_slider(v);
        equalizerwin_set_volume_slider(v);
        mainwin_set_balance_slider(b);
        equalizerwin_set_balance_slider(b);
        return;
    }
    else if (when == VOLSET_UPDATE)
    {
        if (vl == -1 || vr == -1)
        {
            return;
        }

        if (setting_volume)
        {
            pvl = vl;
            pvr = vr;
            return;
        }
        else if (pvr == vr && pvl == vl && changing)
        {
            if (times < VOLSET_DISP_TIMES)
            {
                times++;
            }
            else
            {
                mainwin_release_info_text();
                changing = FALSE;
            }
        }
        else if (pvr != vr || pvl != vl)
        {
            gchar* tmp;

            v = MAX(vl, vr);

            if (vl > vr)
            {
                b = (gint) rint(((gdouble) vr / vl) * 100) - 100;
            }
            else if (vl < vr)
            {
                b = 100 - (gint) rint(((gdouble) vl / vr) * 100);
            }
            else
            {
                b = 0;
            }

            if (MAX(vl, vr) != MAX(pvl, pvr))
            {
                tmp = g_strdup_printf(_("VOLUME: %d%%"), v);
            }
            else
            {
                if (vl > vr)
                {
                    tmp = g_strdup_printf(_("BALANCE: %d%% LEFT"), -b);
                }
                else if (vr == vl)
                {
                    tmp = g_strdup_printf(_("BALANCE: CENTER"));
                }
                else                 /* (vl < vr) */
                {
                    tmp = g_strdup_printf(_("BALANCE: %d%% RIGHT"), b);
                }
            }

            mainwin_lock_info_text(tmp);
            g_free(tmp);

            pvr      = vr;
            pvl      = vl;
            times    = 0;
            changing = TRUE;
            mainwin_set_volume_slider(v);
            equalizerwin_set_volume_slider(v);

            /*
             * Don't change the balance slider if the volume has been
             * set to zero.  The balance can be anything, and our best
             * guess is what is was before.
             */
            if (v > 0)
            {
                balance = b;
                mainwin_set_balance_slider(b);
                equalizerwin_set_balance_slider(b);
            }
        }
    }
    else if (when == VOLUME_ADJUSTED)
    {
        pvl = vl;
        pvr = vr;
    }
    else if (when == VOLUME_SET)
    {
        times    = 0;
        changing = TRUE;
        pvl      = vl;
        pvr      = vr;
    }
}

/*
 * Menus and actions.
 *
 * Every menu entry is backed by a GAction in the application's
 * action map ("app.<name>").  Check items are boolean stateful
 * actions and radio groups are int32 stateful actions whose state is
 * the index of the selected item.  The menus themselves are
 * GMenuModels and are shown with util_menu_popup().
 */

static void mainwin_action_activate(GSimpleAction* action, GVariant* param, gpointer data)
{
    (void) param;
    (void) data;
    const gchar* name = g_action_get_name(G_ACTION(action));

    if (!strcmp(name, "preferences"))
    {
        show_prefs_window();
    }
    else if (!strcmp(name, "skin-browser"))
    {
        show_skin_window();
    }
    else if (!strcmp(name, "reload-skin"))
    {
        reload_skin();
    }
    else if (!strcmp(name, "file-info"))
    {
        playlist_fileinfo_current();
    }
    else if (!strcmp(name, "jump-to-file"))
    {
        mainwin_jump_to_file();
    }
    else if (!strcmp(name, "jump-to-time"))
    {
        mainwin_jump_to_time();
    }
    else if (!strcmp(name, "vis-plugins"))
    {
        show_prefs_window();
        prefswin_show_vis_plugins_page();
    }
    else if (!strcmp(name, "about"))
    {
        show_about_window();
    }
    else if (!strcmp(name, "play-file"))
    {
        mainwin_eject_pushed();
    }
    else if (!strcmp(name, "play-directory"))
    {
        mainwin_show_dirbrowser();
    }
    else if (!strcmp(name, "play-location"))
    {
        mainwin_show_add_url_window();
    }
    else if (!strcmp(name, "previous"))
    {
        playlist_prev();
    }
    else if (!strcmp(name, "play"))
    {
        mainwin_play_pushed();
    }
    else if (!strcmp(name, "pause"))
    {
        input_pause();
    }
    else if (!strcmp(name, "stop"))
    {
        mainwin_stop_pushed();
    }
    else if (!strcmp(name, "next"))
    {
        playlist_next();
    }
    else if (!strcmp(name, "back-5-sec"))
    {
        if (get_input_playing() && playlist_get_current_length() != -1)
        {
            input_seek((((input_get_time() / 1000) - 5 >= 0) ? (input_get_time() / 1000) - 5 : 0));
        }
    }
    else if (!strcmp(name, "fwd-5-sec"))
    {
        if (get_input_playing() && playlist_get_current_length() != -1)
        {
            input_seek(((((input_get_time() / 1000) + 5) <
                         (playlist_get_current_length() / 1000)) ? ((input_get_time() / 1000) +
                                                                    5) : ((playlist_get_current_length() / 1000) - 1)));
        }
    }
    else if (!strcmp(name, "start-of-list"))
    {
        playlist_set_position(0);
    }
    else if (!strcmp(name, "back-10"))
    {
        playlist_set_position((((get_playlist_position() - 10) >= 0) ? get_playlist_position() - 10 : 0));
    }
    else if (!strcmp(name, "fwd-10"))
    {
        playlist_set_position((((get_playlist_position() + 10) <
                                get_playlist_length())? (get_playlist_position() + 10) : (get_playlist_length() - 1)));
    }
    else if (!strcmp(name, "clear-queue"))
    {
        playlist_clear_queue();
    }
    else if (!strcmp(name, "exit"))
    {
        mainwin_quit_cb();
    }
}

static void mainwin_toggle_action(GSimpleAction* action, GVariant* value, gpointer data)
{
    (void) data;
    const gchar* name   = g_action_get_name(G_ACTION(action));
    gboolean     active = g_variant_get_boolean(value);

    g_simple_action_set_state(action, value);

    if (!strcmp(name, "repeat"))
    {
        cfg.repeat = active;
        tbutton_set_toggled(mainwin_repeat, cfg.repeat);
    }
    else if (!strcmp(name, "shuffle"))
    {
        tbutton_set_toggled(mainwin_shuffle, active);
        playlist_set_shuffle(active);
    }
    else if (!strcmp(name, "no-playlist-advance"))
    {
        cfg.no_playlist_advance = active;
    }
    else if (!strcmp(name, "always-on-top"))
    {
        mainwin_menurow->mr_always_selected = active;
        cfg.always_on_top                   = active;
        draw_widget(mainwin_menurow);
        hint_set_always(cfg.always_on_top);
    }
    else if (!strcmp(name, "sticky"))
    {
        cfg.sticky = active;
        hint_set_sticky(cfg.sticky);
    }
    else if (!strcmp(name, "shade"))
    {
        mainwin_set_shade_menu_cb(active);
    }
    else if (!strcmp(name, "playlist-shade"))
    {
        playlistwin_set_shade_menu_cb(active);
    }
    else if (!strcmp(name, "equalizer-shade"))
    {
        equalizerwin_set_shade_menu_cb(active);
    }
    else if (!strcmp(name, "doublesize"))
    {
        mainwin_menurow->mr_doublesize_selected = active;
        draw_widget(mainwin_menurow);
        set_doublesize(active);
        gdk_flush();
    }
    else if (!strcmp(name, "easy-move"))
    {
        cfg.easy_move = active;
    }
    else if (!strcmp(name, "autoscroll"))
    {
        cfg.autoscroll = active;
        textbox_set_scroll(mainwin_info, cfg.autoscroll);
    }
    else if (!strcmp(name, "analyzer-peaks"))
    {
        cfg.analyzer_peaks = active;
    }
    else if (!strcmp(name, "show-main-window"))
    {
        if (active)
        {
            mainwin_real_show();
        }
        else
        {
            mainwin_real_hide();
        }
    }
    else if (!strcmp(name, "show-playlist"))
    {
        if (active)
        {
            playlistwin_real_show();
        }
        else
        {
            playlistwin_real_hide();
        }
    }
    else if (!strcmp(name, "show-equalizer"))
    {
        if (active)
        {
            equalizerwin_real_show();
        }
        else
        {
            equalizerwin_real_hide();
        }
    }
}

static void mainwin_radio_action(GSimpleAction* action, GVariant* value, gpointer data)
{
    (void) data;
    const gchar* name = g_action_get_name(G_ACTION(action));
    gint         i    = g_variant_get_int32(value);

    g_simple_action_set_state(action, value);

    if (!strcmp(name, "timer-mode"))
    {
        set_timer_mode_menu_cb(i);
    }
    else if (!strcmp(name, "vis-mode"))
    {
        mainwin_vis_set_type_menu_cb(i);
    }
    else if (!strcmp(name, "analyzer-mode"))
    {
        mainwin_vis_set_analyzer_mode(i);
    }
    else if (!strcmp(name, "analyzer-type"))
    {
        mainwin_vis_set_analyzer_type(i);
    }
    else if (!strcmp(name, "scope-mode"))
    {
        cfg.scope_mode = i;
    }
    else if (!strcmp(name, "vu-mode"))
    {
        cfg.vu_mode = i;
    }
    else if (!strcmp(name, "vis-refresh"))
    {
        mainwin_vis_set_refresh(i);
    }
    else if (!strcmp(name, "analyzer-falloff"))
    {
        mainwin_vis_set_afalloff(i);
    }
    else if (!strcmp(name, "peaks-falloff"))
    {
        mainwin_vis_set_pfalloff(i);
    }
}

#define ACTION(name) {name, mainwin_action_activate, NULL, NULL, NULL, {0, 0, 0}}
#define TOGGLE(name) {name, NULL, NULL, "false", mainwin_toggle_action, {0, 0, 0}}
#define RADIO(name)  {name, NULL, "i", "0", mainwin_radio_action, {0, 0, 0}}

static GActionEntry mainwin_actions[] =
{
    ACTION("preferences"),      ACTION("skin-browser"),    ACTION("reload-skin"),
    TOGGLE("repeat"),           TOGGLE("shuffle"),         TOGGLE("no-playlist-advance"),
    RADIO("timer-mode"),
    TOGGLE("always-on-top"),    TOGGLE("sticky"),          TOGGLE("shade"),
    TOGGLE("playlist-shade"),   TOGGLE("equalizer-shade"),
    TOGGLE("doublesize"),       TOGGLE("easy-move"),

    ACTION("file-info"),        ACTION("jump-to-file"),    ACTION("jump-to-time"),
    TOGGLE("autoscroll"),

    RADIO("vis-mode"),          RADIO("analyzer-mode"),    RADIO("analyzer-type"),
    TOGGLE("analyzer-peaks"),   RADIO("scope-mode"),       RADIO("vu-mode"),
    RADIO("vis-refresh"),       RADIO("analyzer-falloff"), RADIO("peaks-falloff"),
    ACTION("vis-plugins"),

    ACTION("about"),            ACTION("play-file"),       ACTION("play-directory"),
    ACTION("play-location"),
    TOGGLE("show-main-window"), TOGGLE("show-playlist"),   TOGGLE("show-equalizer"),
    ACTION("previous"),         ACTION("play"),            ACTION("pause"),
    ACTION("stop"),
    ACTION("next"),             ACTION("back-5-sec"),      ACTION("fwd-5-sec"),
    ACTION("start-of-list"),    ACTION("back-10"),         ACTION("fwd-10"),
    ACTION("clear-queue"),      ACTION("exit"),
};

static const struct
{
    const gchar* action, * accel;
}
mainwin_accels[] =
{
    {"preferences",         "<Control>p"       },
    {"skin-browser",        "<Alt>s"           },
    {"reload-skin",         "F5"               },
    {"repeat",              "r"                },
    {"shuffle",             "s"                },
    {"no-playlist-advance", "<Control>n"       },
    {"timer-mode(0)",       "<Control>e"       },
    {"timer-mode(1)",       "<Control>r"       },
    {"always-on-top",       "<Control>a"       },
    {"sticky",              "<Control>s"       },
    {"shade",               "<Control>w"       },
    {"playlist-shade",      "<Control><Shift>w"},
    {"equalizer-shade",     "<Control><Alt>w"  },
    {"doublesize",          "<Control>d"       },
    {"jump-to-file",        "j"                },
    {"jump-to-time",        "<Control>j"       },
    {"vis-plugins",         "<Control>v"       },
    {"play-file",           "l"                },
    {"play-directory",      "<Shift>l"         },
    {"play-location",       "<Control>l"       },
    {"file-info",           "<Control>3"       },
    {"show-main-window",    "<Alt>w"           },
    {"show-playlist",       "<Alt>e"           },
    {"show-equalizer",      "<Alt>g"           },
    {"previous",            "z"                },
    {"play",                "x"                },
    {"pause",               "c"                },
    {"stop",                "v"                },
    {"next",                "b"                },
    {"start-of-list",       "<Control>z"       },
    {"clear-queue",         "<Shift>q"         },
};

static void radio_items(GMenu* menu, const gchar* action, const gchar** labels)
{
    gint i;

    for (i = 0; labels[i]; i++)
    {
        GMenuItem* item     = g_menu_item_new(_(labels[i]), NULL);
        gchar*     detailed = g_strconcat("app.", action, NULL);

        g_menu_item_set_action_and_target_value(item, detailed, g_variant_new_int32(i));
        g_menu_append_item(menu, item);
        g_object_unref(item);
        g_free(detailed);
    }
}

static GMenuModel* create_options_menu(void)
{
    GMenu* menu = g_menu_new(), * s;

    s = util_menu_new_section(menu);
    util_menu_append(s, _("Preferences"), "preferences", NULL);
    util_menu_append(s, _("Skin Browser"), "skin-browser", NULL);
    util_menu_append(s, _("Reload skin"), "reload-skin", NULL);
    s = util_menu_new_section(menu);
    util_menu_append(s, _("Repeat"), "repeat", NULL);
    util_menu_append(s, _("Shuffle"), "shuffle", NULL);
    util_menu_append(s, _("No Playlist Advance"), "no-playlist-advance", NULL);
    s = util_menu_new_section(menu);
    {
        const gchar* labels[] = {N_("Time Elapsed"), N_("Time Remaining"), NULL};
        radio_items(s, "timer-mode", labels);
    }
    s = util_menu_new_section(menu);
    util_menu_append(s, _("Always On Top"), "always-on-top", NULL);
    util_menu_append(s, _("Show on all desktops"), "sticky", NULL);
    util_menu_append(s, _("WindowShade Mode"), "shade", NULL);
    util_menu_append(s, _("Playlist WindowShade Mode"), "playlist-shade", NULL);
    util_menu_append(s, _("Equalizer WindowShade Mode"), "equalizer-shade", NULL);
    util_menu_append(s, _("DoubleSize"), "doublesize", NULL);
    util_menu_append(s, _("Easy Move"), "easy-move", NULL);
    return G_MENU_MODEL(menu);
}

static GMenuModel* create_songname_menu(void)
{
    GMenu* menu = g_menu_new();

    util_menu_append(menu, _("File Info"), "file-info", NULL);
    util_menu_append(menu, _("Jump To File"), "jump-to-file", NULL);
    util_menu_append(menu, _("Jump To Time"), "jump-to-time", NULL);
    util_menu_append(menu, _("Autoscroll Song Name"), "autoscroll", NULL);
    return G_MENU_MODEL(menu);
}

static GMenuModel* create_vis_menu(void)
{
    GMenu*       menu = g_menu_new(), * sub, * s;
    const gchar* vis_mode[]      = {N_("Analyzer"), N_("Scope"), N_("Off"), NULL};
    const gchar* analyzer_mode[] = {N_("Normal"), N_("Fire"), N_("Vertical Lines"), NULL};
    const gchar* analyzer_type[] = {N_("Lines"), N_("Bars"), NULL};
    const gchar* scope_mode[]    = {N_("Dot Scope"), N_("Line Scope"), N_("Solid Scope"), NULL};
    const gchar* vu_mode[]       = {N_("Normal"), N_("Smooth"), NULL};
    const gchar* refresh[]       = {
        N_("Full (~50 fps)"),    N_("Half (~25 fps)"),
        N_("Quarter (~13 fps)"), N_("Eighth (~6 fps)"), NULL
    };
    const gchar* falloff[] = {
        N_("Slowest"), N_("Slow"),    N_("Medium"),
        N_("Fast"),    N_("Fastest"), NULL
    };

    sub = util_menu_new_submenu(menu, _("Visualization Mode"));
    radio_items(sub, "vis-mode", vis_mode);
    sub = util_menu_new_submenu(menu, _("Analyzer Mode"));
    s   = util_menu_new_section(sub);
    radio_items(s, "analyzer-mode", analyzer_mode);
    s   = util_menu_new_section(sub);
    radio_items(s, "analyzer-type", analyzer_type);
    s   = util_menu_new_section(sub);
    util_menu_append(s, _("Peaks"), "analyzer-peaks", NULL);
    sub = util_menu_new_submenu(menu, _("Scope Mode"));
    radio_items(sub, "scope-mode", scope_mode);
    sub = util_menu_new_submenu(menu, _("WindowShade VU Mode"));
    radio_items(sub, "vu-mode", vu_mode);
    sub = util_menu_new_submenu(menu, _("Refresh Rate"));
    radio_items(sub, "vis-refresh", refresh);
    sub = util_menu_new_submenu(menu, _("Analyzer Falloff"));
    radio_items(sub, "analyzer-falloff", falloff);
    sub = util_menu_new_submenu(menu, _("Peaks Falloff"));
    radio_items(sub, "peaks-falloff", falloff);
    util_menu_append(menu, _("Visualization plugins"), "vis-plugins", NULL);
    return G_MENU_MODEL(menu);
}

static GMenuModel* create_general_menu(void)
{
    GMenu* menu = g_menu_new(), * s, * sub, * ss;

    s = util_menu_new_section(menu);
    util_menu_append(s, _("About XMMS"), "about", NULL);
    s = util_menu_new_section(menu);
    util_menu_append(s, _("Play File"), "play-file", NULL);
    util_menu_append(s, _("Play Directory"), "play-directory", NULL);
    util_menu_append(s, _("Play Location"), "play-location", NULL);
    util_menu_append(s, _("View File Info"), "file-info", NULL);
    s = util_menu_new_section(menu);
    util_menu_append(s, _("Main Window"), "show-main-window", NULL);
    util_menu_append(s, _("Playlist Editor"), "show-playlist", NULL);
    util_menu_append(s, _("Graphical EQ"), "show-equalizer", NULL);
    s   = util_menu_new_section(menu);
    g_menu_append_submenu(s, _("Options"), mainwin_options_menu);
    sub = util_menu_new_submenu(s, _("Playback"));
    ss  = util_menu_new_section(sub);
    util_menu_append(ss, _("Previous"), "previous", NULL);
    util_menu_append(ss, _("Play"), "play", NULL);
    util_menu_append(ss, _("Pause"), "pause", NULL);
    util_menu_append(ss, _("Stop"), "stop", NULL);
    util_menu_append(ss, _("Next"), "next", NULL);
    ss = util_menu_new_section(sub);
    util_menu_append(ss, _("Back 5 Seconds"), "back-5-sec", NULL);
    util_menu_append(ss, _("Fwd 5 Seconds"), "fwd-5-sec", NULL);
    util_menu_append(ss, _("Start of List"), "start-of-list", NULL);
    util_menu_append(ss, _("10 Tracks Back"), "back-10", NULL);
    util_menu_append(ss, _("10 Tracks Fwd"), "fwd-10", NULL);
    ss = util_menu_new_section(sub);
    util_menu_append(ss, _("Jump to Time"), "jump-to-time", NULL);
    util_menu_append(ss, _("Jump to File"), "jump-to-file", NULL);
    util_menu_append(ss, _("Clear Queue"), "clear-queue", NULL);
    g_menu_append_submenu(s, _("Visualization"), mainwin_vis_menu);
    s = util_menu_new_section(menu);
    util_menu_append(s, _("Exit"), "exit", NULL);
    return G_MENU_MODEL(menu);
}

/*
 * Like gtk_check_menu_item_set_active() did, these run the action's
 * handler if (and only if) the state changes.
 */
static void set_bool_state(const gchar* name, gboolean value)
{
    util_action_set_active(name, value);
}

static void set_int_state(const gchar* name, gint value)
{
    GVariant* state = g_action_group_get_action_state(G_ACTION_GROUP(xmms_app), name);

    if (g_variant_get_int32(state) != value)
    {
        g_action_group_change_action_state(G_ACTION_GROUP(xmms_app), name,
                                           g_variant_new_int32(value));
    }

    g_variant_unref(state);
}

void create_popups(void)
{
    guint i;

    g_action_map_add_action_entries(G_ACTION_MAP(xmms_app), mainwin_actions,
                                    G_N_ELEMENTS(mainwin_actions), NULL);

    for (i = 0; i < G_N_ELEMENTS(mainwin_accels); i++)
    {
        util_set_accel(mainwin_accels[i].action, mainwin_accels[i].accel);
    }

    /* Initial states */
    set_bool_state("shuffle", cfg.shuffle);
    set_bool_state("repeat", cfg.repeat);
    set_bool_state("easy-move", cfg.easy_move);
    set_bool_state("no-playlist-advance", cfg.no_playlist_advance);
    set_int_state("timer-mode", cfg.timer_mode == TIMER_ELAPSED ? 0 : 1);
    set_bool_state("always-on-top", cfg.always_on_top);
    set_bool_state("sticky", cfg.sticky);
    set_bool_state("doublesize", cfg.doublesize);
    set_bool_state("shade", cfg.player_shaded);
    set_bool_state("playlist-shade", cfg.playlist_shaded);
    set_bool_state("equalizer-shade", cfg.equalizer_shaded);
    set_bool_state("autoscroll", cfg.autoscroll);
    set_int_state("vis-mode", cfg.vis_type);
    set_int_state("analyzer-mode", cfg.analyzer_mode);
    set_int_state("analyzer-type", cfg.analyzer_type);
    set_bool_state("analyzer-peaks", cfg.analyzer_peaks);
    set_int_state("scope-mode", cfg.scope_mode);
    set_int_state("vu-mode", cfg.vu_mode);
    set_int_state("vis-refresh", cfg.vis_refresh);
    set_int_state("analyzer-falloff", cfg.analyzer_falloff);
    set_int_state("peaks-falloff", cfg.peaks_falloff);

    mainwin_options_menu  = create_options_menu();
    mainwin_songname_menu = create_songname_menu();
    mainwin_vis_menu      = create_vis_menu();
    mainwin_general_menu  = create_general_menu();
}

static void mainwin_set_icon(GtkWidget* win)
{
    static GdkPixbuf* icon;

    if (!icon)
    {
        icon = gdk_pixbuf_new_from_xpm_data((const char**) xmms_mini_xpm);
    }

    gtk_window_set_icon(GTK_WINDOW(win), icon);
    gdk_window_set_icon_name(gtk_widget_get_window(win), PACKAGE);
}

static void mainwin_create_widgets(void)
{
    mainwin_gc      = xmms_gc_new();

    mainwin_menubtn = create_pbutton(&mainwin_wlist,
                                     mainwin_bg,
                                     mainwin_gc,
                                     6,
                                     3,
                                     9,
                                     9,
                                     0,
                                     0,
                                     0,
                                     9,
                                     mainwin_menubtn_cb,
                                     SKIN_TITLEBAR);
    mainwin_menubtn->pb_allow_draw = FALSE;
    mainwin_minimize               = create_pbutton(&mainwin_wlist,
                                                    mainwin_bg,
                                                    mainwin_gc,
                                                    244,
                                                    3,
                                                    9,
                                                    9,
                                                    9,
                                                    0,
                                                    9,
                                                    9,
                                                    mainwin_minimize_cb,
                                                    SKIN_TITLEBAR);
    mainwin_minimize->pb_allow_draw = FALSE;
    mainwin_shade                   = create_pbutton(&mainwin_wlist,
                                                     mainwin_bg,
                                                     mainwin_gc,
                                                     254,
                                                     3,
                                                     9,
                                                     9,
                                                     0,
                                                     cfg.player_shaded ? 27 : 18,
                                                     9,
                                                     cfg.player_shaded ? 27 : 18,
                                                     mainwin_shade_toggle,
                                                     SKIN_TITLEBAR);
    mainwin_shade->pb_allow_draw = FALSE;
    mainwin_close                = create_pbutton(&mainwin_wlist,
                                                  mainwin_bg,
                                                  mainwin_gc,
                                                  264,
                                                  3,
                                                  9,
                                                  9,
                                                  18,
                                                  0,
                                                  18,
                                                  9,
                                                  mainwin_quit_cb,
                                                  SKIN_TITLEBAR);
    mainwin_close->pb_allow_draw = FALSE;

    mainwin_rew                  = create_pbutton(&mainwin_wlist,
                                                  mainwin_bg,
                                                  mainwin_gc,
                                                  16,
                                                  88,
                                                  23,
                                                  18,
                                                  0,
                                                  0,
                                                  0,
                                                  18,
                                                  playlist_prev,
                                                  SKIN_CBUTTONS);
    mainwin_play = create_pbutton(&mainwin_wlist,
                                  mainwin_bg,
                                  mainwin_gc,
                                  39,
                                  88,
                                  23,
                                  18,
                                  23,
                                  0,
                                  23,
                                  18,
                                  mainwin_play_pushed,
                                  SKIN_CBUTTONS);
    mainwin_pause = create_pbutton(&mainwin_wlist,
                                   mainwin_bg,
                                   mainwin_gc,
                                   62,
                                   88,
                                   23,
                                   18,
                                   46,
                                   0,
                                   46,
                                   18,
                                   input_pause,
                                   SKIN_CBUTTONS);
    mainwin_stop = create_pbutton(&mainwin_wlist,
                                  mainwin_bg,
                                  mainwin_gc,
                                  85,
                                  88,
                                  23,
                                  18,
                                  69,
                                  0,
                                  69,
                                  18,
                                  mainwin_stop_pushed,
                                  SKIN_CBUTTONS);
    mainwin_fwd = create_pbutton(&mainwin_wlist,
                                 mainwin_bg,
                                 mainwin_gc,
                                 108,
                                 88,
                                 22,
                                 18,
                                 92,
                                 0,
                                 92,
                                 18,
                                 playlist_next,
                                 SKIN_CBUTTONS);
    mainwin_eject = create_pbutton(&mainwin_wlist,
                                   mainwin_bg,
                                   mainwin_gc,
                                   136,
                                   89,
                                   22,
                                   16,
                                   114,
                                   0,
                                   114,
                                   16,
                                   mainwin_eject_pushed,
                                   SKIN_CBUTTONS);

    mainwin_srew  = create_sbutton(&mainwin_wlist, mainwin_bg, mainwin_gc, 169, 4, 8, 7,
                                   playlist_prev);
    mainwin_splay = create_sbutton(&mainwin_wlist,
                                   mainwin_bg,
                                   mainwin_gc,
                                   177,
                                   4,
                                   10,
                                   7,
                                   mainwin_play_pushed);
    mainwin_spause = create_sbutton(&mainwin_wlist, mainwin_bg, mainwin_gc, 187, 4, 10, 7,
                                    input_pause);
    mainwin_sstop  = create_sbutton(&mainwin_wlist,
                                    mainwin_bg,
                                    mainwin_gc,
                                    197,
                                    4,
                                    9,
                                    7,
                                    mainwin_stop_pushed);
    mainwin_sfwd   = create_sbutton(&mainwin_wlist, mainwin_bg, mainwin_gc, 206, 4, 8, 7,
                                    playlist_next);
    mainwin_seject = create_sbutton(&mainwin_wlist,
                                    mainwin_bg,
                                    mainwin_gc,
                                    216,
                                    4,
                                    9,
                                    7,
                                    mainwin_eject_pushed);

    mainwin_shuffle = create_tbutton(&mainwin_wlist,
                                     mainwin_bg,
                                     mainwin_gc,
                                     164,
                                     89,
                                     46,
                                     15,
                                     28,
                                     0,
                                     28,
                                     15,
                                     28,
                                     30,
                                     28,
                                     45,
                                     mainwin_shuffle_pushed,
                                     SKIN_SHUFREP);
    mainwin_repeat = create_tbutton(&mainwin_wlist,
                                    mainwin_bg,
                                    mainwin_gc,
                                    210,
                                    89,
                                    28,
                                    15,
                                    0,
                                    0,
                                    0,
                                    15,
                                    0,
                                    30,
                                    0,
                                    45,
                                    mainwin_repeat_pushed,
                                    SKIN_SHUFREP);

    mainwin_eq = create_tbutton(&mainwin_wlist,
                                mainwin_bg,
                                mainwin_gc,
                                219,
                                58,
                                23,
                                12,
                                0,
                                61,
                                46,
                                61,
                                0,
                                73,
                                46,
                                73,
                                equalizerwin_show,
                                SKIN_SHUFREP);
    tbutton_set_toggled(mainwin_eq, cfg.equalizer_visible);
    mainwin_pl = create_tbutton(&mainwin_wlist,
                                mainwin_bg,
                                mainwin_gc,
                                242,
                                58,
                                23,
                                12,
                                23,
                                61,
                                69,
                                61,
                                23,
                                73,
                                69,
                                73,
                                mainwin_pl_pushed,
                                SKIN_SHUFREP);
    tbutton_set_toggled(mainwin_pl, cfg.playlist_visible);

    mainwin_info = create_textbox(&mainwin_wlist, mainwin_bg, mainwin_gc, 112, 27, 153, 1, SKIN_TEXT);
    textbox_set_scroll(mainwin_info, cfg.autoscroll);
    textbox_set_xfont(mainwin_info, cfg.mainwin_use_xfont, cfg.mainwin_font);
    mainwin_rate_text = create_textbox(&mainwin_wlist,
                                       mainwin_bg,
                                       mainwin_gc,
                                       111,
                                       43,
                                       15,
                                       0,
                                       SKIN_TEXT);
    mainwin_freq_text = create_textbox(&mainwin_wlist,
                                       mainwin_bg,
                                       mainwin_gc,
                                       156,
                                       43,
                                       10,
                                       0,
                                       SKIN_TEXT);

    mainwin_menurow = create_menurow(&mainwin_wlist,
                                     mainwin_bg,
                                     mainwin_gc,
                                     10,
                                     22,
                                     304,
                                     0,
                                     304,
                                     44,
                                     mainwin_mr_change,
                                     mainwin_mr_release,
                                     SKIN_TITLEBAR);
    mainwin_menurow->mr_doublesize_selected = cfg.doublesize;
    mainwin_menurow->mr_always_selected     = cfg.always_on_top;

    mainwin_volume                          = create_hslider(&mainwin_wlist,
                                                             mainwin_bg,
                                                             mainwin_gc,
                                                             107,
                                                             57,
                                                             68,
                                                             13,
                                                             15,
                                                             422,
                                                             0,
                                                             422,
                                                             14,
                                                             11,
                                                             15,
                                                             0,
                                                             0,
                                                             51,
                                                             mainwin_volume_framecb,
                                                             mainwin_volume_motioncb,
                                                             mainwin_volume_releasecb,
                                                             SKIN_VOLUME);
    mainwin_balance = create_hslider(&mainwin_wlist,
                                     mainwin_bg,
                                     mainwin_gc,
                                     177,
                                     57,
                                     38,
                                     13,
                                     15,
                                     422,
                                     0,
                                     422,
                                     14,
                                     11,
                                     15,
                                     9,
                                     0,
                                     24,
                                     mainwin_balance_framecb,
                                     mainwin_balance_motioncb,
                                     mainwin_balance_releasecb,
                                     SKIN_BALANCE);

    mainwin_monostereo = create_monostereo(&mainwin_wlist,
                                           mainwin_bg,
                                           mainwin_gc,
                                           212,
                                           41,
                                           SKIN_MONOSTEREO);

    mainwin_playstatus = create_playstatus(&mainwin_wlist, mainwin_bg, mainwin_gc, 24, 28);

    mainwin_minus_num  = create_number(&mainwin_wlist, mainwin_bg, mainwin_gc, 36, 26,
                                       SKIN_NUMBERS);
    hide_widget(mainwin_minus_num);
    mainwin_10min_num = create_number(&mainwin_wlist, mainwin_bg, mainwin_gc, 48, 26,
                                      SKIN_NUMBERS);
    hide_widget(mainwin_10min_num);
    mainwin_min_num = create_number(&mainwin_wlist, mainwin_bg, mainwin_gc, 60, 26,
                                    SKIN_NUMBERS);
    hide_widget(mainwin_min_num);
    mainwin_10sec_num = create_number(&mainwin_wlist, mainwin_bg, mainwin_gc, 78, 26,
                                      SKIN_NUMBERS);
    hide_widget(mainwin_10sec_num);
    mainwin_sec_num = create_number(&mainwin_wlist, mainwin_bg, mainwin_gc, 90, 26,
                                    SKIN_NUMBERS);
    hide_widget(mainwin_sec_num);

    mainwin_about    = create_sbutton(&mainwin_wlist, mainwin_bg, mainwin_gc, 247, 83, 20, 25, show_about_window);

    mainwin_vis      = create_vis(&mainwin_wlist, mainwin_bg, mainwin, mainwin_gc, 24, 43, 76, cfg.doublesize);
    mainwin_svis     = create_svis(&mainwin_wlist, mainwin_bg, mainwin_gc, 79, 5);
    active_vis       = mainwin_vis;

    mainwin_position = create_hslider(&mainwin_wlist,
                                      mainwin_bg,
                                      mainwin_gc,
                                      16,
                                      72,
                                      248,
                                      10,
                                      248,
                                      0,
                                      278,
                                      0,
                                      29,
                                      10,
                                      10,
                                      0,
                                      0,
                                      219,
                                      NULL,
                                      mainwin_position_motioncb,
                                      mainwin_position_releasecb,
                                      SKIN_POSBAR);
    hide_widget(mainwin_position);

    mainwin_sposition = create_hslider(&mainwin_wlist,
                                       mainwin_bg,
                                       mainwin_gc,
                                       226,
                                       4,
                                       17,
                                       7,
                                       17,
                                       36,
                                       17,
                                       36,
                                       3,
                                       7,
                                       36,
                                       0,
                                       1,
                                       13,
                                       mainwin_spos_frame_cb,
                                       mainwin_spos_motion_cb,
                                       mainwin_spos_release_cb,
                                       SKIN_TITLEBAR);
    hide_widget(mainwin_sposition);

    mainwin_stime_min = create_textbox(&mainwin_wlist, mainwin_bg, mainwin_gc, 130, 4, 15, FALSE, SKIN_TEXT);
    mainwin_stime_sec = create_textbox(&mainwin_wlist, mainwin_bg, mainwin_gc, 147, 4, 10, FALSE, SKIN_TEXT);

    if (!cfg.player_shaded)
    {
        hide_widget(mainwin_svis);
        hide_widget(mainwin_srew);
        hide_widget(mainwin_splay);
        hide_widget(mainwin_spause);
        hide_widget(mainwin_sstop);
        hide_widget(mainwin_sfwd);
        hide_widget(mainwin_seject);
        hide_widget(mainwin_stime_min);
        hide_widget(mainwin_stime_sec);
    }
}

static void mainwin_create_gtk(void)
{
    mainwin          = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    dock_window_list = dock_add_window(dock_window_list, mainwin);
    gtk_widget_set_app_paintable(mainwin, TRUE);
    gtk_window_set_title(GTK_WINDOW(mainwin), "XMMS");
    gtk_window_set_resizable(GTK_WINDOW(mainwin), FALSE);
    gtk_window_set_wmclass(GTK_WINDOW(mainwin), "XMMS_Player", "xmms");

    if (!cfg.show_wm_decorations)
    {
        gtk_window_set_decorated(GTK_WINDOW(mainwin), FALSE);
    }

    gtk_widget_set_events(mainwin,
                          GDK_SCROLL_MASK | GDK_FOCUS_CHANGE_MASK | GDK_BUTTON_MOTION_MASK | GDK_BUTTON_PRESS_MASK |
                          GDK_BUTTON_RELEASE_MASK | GDK_STRUCTURE_MASK);

    if (cfg.player_x != -1 && cfg.save_window_position)
    {
        dock_set_uposition(mainwin, cfg.player_x, cfg.player_y);
    }

    gtk_widget_realize(mainwin);

    mainwin_set_icon(mainwin);
    util_set_cursor(mainwin);

    if (cfg.doublesize)
    {
        gtk_widget_set_size_request(mainwin, 550, cfg.player_shaded ? 28 : 232);
    }
    else
    {
        gtk_widget_set_size_request(mainwin, 275, cfg.player_shaded ? 14 : 116);
    }

    gtk_window_set_application(GTK_WINDOW(mainwin), xmms_app);

    g_signal_connect(G_OBJECT(mainwin), "destroy", G_CALLBACK(mainwin_destroy), NULL);
    g_signal_connect(G_OBJECT(mainwin), "button_press_event", G_CALLBACK(mainwin_press), NULL);
    g_signal_connect(G_OBJECT(mainwin), "scroll_event", G_CALLBACK(mainwin_scroll), NULL);
    g_signal_connect(G_OBJECT(mainwin), "button_release_event", G_CALLBACK(mainwin_release), NULL);
    g_signal_connect(G_OBJECT(mainwin), "motion_notify_event", G_CALLBACK(mainwin_motion), NULL);
    g_signal_connect(G_OBJECT(mainwin), "focus_in_event", G_CALLBACK(mainwin_focus_in), NULL);
    g_signal_connect(G_OBJECT(mainwin), "focus_out_event", G_CALLBACK(mainwin_focus_out), NULL);
    g_signal_connect(G_OBJECT(mainwin), "configure_event", G_CALLBACK(mainwin_configure), NULL);
    g_signal_connect(G_OBJECT(mainwin), "draw", G_CALLBACK(mainwin_draw), NULL);
    xmms_drag_dest_set(mainwin);
    g_signal_connect(G_OBJECT(mainwin), "drag-data-received", G_CALLBACK(mainwin_drag_data_received), NULL);
    g_signal_connect(G_OBJECT(mainwin), "key-press-event", G_CALLBACK(mainwin_keypress), NULL);
}

void mainwin_create(void)
{
    mainwin_bg = xmms_pixmap_new(275, 116);
    mainwin_create_gtk();
    mainwin_create_widgets();
}

void mainwin_recreate(void)
{
    g_signal_handlers_disconnect_by_func(G_OBJECT(mainwin), mainwin_destroy, NULL);
    dock_window_list = g_list_remove(dock_window_list, mainwin);
    gtk_widget_destroy(mainwin);
    mainwin_create_gtk();
    vis_set_window(mainwin_vis, mainwin);
    mainwin_set_shape_mask();
    draw_main_window(TRUE);
}

void set_timer_mode(TimerMode mode)
{
    g_action_group_change_action_state(G_ACTION_GROUP(xmms_app), "timer-mode",
                                       g_variant_new_int32(mode == TIMER_ELAPSED ? 0 : 1));
}

static void set_timer_mode_menu_cb(TimerMode mode)
{
    cfg.timer_mode = mode;
}

static void output_failed(void)
{
    static GtkWidget* infobox;

    if (!infobox)
    {
        infobox = xmms_show_message(
            _("Couldn't open audio"),
            _("Please check that:\n\n"
              "Your soundcard is configured properly\n"
              "You have the correct output plugin selected\n"
              "No other program is blocking the soundcard"),
            _("Ok"), FALSE, NULL, NULL);
        g_signal_connect(G_OBJECT(infobox), "destroy",
                         G_CALLBACK(gtk_widget_destroyed), &infobox);
    }
    else
    {
        gtk_window_present(GTK_WINDOW(infobox));
    }
}

gint idle_func(gpointer data)
{
    (void) data;
    gint            time, t, length;
    gchar           stime_prefix, * tmp;
    static gboolean waiting     = FALSE;
    static gint     count       = 0;

    static GTimer*  pause_timer = NULL;

    if (get_input_playing())
    {
        GDK_THREADS_ENTER();
        vis_playback_start();
        GDK_THREADS_LEAVE();
        time = input_get_time();

        if (time == -1)
        {
            if (cfg.pause_between_songs)
            {
                gint timeleft;

                if (!waiting)
                {
                    if (!pause_timer)
                    {
                        pause_timer = g_timer_new();
                    }
                    else
                    {
                        g_timer_reset(pause_timer);
                    }

                    waiting = TRUE;
                }

                timeleft = cfg.pause_between_songs_time -
                           (gint)g_timer_elapsed(pause_timer, NULL);
                number_set_number(mainwin_10min_num, timeleft / 600);
                number_set_number(mainwin_min_num, (timeleft / 60) % 10);
                number_set_number(mainwin_10sec_num, (timeleft / 10) % 6);
                number_set_number(mainwin_sec_num, timeleft % 10);

                if (!mainwin_sposition->hs_pressed)
                {
                    char   temp[3];
                    gint16 tmptime = CLAMP(timeleft, 0, 1000);

                    sprintf(temp, "%2.2d", tmptime / 60);
                    textbox_set_text(mainwin_stime_min, temp);
                    sprintf(temp, "%2.2d", tmptime % 60);
                    textbox_set_text(mainwin_stime_sec, temp);
                }

                playlistwin_set_time(timeleft * 1000, 0, TIMER_ELAPSED);
            }

            if (!cfg.pause_between_songs ||
                g_timer_elapsed(pause_timer, NULL) >=
                cfg.pause_between_songs_time)
            {
                GDK_THREADS_ENTER();
                playlist_eof_reached();
                GDK_THREADS_LEAVE();
                waiting = FALSE;
            }
        }
        else if (time == -2)
        {
            GDK_THREADS_ENTER();
            output_failed();
            mainwin_stop_pushed();
            GDK_THREADS_LEAVE();
        }
        else
        {
            length = playlist_get_current_length();
            playlistwin_set_time(time, length, cfg.timer_mode);
            input_update_vis(time);

            if (cfg.timer_mode == TIMER_REMAINING)
            {
                if (length != -1)
                {
                    number_set_number(mainwin_minus_num, 11);
                    t            = length - time;
                    stime_prefix = '-';
                }
                else
                {
                    number_set_number(mainwin_minus_num, 10);
                    t            = time;
                    stime_prefix = ' ';
                }
            }
            else
            {
                number_set_number(mainwin_minus_num, 10);
                t            = time;
                stime_prefix = ' ';
            }

            t /= 1000;

            /*
             * Show the time in the format HH:MM when we
             * have more than 100 minutes.
             */
            if (t >= 100 * 60)
            {
                t /= 60;
            }

            number_set_number(mainwin_10min_num, t / 600);
            number_set_number(mainwin_min_num, (t / 60) % 10);
            number_set_number(mainwin_10sec_num, (t / 10) % 6);
            number_set_number(mainwin_sec_num, t % 10);

            if (!mainwin_sposition->hs_pressed)
            {
                tmp = g_strdup_printf("%c%2.2d", stime_prefix, t / 60);
                textbox_set_text(mainwin_stime_min, tmp);
                g_free(tmp);

                tmp = g_strdup_printf("%2.2d", t % 60);
                textbox_set_text(mainwin_stime_sec, tmp);
                g_free(tmp);
            }

            time   /= 1000;
            length /= 1000;

            if (length > 0)
            {
                if (time > length)
                {
                    hslider_set_position(mainwin_position, 219);
                    hslider_set_position(mainwin_sposition, 13);
                }
                else
                {
                    hslider_set_position(mainwin_position, (time * 219) / length);
                    hslider_set_position(mainwin_sposition, ((time * 12) / length) + 1);
                }
            }
            else
            {
                hslider_set_position(mainwin_position, 0);
                hslider_set_position(mainwin_sposition, 1);
            }
        }

        if (time != -1)
        {
            waiting = FALSE;
        }
    }
    else
    {
        GDK_THREADS_ENTER();
        vis_playback_stop();
        GDK_THREADS_LEAVE();
    }

    GDK_THREADS_ENTER();
    check_ctrlsocket();

    draw_main_window(mainwin_force_redraw);

    if (!count)
    {
        read_volume(VOLSET_UPDATE);
        count = 10;
    }
    else
    {
        count--;
    }

    mainwin_force_redraw = FALSE;
    draw_playlist_window(FALSE);
    draw_equalizer_window(FALSE);

    if (mainwin_title_text)
    {
        pthread_mutex_lock(&title_mutex);
        mainwin_update_song_info();
        gtk_window_set_title(GTK_WINDOW(mainwin), mainwin_title_text);
        g_free(mainwin_title_text);
        mainwin_title_text = NULL;
        pthread_mutex_unlock(&title_mutex);
        mainwin_set_info_text();
        playlistwin_update_list();
    }

    GDK_THREADS_LEAVE();

    return TRUE;
}

static struct option long_options[] =
{
    {"help",             0, NULL, 'h'},
    {"session",          1, NULL, 'n'},
    {"rew",              0, NULL, 'r'},
    {"play",             0, NULL, 'p'},
    {"pause",            0, NULL, 'u'},
    {"play-pause",       0, NULL, 't'},
    {"stop",             0, NULL, 's'},
    {"fwd",              0, NULL, 'f'},
    {"enqueue",          0, NULL, 'e'},
    {"show-main-window", 0, NULL, 'm'},
    {"version",          0, NULL, 'v'},
    {"sm-client-id",     1, NULL, 'i'},
    {0,                  0, 0,    0  }
};

void display_usage(void)
{
    fprintf(stderr, _("Usage: xmms [options] [files] ...\n\n"
                      "Options:\n"
                      "--------\n"));
    fprintf(stderr, "\n-h, --help		");
    /* -h, --help switch */
    fprintf(stderr, _("Display this text and exit."));
    fprintf(stderr, "\n-n, --session		");
    /* -n, --session switch */
    fprintf(stderr, _("Select XMMS session (Default: 0)"));
    fprintf(stderr, "\n-r, --rew		");
    /* -r, --rew switch */
    fprintf(stderr, _("Skip backwards in playlist"));
    fprintf(stderr, "\n-p, --play		");
    /* -p, --play switch */
    fprintf(stderr, _("Start playing current playlist"));
    fprintf(stderr, "\n-u, --pause		");
    /* -u, --pause switch */
    fprintf(stderr, _("Pause current song"));
    fprintf(stderr, "\n-s, --stop		");
    /* -s, --stop switch */
    fprintf(stderr, _("Stop current song"));
    fprintf(stderr, "\n-t, --play-pause	");
    /* -t, --play-pause switch */
    fprintf(stderr, _("Pause if playing, play otherwise"));
    fprintf(stderr, "\n-f, --fwd		");
    /* -f, --fwd switch */
    fprintf(stderr, _("Skip forward in playlist"));
    fprintf(stderr, "\n-e, --enqueue		");
    /* -e, --enqueue switch */
    fprintf(stderr, _("Don't clear the playlist"));
    fprintf(stderr, "\n-m, --show-main-window	");
    /* -m, --show-main-window switch */
    fprintf(stderr, _("Show the main window."));
    fprintf(stderr, "\n-i, --sm-client-id	");
    /* -i, --sm-client-id switch */
    fprintf(stderr, _("Previous session ID"));
    fprintf(stderr, "\n-v, --version		");
    /* -v, --version switch */
    fprintf(stderr, _("Print version number and exit."));
    fprintf(stderr, "\n\n");
    exit(0);
}

struct cmdlineopt{
    GList*   filenames;
    int      session;
    gboolean play, stop, pause, fwd, rew, play_pause;
    gboolean enqueue, mainwin, remote;
    char*    previous_session_id;
};

void parse_cmd_line(int argc, char** argv, struct cmdlineopt* opt)
{
    int   c, i;
    char* filename;

    memset(opt, 0, sizeof(struct cmdlineopt));
    opt->session = -1;

    while ((c = getopt_long(argc, argv, "hn:rpusfemvt", long_options, NULL)) != -1)
    {
        switch (c)
        {
        case 'h':
            display_usage();
            break;
        case 'n':
            opt->session = atoi(optarg);
            break;
        case 'r':
            opt->rew = TRUE;
            break;
        case 'p':
            opt->play = TRUE;
            break;
        case 'u':
            opt->pause = TRUE;
            break;
        case 's':
            opt->stop = TRUE;
            break;
        case 'f':
            opt->fwd = TRUE;
            break;
        case 't':
            opt->play_pause = TRUE;
            break;
        case 'm':
            opt->mainwin = TRUE;
            break;
        case 'e':
            opt->enqueue = TRUE;
            break;
        case 'v':
            printf("%s %s\n", PACKAGE, VERSION);
            exit(0);
            break;
        case 'i':
            opt->previous_session_id = g_strdup(optarg);
            break;
        }
    }

    for (i = optind; i < argc; i++)
    {
        if (argv[i][0] == '/' || strstr(argv[i], "://"))
        {
            filename = g_strdup(argv[i]);
        }
        else
        {
            char* tmp = g_get_current_dir();
            filename = g_strconcat(tmp, "/", argv[i], NULL);
            g_free(tmp);
        }

        opt->filenames = g_list_prepend(opt->filenames, filename);
    }

    opt->filenames = g_list_reverse(opt->filenames);
}

/*
 * local: opt->session is this process.  Commands that the main thread
 * acknowledges (see check_ctrlsocket()) must then be done directly: the
 * main thread would wait for its own acknowledgement.
 */
static void handle_cmd_line_options(struct cmdlineopt* opt, gboolean local)
{
    if (opt->session == -1)
    {
        opt->session = ctrlsocket_get_session_id();
    }

    if (opt->filenames != NULL)
    {
        GList* node;
        int    pos = 0;

        if (opt->enqueue && opt->play)
        {
            pos = xmms_remote_get_playlist_length(opt->session);
        }

        if (!opt->enqueue && local)
        {
            GDK_THREADS_ENTER();
            playlist_clear();
            mainwin_clear_song_info();
            mainwin_set_info_text();
            GDK_THREADS_LEAVE();
        }
        else if (!opt->enqueue)
        {
            xmms_remote_playlist_clear(opt->session);
        }

        xmms_remote_playlist_add(opt->session, opt->filenames);
        node = opt->filenames;

        while (node)
        {
            g_free(node->data);
            node = g_list_next(node);
        }

        g_list_free(opt->filenames);

        if (opt->enqueue && opt->play &&
            xmms_remote_get_playlist_length(opt->session) > pos)
        {
            xmms_remote_set_playlist_pos(opt->session, pos);
        }

        if (!opt->enqueue)
        {
            xmms_remote_play(opt->session);
        }
    }

    if (opt->rew)
    {
        xmms_remote_playlist_prev(opt->session);
    }

    if (opt->play)
    {
        xmms_remote_play(opt->session);
    }

    if (opt->pause)
    {
        xmms_remote_pause(opt->session);
    }

    if (opt->stop)
    {
        xmms_remote_stop(opt->session);
    }

    if (opt->fwd)
    {
        xmms_remote_playlist_next(opt->session);
    }

    if (opt->play_pause)
    {
        xmms_remote_play_pause(opt->session);
    }

    if (opt->mainwin)
    {
        xmms_remote_main_win_toggle(opt->session, TRUE);
    }
}

#ifndef __SANITIZE_ADDRESS__
void segfault_handler(int sig)
{
    (void) sig;

    if (write(STDERR_FILENO, segvmsg, strlen(segvmsg)))
    { }

    _exit(1);
}

#endif

static gboolean pposition_configure(GtkWidget* w, GdkEventConfigure* event, gpointer data)
{
    (void) event;
    (void) data;
    gint x, y;
    gdk_window_get_root_origin(gtk_widget_get_window(w), &x, &y);

    if (x != 0 || y != 0)
    {
        pposition_broken = TRUE;
    }

    gtk_widget_destroy(w);

    return FALSE;
}

void check_pposition(void)
{
    GtkWidget*      window;
    cairo_region_t* mask;

    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_wmclass(GTK_WINDOW(window), "XMMS_Player", "xmms");
    g_signal_connect(G_OBJECT(window), "configure_event",
                     G_CALLBACK(pposition_configure), NULL);
    gtk_window_move(GTK_WINDOW(window), 0, 0);
    gtk_widget_realize(window);

    gtk_widget_set_size_request(window, 1, 1);
    gdk_window_set_decorations(gtk_widget_get_window(window), 0);

    /* An empty shape makes the window invisible */
    mask = cairo_region_create();
    gtk_widget_shape_combine_region(window, mask);
    cairo_region_destroy(mask);

    gtk_widget_show(window);

    while (g_main_context_iteration(NULL, FALSE))
    { }
}

static void enable_x11r5_session_management(int argc, char** argv)
{
    (void) argc;
    /*
     * X11R5 Session Management
     *
     * Most of xmms' options does not make sense when we are
     * restarted, so we drop them all.
     */

    /* GdkAtom save_yourself; */
    /* Atom *temp, *temp2; */
    /* int i, n; */

    restart_argc    = 1;
    restart_argv    = g_malloc(sizeof(char*));
    restart_argv[0] = g_strdup(argv[0]);

    XSetCommand(GDK_DISPLAY_XDISPLAY(gdk_display_get_default()),
                GDK_WINDOW_XID(gtk_widget_get_window(mainwin)),
                restart_argv, restart_argc);
}

int main(int argc, char** argv)
{
    char*              filename;
    const char*        sm_client_id;
    struct cmdlineopt  options;
#if defined(HAVE_SCHED_SETSCHEDULER) && defined(HAVE_SCHED_GET_PRIORITY_MAX)
    struct sched_param sparam;
#endif
    gboolean           setuid_root = (geteuid() == 0 && getuid() != 0);

#ifdef ENABLE_NLS
    bindtextdomain(PACKAGE, LOCALEDIR);
    textdomain(PACKAGE);
#endif

#ifndef __SANITIZE_ADDRESS__
    segvmsg = g_strdup(_("\nSegmentation fault\n\n"
                         "You've probably found a bug in XMMS, sorry for that\n"));
    signal(SIGSEGV, segfault_handler);
#endif

    signal(SIGPIPE, SIG_IGN);     /* for controlsocket.c */

    parse_cmd_line(argc, argv, &options);

#if defined(HAVE_SRANDOMDEV)
    srandomdev();
#else
    srandom(time(NULL));
#endif

    /* are we not root but did we start setuid root? */
#if defined(HAVE_SCHED_SETSCHEDULER) && defined(HAVE_SCHED_GET_PRIORITY_MAX)

    if (setuid_root && seteuid(getuid()) < 0)
#else

    if (setuid_root && setuid(getuid()) < 0)
#endif
    {
        g_error("XMMS will not run with root privileges");
        // does not return
    }

    read_config();

#if defined(HAVE_SCHED_SETSCHEDULER) && defined(HAVE_SCHED_GET_PRIORITY_MAX)

    if (setuid_root)
    {
        if (seteuid(0) < 0)
        {
            g_error("cannot regain root privileges");
            // does not return
        }

        if (cfg.use_realtime)
        {
            sparam.sched_priority = sched_get_priority_max(SCHED_RR);
            sched_setscheduler(0, SCHED_RR, &sparam);
        }

        if (setuid(getuid()) < 0)
        {
            g_error("XMMS will not run as root");
            // does not return
        }
    }

#endif

    /*
     * The skinned windows position themselves, use window shapes
     * and talk to the window manager directly, which requires X11.
     */
    gdk_set_allowed_backends("x11");
    gdk_threads_init();

    if (!gtk_init_check(&argc, &argv))
    {
        if (argc < 2)
        {
            g_log(NULL, G_LOG_LEVEL_CRITICAL, "Unable to open display");
        }

        handle_cmd_line_options(&options, FALSE);
        exit(0);
    }

    make_xmms_dir();

    if (options.session != -1 || !setup_ctrlsocket())
    {
        handle_cmd_line_options(&options, FALSE);
        exit(0);
    }

    check_pposition();
    /*
     * The GtkApplication is only used for its action map and
     * keyboard accelerators; the main loop is still gtk_main().
     * XMMS has its own single instance handling (the control
     * socket), so the application is non-unique.
     */
    xmms_app = gtk_application_new("org.xmms.Xmms", G_APPLICATION_NON_UNIQUE);
    g_application_register(G_APPLICATION(xmms_app), NULL, NULL);

    sm_client_id = sm_init(argc, argv, options.previous_session_id);

    if (sm_client_id)
    {
        gdk_x11_set_sm_client_id(sm_client_id);
    }

    mainwin_create();

    /* User style overrides, the GTK+ 3 counterpart of ~/.xmms/gtkrc */
    filename = g_strconcat(g_get_home_dir(), "/.xmms/gtk.css", NULL);

    if (g_file_test(filename, G_FILE_TEST_EXISTS))
    {
        GtkCssProvider* provider = gtk_css_provider_new();

        if (gtk_css_provider_load_from_path(provider, filename, NULL))
        {
            gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
                                                      GTK_STYLE_PROVIDER(provider),
                                                      GTK_STYLE_PROVIDER_PRIORITY_USER);
        }

        g_object_unref(provider);
    }

    g_free(filename);

    /* Plugins might start threads that can call gtk */
    GDK_THREADS_ENTER();

    init_plugins();

    playlistwin_create();
    equalizerwin_create();
    init_skins();
    load_skin(cfg.skin);
    create_popups();
    create_prefs_window();
    util_read_menu_rc();
    read_volume(VOLSET_STARTUP);

    filename = g_strconcat(g_get_home_dir(), "/.xmms/xmms.m3u", NULL);
    playlist_load(filename);
    g_free(filename);
    playlist_set_position(cfg.playlist_position);
    GDK_THREADS_LEAVE();
    start_ctrlsocket();
    handle_cmd_line_options(&options, TRUE);
    GDK_THREADS_ENTER();
    mainwin_set_info_text();

    gtk_widget_show(mainwin);

    if (pposition_broken && cfg.player_x != -1 && cfg.save_window_position)
    {
        dock_set_uposition(mainwin, cfg.player_x, cfg.player_y);
    }

    if (!cfg.player_visible && (cfg.playlist_visible || cfg.equalizer_visible))
    {
        mainwin_real_hide();
    }
    else
    {
        mainwin_show(TRUE);
    }

    if (cfg.playlist_visible)
    {
        playlistwin_show(TRUE);
    }

    if (cfg.equalizer_visible)
    {
        equalizerwin_show(TRUE);
    }

    draw_main_window(TRUE);

    mainwin_timeout_tag = g_timeout_add(10, idle_func, NULL);
    playlist_start_get_info_thread();
#ifdef HAVE_MPRIS
    mpris_set_enabled(cfg.mpris);
#endif

    enable_x11r5_session_management(argc, argv);
    gtk_main();
    GDK_THREADS_LEAVE();

    return 0;
}
