/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2002  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
 *  Copyright (C) 1999-2003  Haavard Kvaalen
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
#include "xmms.h"
#include "libxmms/configfile.h"

GtkWidget*         equalizerwin;

static GtkWidget*  equalizerwin_load_window      = NULL;
static GtkWidget*  equalizerwin_load_auto_window = NULL;
static GtkWidget*  equalizerwin_save_window = NULL, * equalizerwin_save_entry;
static GtkWidget*  equalizerwin_save_auto_window = NULL, * equalizerwin_save_auto_entry;
static GtkWidget*  equalizerwin_delete_window      = NULL;
static GtkWidget*  equalizerwin_delete_auto_window = NULL;
static GtkWidget*  equalizerwin_configure_window   = NULL;

static GtkWidget*  eqconfwin_options_eqdf_entry, * eqconfwin_options_eqef_entry;

cairo_surface_t*   equalizerwin_bg, * equalizerwin_bg_dblsize;
XmmsGC*            equalizerwin_gc;

GList*             equalizerwin_wlist = NULL;

static TButton*    equalizerwin_on, * equalizerwin_auto;
extern TButton*    mainwin_eq;
static PButton*    equalizerwin_presets, * equalizerwin_shade;
PButton*           equalizerwin_close;
static EqGraph*    equalizerwin_graph;
static EqSlider*   equalizerwin_preamp, * equalizerwin_bands[10];
static HSlider*    equalizerwin_volume, * equalizerwin_balance;

static GMenuModel* equalizerwin_presets_menu;

gboolean           equalizerwin_focus = FALSE;

typedef struct
{
    gchar* name;
    gfloat preamp, bands[10];
}
EqualizerPreset;

static GList* equalizer_presets = NULL, * equalizer_auto_presets = NULL;

void       equalizerwin_presets_menu_cb(gpointer cb_data, guint action, GtkWidget* w);
GtkWidget* equalizerwin_create_conf_window(void);

enum
{
    EQUALIZER_PRESETS_LOAD_PRESET, EQUALIZER_PRESETS_LOAD_AUTOPRESET,
    EQUALIZER_PRESETS_LOAD_DEFAULT, EQUALIZER_PRESETS_LOAD_ZERO,
    EQUALIZER_PRESETS_LOAD_FROM_FILE, EQUALIZER_PRESETS_LOAD_FROM_WINAMPFILE,
    EQUALIZER_PRESETS_IMPORT_WINAMPFILE,
    EQUALIZER_PRESETS_SAVE_PRESET, EQUALIZER_PRESETS_SAVE_AUTOPRESET,
    EQUALIZER_PRESETS_SAVE_DEFAULT, EQUALIZER_PRESETS_SAVE_TO_FILE,
    EQUALIZER_PRESETS_SAVE_TO_WINAMPFILE, EQUALIZER_PRESETS_DELETE_PRESET,
    EQUALIZER_PRESETS_DELETE_AUTOPRESET, EQUALIZER_PRESETS_CONFIGURE
};

static const struct
{
    const gchar* action;
    gint         id;
}
equalizerwin_presets_actions[] =
{
    {"eq-load-preset",          EQUALIZER_PRESETS_LOAD_PRESET         },
    {"eq-load-autopreset",      EQUALIZER_PRESETS_LOAD_AUTOPRESET     },
    {"eq-load-default",         EQUALIZER_PRESETS_LOAD_DEFAULT        },
    {"eq-load-zero",            EQUALIZER_PRESETS_LOAD_ZERO           },
    {"eq-load-from-file",       EQUALIZER_PRESETS_LOAD_FROM_FILE      },
    {"eq-load-from-winampfile", EQUALIZER_PRESETS_LOAD_FROM_WINAMPFILE},
    {"eq-import-winampfile",    EQUALIZER_PRESETS_IMPORT_WINAMPFILE   },
    {"eq-save-preset",          EQUALIZER_PRESETS_SAVE_PRESET         },
    {"eq-save-autopreset",      EQUALIZER_PRESETS_SAVE_AUTOPRESET     },
    {"eq-save-default",         EQUALIZER_PRESETS_SAVE_DEFAULT        },
    {"eq-save-to-file",         EQUALIZER_PRESETS_SAVE_TO_FILE        },
    {"eq-save-to-winampfile",   EQUALIZER_PRESETS_SAVE_TO_WINAMPFILE  },
    {"eq-delete-preset",        EQUALIZER_PRESETS_DELETE_PRESET       },
    {"eq-delete-autopreset",    EQUALIZER_PRESETS_DELETE_AUTOPRESET   },
    {"eq-configure",            EQUALIZER_PRESETS_CONFIGURE           },
};

static void equalizerwin_presets_action(GSimpleAction* action, GVariant* param, gpointer data)
{
    (void) param;
    (void) data;

    const gchar* name = g_action_get_name(G_ACTION(action));
    guint        i;

    for (i = 0; i < G_N_ELEMENTS(equalizerwin_presets_actions); i++)
    {
        if (!strcmp(name, equalizerwin_presets_actions[i].action))
        {
            equalizerwin_presets_menu_cb(NULL, equalizerwin_presets_actions[i].id, NULL);
        }
    }
}

/* The presets menu; its items are "app.eq-*" actions */
static GMenuModel* equalizerwin_create_presets_menu(void)
{
    GMenu* menu = g_menu_new(), * sub, * s;
    guint  i;

    for (i = 0; i < G_N_ELEMENTS(equalizerwin_presets_actions); i++)
    {
        GSimpleAction* action = g_simple_action_new(equalizerwin_presets_actions[i].action, NULL);

        g_signal_connect(action, "activate", G_CALLBACK(equalizerwin_presets_action), NULL);
        g_action_map_add_action(G_ACTION_MAP(xmms_app), G_ACTION(action));
        g_object_unref(action);
    }

    sub = util_menu_new_submenu(menu, _("Load"));
    s   = util_menu_new_section(sub);
    util_menu_append(s, _("Preset"), "eq-load-preset", NULL);
    util_menu_append(s, _("Auto-load preset"), "eq-load-autopreset", NULL);
    util_menu_append(s, _("Default"), "eq-load-default", NULL);
    s = util_menu_new_section(sub);
    util_menu_append(s, _("Zero"), "eq-load-zero", NULL);
    s = util_menu_new_section(sub);
    util_menu_append(s, _("From file"), "eq-load-from-file", NULL);
    util_menu_append(s, _("From WinAMP EQF file"), "eq-load-from-winampfile", NULL);
    sub = util_menu_new_submenu(menu, _("Import"));
    util_menu_append(sub, _("WinAMP Presets"), "eq-import-winampfile", NULL);
    sub = util_menu_new_submenu(menu, _("Save"));
    s   = util_menu_new_section(sub);
    util_menu_append(s, _("Preset"), "eq-save-preset", NULL);
    util_menu_append(s, _("Auto-load preset"), "eq-save-autopreset", NULL);
    util_menu_append(s, _("Default"), "eq-save-default", NULL);
    s = util_menu_new_section(sub);
    util_menu_append(s, _("To file"), "eq-save-to-file", NULL);
    util_menu_append(s, _("To WinAMP EQF file"), "eq-save-to-winampfile", NULL);
    sub = util_menu_new_submenu(menu, _("Delete"));
    util_menu_append(sub, _("Preset"), "eq-delete-preset", NULL);
    util_menu_append(sub, _("Auto-load preset"), "eq-delete-autopreset", NULL);
    util_menu_append(menu, _("Configure Equalizer"), "eq-configure", NULL);
    return G_MENU_MODEL(menu);
}

void equalizerwin_set_shape_mask(void)
{
    if (cfg.show_wm_decorations)
    {
        return;
    }

    gtk_widget_shape_combine_region(equalizerwin,
                                    skin_get_mask(SKIN_MASK_EQ, EQUALIZER_DOUBLESIZE, cfg.equalizer_shaded));
}

void equalizerwin_set_doublesize(gboolean ds)
{
    gint height;

    if (cfg.equalizer_shaded)
    {
        height = 14;
    }
    else
    {
        height = 116;
    }

    equalizerwin_set_shape_mask();

    if (ds)
    {
        dock_resize(dock_window_list, equalizerwin, 550, height * 2);
    }
    else
    {
        dock_resize(dock_window_list, equalizerwin, 275, height);
    }

    draw_equalizer_window(TRUE);
}

void equalizerwin_set_shade_menu_cb(gboolean shaded)
{
    cfg.equalizer_shaded = shaded;

    equalizerwin_set_shape_mask();

    if (shaded)
    {
        dock_shade(dock_window_list, equalizerwin, 14 * (EQUALIZER_DOUBLESIZE + 1));
        pbutton_set_button_data(equalizerwin_shade, -1, 3, -1, 47);
        pbutton_set_skin_index1(equalizerwin_shade, SKIN_EQ_EX);
        pbutton_set_button_data(equalizerwin_close, 11, 38, 11, 47);
        pbutton_set_skin_index(equalizerwin_close, SKIN_EQ_EX);
        show_widget(equalizerwin_volume);
        show_widget(equalizerwin_balance);
    }
    else
    {
        dock_shade(dock_window_list, equalizerwin, 116 * (EQUALIZER_DOUBLESIZE + 1));
        pbutton_set_button_data(equalizerwin_shade, -1, 137, -1, 38);
        pbutton_set_skin_index1(equalizerwin_shade, SKIN_EQMAIN);
        pbutton_set_button_data(equalizerwin_close, 0, 116, 0, 125);
        pbutton_set_skin_index(equalizerwin_close, SKIN_EQMAIN);
        hide_widget(equalizerwin_volume);
        hide_widget(equalizerwin_balance);
    }

    draw_equalizer_window(TRUE);
}

void equalizerwin_shade_toggle(void)
{
    equalizerwin_set_shade(!cfg.equalizer_shaded);
}

void equalizerwin_set_shade(gboolean shaded)
{
    util_action_set_active("equalizer-shade", shaded);
}

void equalizerwin_raise(void)
{
    if (cfg.equalizer_visible)
    {
        gtk_window_present(GTK_WINDOW(equalizerwin));
    }
}

void equalizerwin_eq_changed(void)
{
    int i;

    cfg.equalizer_preamp = eqslider_get_position(equalizerwin_preamp);

    for (i = 0; i < 10; i++)
    {
        cfg.equalizer_bands[i] = eqslider_get_position(equalizerwin_bands[i]);
    }

    input_set_eq(cfg.equalizer_active, cfg.equalizer_preamp, cfg.equalizer_bands);
    draw_widget(equalizerwin_graph);
}

void equalizerwin_on_pushed(gboolean toggled)
{
    cfg.equalizer_active = toggled;
    equalizerwin_eq_changed();
}

void equalizerwin_presets_pushed(void)
{
    GdkModifierType modmask;
    gint            x, y;

    gdk_window_get_pointer(gdk_get_default_root_window(), &x, &y, &modmask);
    util_menu_popup(equalizerwin_presets_menu, x, y, 1, GDK_CURRENT_TIME);
}

void equalizerwin_auto_pushed(gboolean toggled)
{
    cfg.equalizer_autoload = toggled;
}

void draw_equalizer_window(gboolean force)
{
    gboolean redraw;

    lock_widget_list(equalizerwin_wlist);

    if (force)
    {
        skin_draw_pixmap(equalizerwin_bg, equalizerwin_gc, SKIN_EQMAIN,
                         0, 0, 0, 0, 275, 116);

        if (equalizerwin_focus || !cfg.dim_titlebar)
        {
            if (!cfg.equalizer_shaded)
            {
                skin_draw_pixmap(equalizerwin_bg, equalizerwin_gc,
                                 SKIN_EQMAIN, 0, 134, 0, 0, 275, 14);
            }
            else
            {
                skin_draw_pixmap(equalizerwin_bg, equalizerwin_gc,
                                 SKIN_EQ_EX, 0, 0, 0, 0, 275, 14);
            }
        }
        else
        {
            if (!cfg.equalizer_shaded)
            {
                skin_draw_pixmap(equalizerwin_bg, equalizerwin_gc,
                                 SKIN_EQMAIN, 0, 149, 0, 0, 275, 14);
            }
            else
            {
                skin_draw_pixmap(equalizerwin_bg, equalizerwin_gc,
                                 SKIN_EQ_EX, 0, 15, 0, 0, 275, 14);
            }
        }

        draw_widget_list(equalizerwin_wlist, &redraw, TRUE);
    }
    else
    {
        draw_widget_list(equalizerwin_wlist, &redraw, FALSE);
    }

    if (force || redraw)
    {
        GList*  wl;
        Widget* w;

        if (force)
        {
            gtk_widget_queue_draw(equalizerwin);
            clear_widget_list_redraw(equalizerwin_wlist);
        }
        else
        {
            for (wl = equalizerwin_wlist; wl; wl = wl->next)
            {
                w = (Widget*) wl->data;

                if (w->redraw && w->visible)
                {
                    xmms_window_invalidate(equalizerwin, w->x, w->y, w->width, w->height,
                                           EQUALIZER_DOUBLESIZE);
                    w->redraw = FALSE;
                }
            }
        }
    }

    unlock_widget_list(equalizerwin_wlist);
}

static gboolean inside_sensitive_widgets(gint x, gint y)
{
    return (inside_widget(x, y, equalizerwin_on) ||
            inside_widget(x, y, equalizerwin_auto) ||
            inside_widget(x, y, equalizerwin_presets) ||
            inside_widget(x, y, equalizerwin_close) ||
            inside_widget(x, y, equalizerwin_shade) ||
            inside_widget(x, y, equalizerwin_preamp) ||
            inside_widget(x, y, equalizerwin_bands[0]) ||
            inside_widget(x, y, equalizerwin_bands[1]) ||
            inside_widget(x, y, equalizerwin_bands[2]) ||
            inside_widget(x, y, equalizerwin_bands[3]) ||
            inside_widget(x, y, equalizerwin_bands[4]) ||
            inside_widget(x, y, equalizerwin_bands[5]) ||
            inside_widget(x, y, equalizerwin_bands[6]) ||
            inside_widget(x, y, equalizerwin_bands[7]) ||
            inside_widget(x, y, equalizerwin_bands[8]) ||
            inside_widget(x, y, equalizerwin_bands[9]) ||
            inside_widget(x, y, equalizerwin_volume) ||
            inside_widget(x, y, equalizerwin_balance));
}

static gboolean equalizerwin_scroll(GtkWidget* widget, GdkEventScroll* event, gpointer callback_data)
{
    (void) callback_data;
    GdkEventButton     button;
    GdkScrollDirection direction = event->direction;

    if (direction != GDK_SCROLL_UP && direction != GDK_SCROLL_DOWN)
    {
        return FALSE;
    }

    memset(&button, 0, sizeof(button));
    button.type   = GDK_BUTTON_PRESS;
    button.window = event->window;
    button.time   = event->time;
    button.x      = event->x;
    button.y      = event->y;
    button.state  = event->state;
    button.button = direction == GDK_SCROLL_UP ? 4 : 5;

    if (cfg.doublesize && cfg.eq_doublesize_linked)
    {
        button.x /= 2;
        button.y /= 2;
    }

    handle_press_cb(equalizerwin_wlist, widget, &button);
    return TRUE;
}

gboolean equalizerwin_press(GtkWidget* widget, GdkEventButton* event, gpointer callback_data)
{
    (void) callback_data;

    gboolean grab = TRUE;

    if (cfg.doublesize && cfg.eq_doublesize_linked)
    {
        event->x /= 2;
        event->y /= 2;
    }

    if (event->button == 1 && event->type == GDK_BUTTON_PRESS &&
        ((cfg.easy_move || cfg.equalizer_shaded || event->y < 14) &&
         !inside_sensitive_widgets(event->x, event->y)))
    {
        equalizerwin_raise();
        dock_move_press(dock_window_list, equalizerwin, event, FALSE);
    }
    else if (event->button == 1 && event->type == GDK_2BUTTON_PRESS && event->y < 14)
    {
        equalizerwin_set_shade(!cfg.equalizer_shaded);

        if (dock_is_moving(equalizerwin))
        {
            dock_move_release(equalizerwin);
        }
    }
    else if (event->button == 3 &&
             !(inside_widget(event->x, event->y, equalizerwin_on) ||
               inside_widget(event->x, event->y, equalizerwin_auto)))
    {
        /*
         * Pop up the main menu a few pixels down to avoid
         * anything to be selected initially.
         */
        util_menu_popup(mainwin_general_menu, event->x_root, event->y_root + 2, 3, event->time);
        grab = FALSE;
    }
    else
    {
        handle_press_cb(equalizerwin_wlist, widget, event);
        draw_equalizer_window(FALSE);
    }

    if (grab)
    {
        gdk_pointer_grab(gtk_widget_get_window(equalizerwin), FALSE,
                         GDK_BUTTON_MOTION_MASK | GDK_BUTTON_RELEASE_MASK,
                         NULL, NULL, GDK_CURRENT_TIME);
    }

    return TRUE;
}

gboolean equalizerwin_motion(GtkWidget* widget, GdkEventMotion* event, gpointer callback_data)
{
    (void) callback_data;

    if (cfg.doublesize && cfg.eq_doublesize_linked)
    {
        event->x /= 2;
        event->y /= 2;
    }

    if (dock_is_moving(equalizerwin))
    {
        dock_move_motion(equalizerwin, event);
    }
    else
    {
        handle_motion_cb(equalizerwin_wlist, widget, event);
        draw_main_window(FALSE);
    }

    return TRUE;
}

gboolean equalizerwin_release(GtkWidget* widget, GdkEventButton* event, gpointer callback_data)
{
    (void) callback_data;

    gdk_pointer_ungrab(GDK_CURRENT_TIME);
    gdk_flush();

    if (dock_is_moving(equalizerwin))
    {
        dock_move_release(equalizerwin);
    }
    else
    {
        handle_release_cb(equalizerwin_wlist, widget, event);
        draw_equalizer_window(FALSE);
    }

    return TRUE;
}

gboolean equalizerwin_focus_in(GtkWidget* widget, GdkEvent* event, gpointer callback_data)
{
    (void) widget;
    (void) event;
    (void) callback_data;

    equalizerwin_close->pb_allow_draw = TRUE;
    equalizerwin_shade->pb_allow_draw = TRUE;
    equalizerwin_focus                = TRUE;
    draw_equalizer_window(TRUE);
    return FALSE;
}

gboolean equalizerwin_focus_out(GtkWidget* widget, GdkEventButton* event, gpointer callback_data)
{
    (void) widget;
    (void) event;
    (void) callback_data;

    equalizerwin_close->pb_allow_draw = FALSE;
    equalizerwin_shade->pb_allow_draw = FALSE;
    equalizerwin_focus                = FALSE;
    draw_equalizer_window(TRUE);
    return FALSE;
}

gboolean equalizerwin_keypress(GtkWidget* w, GdkEventKey* event, gpointer data)
{
    (void) w;
    (void) data;

    if (!cfg.equalizer_shaded)
    {
        gtk_widget_event(mainwin, (GdkEvent*) event);
        return TRUE;
    }

    switch (event->keyval)
    {
    case GDK_KEY_Left:
    case GDK_KEY_KP_Left:
        mainwin_set_balance_diff(-4);
        break;
    case GDK_KEY_Right:
    case GDK_KEY_KP_Right:
        mainwin_set_balance_diff(4);
        break;
    default:
        gtk_widget_event(mainwin, (GdkEvent*) event);
        break;
    }

    return TRUE;
}

static gboolean equalizerwin_configure(GtkWidget* window, GdkEventConfigure* event, gpointer data)
{
    (void) event;
    (void) data;

    if (!gtk_widget_get_visible(window))
    {
        return FALSE;
    }

    gdk_window_get_root_origin(gtk_widget_get_window(window),
                               &cfg.equalizer_x, &cfg.equalizer_y);
    return FALSE;
}

static gboolean equalizerwin_draw(GtkWidget* widget, cairo_t* cr, gpointer data)
{
    (void) widget;
    (void) data;

    xmms_paint_surface(cr, equalizerwin_bg, EQUALIZER_DOUBLESIZE);
    return TRUE;
}

void equalizerwin_close_cb(void)
{
    equalizerwin_show(FALSE);
}

int equalizerwin_delete(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;

    equalizerwin_show(FALSE);
    return TRUE;
}

static GList* equalizerwin_read_presets(gchar* fname)
{
    gchar*           filename, * name;
    ConfigFile*      cfgfile;
    GList*           list = NULL;
    gint             i, p = 0;
    EqualizerPreset* preset;

    filename = g_strdup_printf("%s/.xmms/%s", g_get_home_dir(), fname);

    if ((cfgfile = xmms_cfg_open_file(filename)) == NULL)
    {
        g_free(filename);
        return NULL;
    }

    g_free(filename);

    for (;;)
    {
        gchar section[21];

        sprintf(section, "Preset%d", p++);

        if (xmms_cfg_read_string(cfgfile, "Presets", section, &name))
        {
            preset       = g_malloc0(sizeof(EqualizerPreset));
            preset->name = name;
            xmms_cfg_read_float(cfgfile, name, "Preamp",
                                &preset->preamp);

            for (i = 0; i < 10; i++)
            {
                gchar band[7];
                sprintf(band, "Band%d", i);
                xmms_cfg_read_float(cfgfile, name, band,
                                    &preset->bands[i]);
            }

            list = g_list_prepend(list, preset);
        }
        else
        {
            break;
        }
    }

    list = g_list_reverse(list);
    xmms_cfg_free(cfgfile);
    return list;
}

gint equalizerwin_volume_frame_cb(gint pos)
{
    if (equalizerwin_volume)
    {
        if (pos < 32)
        {
            equalizerwin_volume->hs_knob_nx = equalizerwin_volume->hs_knob_px = 1;
        }
        else if (pos < 63)
        {
            equalizerwin_volume->hs_knob_nx = equalizerwin_volume->hs_knob_px = 4;
        }
        else
        {
            equalizerwin_volume->hs_knob_nx = equalizerwin_volume->hs_knob_px = 7;
        }
    }

    return 1;
}

void equalizerwin_volume_motion_cb(gint pos)
{
    gint v = (gint) rint(pos * 100 / 94.0);
    mainwin_adjust_volume_motion(v);
    mainwin_set_volume_slider(v);
}

void equalizerwin_volume_release_cb(gint pos)
{
    (void) pos;

    mainwin_adjust_volume_release();
}

gint equalizerwin_balance_frame_cb(gint pos)
{
    if (equalizerwin_balance)
    {
        if (pos < 13)
        {
            equalizerwin_balance->hs_knob_nx = equalizerwin_balance->hs_knob_px = 11;
        }
        else if (pos < 26)
        {
            equalizerwin_balance->hs_knob_nx = equalizerwin_balance->hs_knob_px = 14;
        }
        else
        {
            equalizerwin_balance->hs_knob_nx = equalizerwin_balance->hs_knob_px = 17;
        }
    }

    return 1;
}

void equalizerwin_balance_motion_cb(gint pos)
{
    gint b;
    pos = MIN(pos, 38);    /* The skin uses a even number of pixels
                            * for the balance-slider *sigh* */
    b   = (gint) rint((pos - 19) * 100 / 19.0);
    mainwin_adjust_balance_motion(b);
    mainwin_set_balance_slider(b);
}

void equalizerwin_balance_release_cb(gint pos)
{
    (void) pos;

    mainwin_adjust_balance_release();
}

void equalizerwin_set_balance_slider(gint percent)
{
    hslider_set_position(equalizerwin_balance, (gint) rint((percent * 19 / 100.0) + 19));
}

void equalizerwin_set_volume_slider(gint percent)
{
    hslider_set_position(equalizerwin_volume, (gint) rint(percent * 94 / 100.0));
}

static void equalizerwin_create_widgets(void)
{
    int i;

    equalizerwin_on = create_tbutton(&equalizerwin_wlist,
                                     equalizerwin_bg,
                                     equalizerwin_gc,
                                     14,
                                     18,
                                     25,
                                     12,
                                     10,
                                     119,
                                     128,
                                     119,
                                     69,
                                     119,
                                     187,
                                     119,
                                     equalizerwin_on_pushed,
                                     SKIN_EQMAIN);
    tbutton_set_toggled(equalizerwin_on, cfg.equalizer_active);
    equalizerwin_auto = create_tbutton(&equalizerwin_wlist,
                                       equalizerwin_bg,
                                       equalizerwin_gc,
                                       39,
                                       18,
                                       33,
                                       12,
                                       35,
                                       119,
                                       153,
                                       119,
                                       94,
                                       119,
                                       212,
                                       119,
                                       equalizerwin_auto_pushed,
                                       SKIN_EQMAIN);
    tbutton_set_toggled(equalizerwin_auto, cfg.equalizer_autoload);
    equalizerwin_presets = create_pbutton(&equalizerwin_wlist,
                                          equalizerwin_bg,
                                          equalizerwin_gc,
                                          217,
                                          18,
                                          44,
                                          12,
                                          224,
                                          164,
                                          224,
                                          176,
                                          equalizerwin_presets_pushed,
                                          SKIN_EQMAIN);
    equalizerwin_close = create_pbutton(&equalizerwin_wlist,
                                        equalizerwin_bg,
                                        equalizerwin_gc,
                                        264,
                                        3,
                                        9,
                                        9,
                                        0,
                                        116,
                                        0,
                                        125,
                                        equalizerwin_close_cb,
                                        SKIN_EQMAIN);
    equalizerwin_close->pb_allow_draw = FALSE;

    equalizerwin_shade                = create_pbutton_ex(&equalizerwin_wlist,
                                                          equalizerwin_bg,
                                                          equalizerwin_gc,
                                                          254,
                                                          3,
                                                          9,
                                                          9,
                                                          254,
                                                          137,
                                                          1,
                                                          38,
                                                          equalizerwin_shade_toggle,
                                                          SKIN_EQMAIN,
                                                          SKIN_EQ_EX);
    equalizerwin_shade->pb_allow_draw = FALSE;

    equalizerwin_graph                = create_eqgraph(&equalizerwin_wlist, equalizerwin_bg, equalizerwin_gc, 86, 17);
    equalizerwin_preamp               = create_eqslider(&equalizerwin_wlist, equalizerwin_bg, equalizerwin_gc, 21, 38);
    eqslider_set_position(equalizerwin_preamp,
                          cfg.equalizer_preamp);

    for (i = 0; i < 10; i++)
    {
        equalizerwin_bands[i] = create_eqslider(&equalizerwin_wlist, equalizerwin_bg, equalizerwin_gc, 78 + (i * 18),
                                                38);
        eqslider_set_position(equalizerwin_bands[i], cfg.equalizer_bands[i]);
    }

    equalizerwin_volume = create_hslider(&equalizerwin_wlist,
                                         equalizerwin_bg,
                                         equalizerwin_gc,
                                         61,
                                         4,
                                         97,
                                         8,
                                         1,
                                         30,
                                         1,
                                         30,
                                         3,
                                         7,
                                         4,
                                         61,
                                         0,
                                         94,
                                         equalizerwin_volume_frame_cb,
                                         equalizerwin_volume_motion_cb,
                                         equalizerwin_volume_release_cb,
                                         SKIN_EQ_EX);
    equalizerwin_balance = create_hslider(&equalizerwin_wlist,
                                          equalizerwin_bg,
                                          equalizerwin_gc,
                                          164,
                                          4,
                                          42,
                                          8,
                                          11,
                                          30,
                                          11,
                                          30,
                                          3,
                                          7,
                                          4,
                                          164,
                                          0,
                                          39,
                                          equalizerwin_balance_frame_cb,
                                          equalizerwin_balance_motion_cb,
                                          equalizerwin_balance_release_cb,
                                          SKIN_EQ_EX);

    if (!cfg.equalizer_shaded)
    {
        hide_widget(equalizerwin_volume);
        hide_widget(equalizerwin_balance);
    }
    else
    {
        pbutton_set_button_data(equalizerwin_shade, -1, 3, -1, 47);
        pbutton_set_skin_index1(equalizerwin_shade, SKIN_EQ_EX);
        pbutton_set_button_data(equalizerwin_close, 11, 38, 11, 47);
        pbutton_set_skin_index(equalizerwin_close, SKIN_EQ_EX);
    }
}

static void equalizerwin_create_gtk(void)
{
    equalizerwin = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    dock_add_window(dock_window_list, equalizerwin);
    gtk_widget_set_app_paintable(equalizerwin, TRUE);
    gtk_window_set_resizable(GTK_WINDOW(equalizerwin), FALSE);
    gtk_window_set_title(GTK_WINDOW(equalizerwin), _("XMMS Equalizer"));
    gtk_window_set_wmclass(GTK_WINDOW(equalizerwin), "XMMS_Equalizer", "xmms");
    gtk_window_set_transient_for(GTK_WINDOW(equalizerwin), GTK_WINDOW(mainwin));

    if (cfg.equalizer_x != -1 && cfg.save_window_position)
    {
        dock_set_uposition(equalizerwin, cfg.equalizer_x, cfg.equalizer_y);
    }

    if (cfg.doublesize && cfg.eq_doublesize_linked)
    {
        gtk_widget_set_size_request(equalizerwin, 550, (cfg.equalizer_shaded ? 28 : 232));
    }
    else
    {
        gtk_widget_set_size_request(equalizerwin, 275, (cfg.equalizer_shaded ? 14 : 116));
    }

    if (!cfg.show_wm_decorations)
    {
        gtk_window_set_decorated(GTK_WINDOW(equalizerwin), FALSE);
    }

    gtk_widget_set_events(equalizerwin,
                          GDK_SCROLL_MASK | GDK_FOCUS_CHANGE_MASK | GDK_BUTTON_MOTION_MASK | GDK_BUTTON_PRESS_MASK |
                          GDK_BUTTON_RELEASE_MASK);
    gtk_widget_realize(equalizerwin);
    hint_set_skip_winlist(equalizerwin);
    util_set_cursor(equalizerwin);
    gtk_window_set_application(GTK_WINDOW(equalizerwin), xmms_app);

    g_signal_connect(G_OBJECT(equalizerwin), "delete_event",
                     G_CALLBACK(equalizerwin_delete), NULL);
    g_signal_connect(G_OBJECT(equalizerwin), "button_press_event",
                     G_CALLBACK(equalizerwin_press), NULL);
    g_signal_connect(G_OBJECT(equalizerwin), "scroll_event",
                     G_CALLBACK(equalizerwin_scroll), NULL);
    g_signal_connect(G_OBJECT(equalizerwin), "button_release_event",
                     G_CALLBACK(equalizerwin_release), NULL);
    g_signal_connect(G_OBJECT(equalizerwin), "motion_notify_event",
                     G_CALLBACK(equalizerwin_motion), NULL);
    g_signal_connect(G_OBJECT(equalizerwin), "focus_in_event",
                     G_CALLBACK(equalizerwin_focus_in), NULL);
    g_signal_connect(G_OBJECT(equalizerwin), "focus_out_event",
                     G_CALLBACK(equalizerwin_focus_out), NULL);
    g_signal_connect(G_OBJECT(equalizerwin), "configure_event",
                     G_CALLBACK(equalizerwin_configure), NULL);
    g_signal_connect(G_OBJECT(equalizerwin), "draw",
                     G_CALLBACK(equalizerwin_draw), NULL);
    g_signal_connect(G_OBJECT(equalizerwin), "key-press-event",
                     G_CALLBACK(equalizerwin_keypress), NULL);
}

void equalizerwin_create(void)
{
    equalizerwin_presets_menu = equalizerwin_create_presets_menu();
    equalizer_presets         = equalizerwin_read_presets("eq.preset");
    equalizer_auto_presets    = equalizerwin_read_presets("eq.auto_preset");

    equalizerwin_bg           = xmms_pixmap_new(275, 116);
    equalizerwin_create_gtk();
    equalizerwin_gc           = xmms_gc_new();
    equalizerwin_create_widgets();
}

void equalizerwin_recreate(void)
{
    dock_window_list = g_list_remove(dock_window_list, equalizerwin);
    gtk_widget_destroy(equalizerwin);
    equalizerwin_create_gtk();

    equalizerwin_set_shape_mask();
}

void equalizerwin_show(gboolean show)
{
    util_action_set_active("show-equalizer", show);
}

void equalizerwin_real_show(void)
{
    /*
     * This function should only be called from the
     * main menu signal handler
     */
    if (!pposition_broken && cfg.equalizer_x != -1 &&
        cfg.save_window_position && cfg.show_wm_decorations)
    {
        dock_set_uposition(equalizerwin, cfg.equalizer_x, cfg.equalizer_y);
    }

    gtk_widget_show(equalizerwin);

    if (pposition_broken && cfg.equalizer_x != -1 && cfg.save_window_position)
    {
        dock_set_uposition(equalizerwin, cfg.equalizer_x, cfg.equalizer_y);
    }

    if (cfg.doublesize && cfg.eq_doublesize_linked)
    {
        gtk_widget_set_size_request(equalizerwin, 550, (cfg.equalizer_shaded ? 28 : 232));
    }
    else
    {
        gtk_widget_set_size_request(equalizerwin, 275, (cfg.equalizer_shaded ? 14 : 116));
    }

    gdk_flush();
    draw_equalizer_window(TRUE);
    cfg.equalizer_visible = TRUE;
    tbutton_set_toggled(mainwin_eq, TRUE);
    hint_set_always(cfg.always_on_top);
    hint_set_sticky(cfg.sticky);
    hint_set_skip_winlist(equalizerwin);
}

void equalizerwin_real_hide(void)
{
    /*
     * This function should only be called from the
     * main menu signal handler
     */
    gtk_widget_hide(equalizerwin);
    cfg.equalizer_visible = FALSE;
    tbutton_set_toggled(mainwin_eq, FALSE);
}

static EqualizerPreset* equalizerwin_find_preset(GList* list, gchar* name)
{
    GList*           node = list;
    EqualizerPreset* preset;

    while (node)
    {
        preset = node->data;

        if (!strcasecmp(preset->name, name))
        {
            return preset;
        }

        node = g_list_next(node);
    }

    return NULL;
}

static void equalizerwin_write_preset_file(GList* list, gchar* fname)
{
    gchar*           filename, * tmp;
    gint             i, p;
    EqualizerPreset* preset;
    ConfigFile*      cfgfile;
    GList*           node;

    cfgfile = xmms_cfg_new();
    p       = 0;
    node    = list;

    while (node)
    {
        preset = node->data;
        tmp    = g_strdup_printf("Preset%d", p++);
        xmms_cfg_write_string(cfgfile, "Presets", tmp, preset->name);
        g_free(tmp);
        xmms_cfg_write_float(cfgfile, preset->name, "Preamp", preset->preamp);

        for (i = 0; i < 10; i++)
        {
            tmp = g_strdup_printf("Band%d\n", i);
            xmms_cfg_write_float(cfgfile, preset->name, tmp, preset->bands[i]);
            g_free(tmp);
        }

        node = g_list_next(node);
    }

    filename = g_strdup_printf("%s/.xmms/%s", g_get_home_dir(), fname);
    xmms_cfg_write_file(cfgfile, filename);
    xmms_cfg_free(cfgfile);
    g_free(filename);
}

static gboolean equalizerwin_load_preset(GList* list, gchar* name)
{
    EqualizerPreset* preset;
    gint             i;

    if ((preset = equalizerwin_find_preset(list, name)) != NULL)
    {
        eqslider_set_position(equalizerwin_preamp, preset->preamp);

        for (i = 0; i < 10; i++)
        {
            eqslider_set_position(equalizerwin_bands[i], preset->bands[i]);
        }

        equalizerwin_eq_changed();
        return TRUE;
    }

    return FALSE;
}

static GList* equalizerwin_save_preset(GList* list, gchar* name, gchar* fname)
{
    gint             i;
    EqualizerPreset* preset;

    if (!(preset = equalizerwin_find_preset(list, name)))
    {
        preset       = g_malloc(sizeof(EqualizerPreset));
        preset->name = g_strdup(name);
        list         = g_list_append(list, preset);
    }

    preset->preamp = eqslider_get_position(equalizerwin_preamp);

    for (i = 0; i < 10; i++)
    {
        preset->bands[i] = eqslider_get_position(equalizerwin_bands[i]);
    }

    equalizerwin_write_preset_file(list, fname);

    return list;
}

static GList* equalizerwin_delete_preset(GList* list, gchar* name, gchar* fname)
{
    EqualizerPreset* preset;
    GList*           node;

    if ((preset = equalizerwin_find_preset(list, name)) && (node = g_list_find(list, preset)))
    {
        list = g_list_remove_link(list, node);
        g_free(preset->name);
        g_free(preset);
        g_list_free_1(node);

        equalizerwin_write_preset_file(list, fname);
    }

    return list;
}

static GList* equalizerwin_import_winamp_eqf(FILE* file)
{
    gchar            header[31];
    gchar            tmp[258];
    gchar            bands[11];
    gint             i    = 0;
    GList*           list = NULL;
    EqualizerPreset* preset;

    tmp[257] = '\0';

    if (fread(header, 1, 31, file) != 31)
    {
        return list;
    }

    if (!strncmp(header, "Winamp EQ library file v1.1", 27))
    {
        while (fread(tmp, 1, 257, file) == 257)
        {
            gchar* ptr;
            preset = g_malloc(sizeof(EqualizerPreset));

            if (fread(bands, 1, 11, file) != 11)
            {
                g_free(preset);
                break;
            }

            preset->name   = g_strdup(tmp);
            preset->preamp =  20.0 - ((bands[10] * 40.0) / 64);

            while ((ptr = strpbrk(preset->name, "]\r\n")) != NULL)
            {
                *ptr = ' ';
            }

            for (i = 0; i < 10; i++)
            {
                preset->bands[i] = 20.0 - ((bands[i] * 40.0) / 64);
            }

            list = g_list_prepend(list, preset);
        }
    }

    list = g_list_reverse(list);
    return list;
}

static void equalizerwin_read_winamp_eqf(FILE* file)
{
    gchar  header[31];
    guchar bands[11];
    gint   i;

    if (fread(header, 1, 31, file) != 31)
    {
        return;
    }

    if (!strncmp(header, "Winamp EQ library file v1.1", 27))
    {
        if (fseek(file, 257, SEEK_CUR) == -1)           /* Skip name */
        {
            return;
        }

        if (fread(bands, 1, 11, file) != 11)
        {
            return;
        }

        eqslider_set_position(equalizerwin_preamp, 20.0 - ((bands[10] * 40.0) / 63.0));

        for (i = 0; i < 10; i++)
        {
            eqslider_set_position(equalizerwin_bands[i], 20.0 - ((bands[i] * 40.0) / 64.0));
        }
    }

    equalizerwin_eq_changed();
}

static void equalizerwin_read_xmms_preset(ConfigFile* cfgfile)
{
    gfloat val;
    gint   i;

    if (xmms_cfg_read_float(cfgfile, "Equalizer preset", "Preamp", &val))
    {
        eqslider_set_position(equalizerwin_preamp, val);
    }

    for (i = 0; i < 10; i++)
    {
        gchar tmp[7];
        sprintf(tmp, "Band%d", i);

        if (xmms_cfg_read_float(cfgfile, "Equalizer preset", tmp, &val))
        {
            eqslider_set_position(equalizerwin_bands[i], val);
        }
    }

    equalizerwin_eq_changed();
}

/*
 * The preset list windows use a GtkTreeView with a single column of
 * preset names.
 */

static gchar* equalizerwin_list_get_selected(GtkTreeView* view)
{
    GtkTreeSelection* sel = gtk_tree_view_get_selection(view);
    GList*            rows;
    GtkTreeModel*     model;
    GtkTreeIter       iter;
    gchar*            text = NULL;

    rows = gtk_tree_selection_get_selected_rows(sel, &model);

    if (rows && gtk_tree_model_get_iter(model, &iter, rows->data))
    {
        gtk_tree_model_get(model, &iter, 0, &text, -1);
    }

    g_list_free_full(rows, (GDestroyNotify) gtk_tree_path_free);
    return text;
}

/* Remove the selected rows, calling 'func' for each name */
static void equalizerwin_list_delete_selected(GtkTreeView* view, void(*func) (const gchar* name))
{
    GtkTreeSelection* sel = gtk_tree_view_get_selection(view);
    GtkTreeModel*     model;
    GList*            rows, * refs = NULL, * node;

    rows = gtk_tree_selection_get_selected_rows(sel, &model);

    for (node = rows; node; node = node->next)
    {
        refs = g_list_prepend(refs, gtk_tree_row_reference_new(model, node->data));
    }

    g_list_free_full(rows, (GDestroyNotify) gtk_tree_path_free);

    for (node = refs; node; node = node->next)
    {
        GtkTreePath* path = gtk_tree_row_reference_get_path(node->data);
        GtkTreeIter  iter;
        gchar*       text;

        if (path && gtk_tree_model_get_iter(model, &iter, path))
        {
            gtk_tree_model_get(model, &iter, 0, &text, -1);
            func(text);
            g_free(text);
            gtk_list_store_remove(GTK_LIST_STORE(model), &iter);
        }

        gtk_tree_path_free(path);
        gtk_tree_row_reference_free(node->data);
    }

    g_list_free(refs);
}

static void equalizerwin_save_ok(GtkWidget* widget, gpointer data)
{
    (void) widget;
    (void) data;

    const gchar* text;

    text = gtk_entry_get_text(GTK_ENTRY(equalizerwin_save_entry));

    if (strlen(text) != 0)
    {
        equalizer_presets = equalizerwin_save_preset(equalizer_presets, (gchar*) text, "eq.preset");
    }

    gtk_widget_destroy(equalizerwin_save_window);
}

static void equalizerwin_load_ok(GtkWidget* widget, gpointer data)
{
    (void) widget;

    gchar* text;

    if (data && (text = equalizerwin_list_get_selected(GTK_TREE_VIEW(data))) != NULL)
    {
        equalizerwin_load_preset(equalizer_presets, text);
        g_free(text);
    }

    gtk_widget_destroy(equalizerwin_load_window);
}

static void equalizerwin_delete_one(const gchar* name)
{
    equalizer_presets = equalizerwin_delete_preset(equalizer_presets, (gchar*) name, "eq.preset");
}

static void equalizerwin_delete_delete(GtkWidget* widget, gpointer data)
{
    (void) widget;

    g_return_if_fail(data != NULL);
    equalizerwin_list_delete_selected(GTK_TREE_VIEW(data), equalizerwin_delete_one);
}

static void equalizerwin_save_auto_ok(GtkWidget* widget, gpointer data)
{
    (void) widget;
    (void) data;

    const gchar* text;

    text = gtk_entry_get_text(GTK_ENTRY(equalizerwin_save_auto_entry));

    if (strlen(text) != 0)
    {
        equalizer_auto_presets = equalizerwin_save_preset(equalizer_auto_presets, (gchar*) text, "eq.auto_preset");
    }

    gtk_widget_destroy(equalizerwin_save_auto_window);
}

static void equalizerwin_load_auto_ok(GtkWidget* widget, gpointer data)
{
    (void) widget;

    gchar* text;

    if (data && (text = equalizerwin_list_get_selected(GTK_TREE_VIEW(data))) != NULL)
    {
        equalizerwin_load_preset(equalizer_auto_presets, text);
        g_free(text);
    }

    gtk_widget_destroy(equalizerwin_load_auto_window);
}

static void equalizerwin_delete_auto_one(const gchar* name)
{
    equalizer_auto_presets = equalizerwin_delete_preset(equalizer_auto_presets, (gchar*) name, "eq.auto_preset");
}

static void equalizerwin_delete_auto_delete(GtkWidget* widget, gpointer data)
{
    (void) widget;

    g_return_if_fail(data != NULL);
    equalizerwin_list_delete_selected(GTK_TREE_VIEW(data), equalizerwin_delete_auto_one);
}

static void equalizerwin_load_filesel_ok(const gchar* filename, gpointer data)
{
    (void) data;
    ConfigFile* cfgfile;

    if ((cfgfile = xmms_cfg_open_file((gchar*) filename)) != NULL)
    {
        equalizerwin_read_xmms_preset(cfgfile);
        xmms_cfg_free(cfgfile);
    }
}

static void equalizerwin_import_winamp_filesel_ok(const gchar* filename, gpointer data)
{
    (void) data;
    FILE* file;

    if ((file = fopen(filename, "rb")) != NULL)
    {
        equalizer_presets = g_list_concat(equalizer_presets,
                                          equalizerwin_import_winamp_eqf(file));
        equalizerwin_write_preset_file(equalizer_presets, "eq.preset");

        fclose(file);
    }
}

static void equalizerwin_load_winamp_filesel_ok(const gchar* filename, gpointer data)
{
    (void) data;
    FILE* file;

    if ((file = fopen(filename, "rb")) != NULL)
    {
        equalizerwin_read_winamp_eqf(file);
        fclose(file);
    }
}

static void equalizerwin_save_filesel_ok(const gchar* filename, gpointer data)
{
    (void) data;
    ConfigFile* cfgfile;
    gint        i;

    cfgfile = xmms_cfg_new();
    xmms_cfg_write_float(cfgfile, "Equalizer preset", "Preamp", eqslider_get_position(equalizerwin_preamp));

    for (i = 0; i < 10; i++)
    {
        gchar tmp[7];
        sprintf(tmp, "Band%d", i);
        xmms_cfg_write_float(cfgfile, "Equalizer preset", tmp,
                             eqslider_get_position(equalizerwin_bands[i]));
    }

    xmms_cfg_write_file(cfgfile, (gchar*) filename);
    xmms_cfg_free(cfgfile);
}

static void equalizerwin_save_winamp_filesel_ok(const gchar* filename, gpointer data)
{
    (void) data;
    gchar  name[257];
    FILE*  file;
    gint   i;
    guchar bands[11];

    if ((file = fopen(filename, "wb")) != NULL)
    {
        fwrite("Winamp EQ library file v1.1\x1a!--", 1, 31, file);
        memset(name, 0, 257);
        strcpy(name, "Entry1");
        fwrite(name, 1, 257, file);

        for (i = 0; i < 10; i++)
        {
            bands[i] = 63 - (((eqslider_get_position(equalizerwin_bands[i]) + 20) * 63) / 40);
        }

        bands[10] = 63 - (((eqslider_get_position(equalizerwin_preamp) + 20) * 63) / 40);
        fwrite(bands, 1, 11, file);
        fclose(file);
    }
}

/* Show a file chooser, at most one per 'widget' pointer */
static void equalizerwin_file_chooser(GtkWidget** widget, const gchar* title, gboolean save,
                                      const gchar* filename,
                                      void(*func) (const gchar* filename, gpointer data))
{
    if (*widget != NULL)
    {
        gtk_window_present(GTK_WINDOW(*widget));
        return;
    }

    *widget = util_create_file_chooser(title, save, filename, func, NULL);
    g_signal_connect(G_OBJECT(*widget), "destroy", G_CALLBACK(gtk_widget_destroyed), widget);
    gtk_widget_show(*widget);
}

static gint equalizerwin_list_sort_func(GtkTreeModel* model, GtkTreeIter* a, GtkTreeIter* b, gpointer data)
{
    (void) data;
    gchar* s1, * s2;
    gint   ret;

    gtk_tree_model_get(model, a, 0, &s1, -1);
    gtk_tree_model_get(model, b, 0, &s2, -1);
    ret = strcasecmp(s1 ? s1 : "", s2 ? s2 : "");
    g_free(s1);
    g_free(s2);
    return ret;
}

static void equalizerwin_list_selection_changed(GtkTreeSelection* sel, gpointer data)
{
    GtkWidget* entry = data;
    gchar*     text;

    if ((text = equalizerwin_list_get_selected(gtk_tree_selection_get_tree_view(sel))) != NULL)
    {
        gtk_entry_set_text(GTK_ENTRY(entry), text);
        g_free(text);
    }
}

static void equalizerwin_list_row_activated(GtkTreeView* view, GtkTreePath* path,
                                            GtkTreeViewColumn* column, gpointer data)
{
    (void) path;
    (void) column;

    void(*func) (GtkWidget*, gpointer) = data;

    func(NULL, view);
}

/*
 * 'activate_ok' makes a double click (or Enter) in the list do the
 * same as the first button, and if there is an entry, selecting a
 * preset puts its name in the entry.
 */
static GtkWidget* equalizerwin_create_list_window(GList* preset_list,
                                                  gchar* title,
                                                  GtkWidget** window,
                                                  GtkSelectionMode sel_mode,
                                                  GtkWidget** entry,
                                                  gchar* btn1_caption,
                                                  gchar* btn2_caption,
                                                  void(*btn1_func) (GtkWidget*, gpointer),
                                                  gboolean activate_ok)
{
    GtkWidget*    vbox, * scrolled_window, * bbox, * btn1, * btn2, * view;
    GtkListStore* store;
    GList*        node;

    *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    g_signal_connect(G_OBJECT(*window), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), window);
    gtk_window_set_transient_for(GTK_WINDOW(*window), GTK_WINDOW(equalizerwin));
    gtk_window_set_position(GTK_WINDOW(*window), GTK_WIN_POS_MOUSE);
    gtk_window_set_title(GTK_WINDOW(*window), title);

    gtk_window_set_default_size(GTK_WINDOW(*window), 350, 300);
    gtk_container_set_border_width(GTK_CONTAINER(*window), 10);

    vbox = gtk_vbox_new(FALSE, 10);
    gtk_container_add(GTK_CONTAINER(*window), vbox);

    scrolled_window = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_window),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_ALWAYS);

    store = gtk_list_store_new(1, G_TYPE_STRING);

    for (node = preset_list; node; node = node->next)
    {
        gtk_list_store_insert_with_values(store, NULL, -1,
                                          0, ((EqualizerPreset*) node->data)->name, -1);
    }

    gtk_tree_sortable_set_default_sort_func(GTK_TREE_SORTABLE(store),
                                            equalizerwin_list_sort_func, NULL, NULL);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(store),
                                         GTK_TREE_SORTABLE_DEFAULT_SORT_COLUMN_ID,
                                         GTK_SORT_ASCENDING);
    view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(view), -1, _("Presets"),
                                                gtk_cell_renderer_text_new(),
                                                "text", 0, NULL);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(view)),
                                sel_mode);

    if (activate_ok)
    {
        g_signal_connect(G_OBJECT(view), "row-activated",
                         G_CALLBACK(equalizerwin_list_row_activated), btn1_func);
    }

    gtk_container_add(GTK_CONTAINER(scrolled_window), view);
    gtk_widget_show(view);
    gtk_widget_show(scrolled_window);

    gtk_box_pack_start(GTK_BOX(vbox), scrolled_window, TRUE, TRUE, 0);

    if (entry)
    {
        *entry = gtk_entry_new();
        g_signal_connect(G_OBJECT(*entry), "activate",
                         G_CALLBACK(btn1_func), NULL);
        g_signal_connect(G_OBJECT(gtk_tree_view_get_selection(GTK_TREE_VIEW(view))), "changed",
                         G_CALLBACK(equalizerwin_list_selection_changed), *entry);
        gtk_box_pack_start(GTK_BOX(vbox), *entry, FALSE, FALSE, 0);
        gtk_widget_show(*entry);
    }

    bbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bbox), 5);

    btn1 = gtk_button_new_with_label(btn1_caption);
    g_signal_connect(G_OBJECT(btn1), "clicked",
                     G_CALLBACK(btn1_func), view);
    gtk_widget_set_can_default(btn1, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), btn1, TRUE, TRUE, 0);
    gtk_widget_show(btn1);

    btn2 = gtk_button_new_with_label(btn2_caption);
    g_signal_connect_swapped(G_OBJECT(btn2), "clicked",
                             G_CALLBACK(gtk_widget_destroy),
                             G_OBJECT(*window));
    gtk_widget_set_can_default(btn2, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), btn2, TRUE, TRUE, 0);
    gtk_widget_show(btn2);

    gtk_box_pack_start(GTK_BOX(vbox), bbox, FALSE, FALSE, 0);
    gtk_widget_show(bbox);

    gtk_widget_grab_default(btn1);
    gtk_widget_show(vbox);
    gtk_widget_show(*window);
    return *window;
}

void equalizerwin_presets_menu_cb(gpointer cb_data, guint action, GtkWidget* w)
{
    (void) cb_data;
    (void) w;

    switch (action)
    {
    case EQUALIZER_PRESETS_LOAD_PRESET:

        if (!equalizerwin_load_window)
        {
            equalizerwin_create_list_window(equalizer_presets,
                                            _("Load preset"),
                                            &equalizerwin_load_window,
                                            GTK_SELECTION_SINGLE,
                                            NULL,
                                            _("Ok"),
                                            _("Cancel"),
                                            equalizerwin_load_ok,
                                            TRUE);
        }
        else
        {
            gtk_window_present(GTK_WINDOW(equalizerwin_load_window));
        }

        break;
    case EQUALIZER_PRESETS_LOAD_AUTOPRESET:

        if (!equalizerwin_load_auto_window)
        {
            equalizerwin_create_list_window(equalizer_auto_presets,
                                            _("Load auto-preset"),
                                            &equalizerwin_load_auto_window,
                                            GTK_SELECTION_SINGLE,
                                            NULL,
                                            _("Ok"),
                                            _("Cancel"),
                                            equalizerwin_load_auto_ok,
                                            TRUE);
        }
        else
        {
            gtk_window_present(GTK_WINDOW(equalizerwin_load_auto_window));
        }

        break;
    case EQUALIZER_PRESETS_LOAD_DEFAULT:
        equalizerwin_load_preset(equalizer_presets, "Default");
        break;
    case EQUALIZER_PRESETS_LOAD_ZERO:
    {
        gint i;

        eqslider_set_position(equalizerwin_preamp, 0);

        for (i = 0; i < 10; i++)
        {
            eqslider_set_position(equalizerwin_bands[i], 0);
        }

        equalizerwin_eq_changed();
        break;
    }
    case EQUALIZER_PRESETS_LOAD_FROM_FILE:
    {
        static GtkWidget* load_filesel;

        equalizerwin_file_chooser(&load_filesel, _("Load equalizer preset"), FALSE, NULL, equalizerwin_load_filesel_ok);
        break;
    }
    case EQUALIZER_PRESETS_LOAD_FROM_WINAMPFILE:
    {
        static GtkWidget* load_winamp_filesel;

        equalizerwin_file_chooser(&load_winamp_filesel,
                                  _("Load equalizer preset"),
                                  FALSE,
                                  NULL,
                                  equalizerwin_load_winamp_filesel_ok);
        break;
    }
    case EQUALIZER_PRESETS_IMPORT_WINAMPFILE:
    {
        static GtkWidget* import_winamp_filesel;

        equalizerwin_file_chooser(&import_winamp_filesel,
                                  _("Import equalizer presets"),
                                  FALSE,
                                  NULL,
                                  equalizerwin_import_winamp_filesel_ok);
        break;
    }

    case EQUALIZER_PRESETS_SAVE_PRESET:

        if (!equalizerwin_save_window)
        {
            equalizerwin_create_list_window(equalizer_presets,
                                            _("Save preset"),
                                            &equalizerwin_save_window,
                                            GTK_SELECTION_SINGLE,
                                            &equalizerwin_save_entry,
                                            _("Ok"),
                                            _("Cancel"),
                                            equalizerwin_save_ok,
                                            TRUE);
        }
        else
        {
            gtk_window_present(GTK_WINDOW(equalizerwin_save_window));
        }

        break;
    case EQUALIZER_PRESETS_SAVE_AUTOPRESET:
    {
        gchar* name;

        if (!equalizerwin_save_auto_window)
        {
            equalizerwin_create_list_window(equalizer_auto_presets,
                                            _("Save auto-preset"),
                                            &equalizerwin_save_auto_window,
                                            GTK_SELECTION_SINGLE,
                                            &equalizerwin_save_auto_entry,
                                            _("Ok"),
                                            _("Cancel"),
                                            equalizerwin_save_auto_ok,
                                            TRUE);
        }
        else
        {
            gtk_window_present(GTK_WINDOW(equalizerwin_save_auto_window));
        }

        if ((name = playlist_get_filename(get_playlist_position())) != NULL)
        {
            gtk_entry_set_text(GTK_ENTRY(equalizerwin_save_auto_entry), g_basename(name));
            g_free(name);
        }

        break;
    }
    case EQUALIZER_PRESETS_SAVE_DEFAULT:
        equalizer_presets = equalizerwin_save_preset(equalizer_presets, "Default", "eq.preset");
        break;
    case EQUALIZER_PRESETS_SAVE_TO_FILE:
    {
        static GtkWidget* equalizerwin_save_filesel;
        gchar*            songname, * eqname = NULL;

        if ((songname = playlist_get_filename(get_playlist_position())) != NULL)
        {
            eqname = g_strdup_printf("%s.%s", songname, cfg.eqpreset_extension);
            g_free(songname);
        }

        equalizerwin_file_chooser(&equalizerwin_save_filesel, _("Save equalizer preset"),
                                  TRUE, eqname, equalizerwin_save_filesel_ok);
        g_free(eqname);
        break;
    }
    case EQUALIZER_PRESETS_SAVE_TO_WINAMPFILE:
    {
        static GtkWidget* save_winamp_filesel;

        equalizerwin_file_chooser(&save_winamp_filesel,
                                  _("Save equalizer preset"),
                                  TRUE,
                                  NULL,
                                  equalizerwin_save_winamp_filesel_ok);
        break;
    }
    case EQUALIZER_PRESETS_DELETE_PRESET:

        if (!equalizerwin_delete_window)
        {
            equalizerwin_create_list_window(equalizer_presets,
                                            _("Delete preset"),
                                            &equalizerwin_delete_window,
                                            GTK_SELECTION_MULTIPLE,
                                            NULL,
                                            _("Delete"),
                                            _("Close"),
                                            equalizerwin_delete_delete,
                                            FALSE);
        }

        break;
    case EQUALIZER_PRESETS_DELETE_AUTOPRESET:

        if (!equalizerwin_delete_auto_window)
        {
            equalizerwin_create_list_window(equalizer_auto_presets,
                                            _("Delete auto-preset"),
                                            &equalizerwin_delete_auto_window,
                                            GTK_SELECTION_MULTIPLE,
                                            NULL,
                                            _("Delete"),
                                            _("Close"),
                                            equalizerwin_delete_auto_delete,
                                            FALSE);
        }

        break;
    case EQUALIZER_PRESETS_CONFIGURE:

        if (!equalizerwin_configure_window)
        {
            equalizerwin_configure_window =
                equalizerwin_create_conf_window();
            g_signal_connect(G_OBJECT(equalizerwin_configure_window),
                             "destroy",
                             G_CALLBACK(gtk_widget_destroyed),
                             &equalizerwin_configure_window);
        }

        break;
    }
}

void equalizerwin_load_auto_preset(gchar* filename)
{
    gchar*      presetfilename, * directory, * base;
    ConfigFile* cfgfile;

    if (!cfg.equalizer_autoload)
    {
        return;
    }

    g_return_if_fail(filename != NULL);

    presetfilename = g_strdup_printf("%s.%s", filename, cfg.eqpreset_extension);

    /*
     * First try to find a per file preset file
     */
    if (strlen(cfg.eqpreset_extension) > 0 &&
        (cfgfile = xmms_cfg_open_file(presetfilename)) != NULL)
    {
        g_free(presetfilename);
        equalizerwin_read_xmms_preset(cfgfile);
        xmms_cfg_free(cfgfile);
        return;
    }

    directory      = g_path_get_dirname(filename);
    g_free(presetfilename);
    presetfilename = g_strdup_printf("%s/%s", directory, cfg.eqpreset_default_file);
    g_free(directory);

    base = g_path_get_basename(filename);

    /*
     * Try to find a per directory preset file
     */
    if (strlen(cfg.eqpreset_default_file) > 0 &&
        (cfgfile = xmms_cfg_open_file(presetfilename)) != NULL)
    {
        equalizerwin_read_xmms_preset(cfgfile);
        xmms_cfg_free(cfgfile);
    }
    /*
     * Fall back to the oldstyle auto presets
     */
    else if (!equalizerwin_load_preset(equalizer_auto_presets, base))
    {
        equalizerwin_load_preset(equalizer_presets, "Default");
    }

    g_free(base);
    g_free(presetfilename);
}

void equalizerwin_set_preamp(gfloat preamp)
{
    eqslider_set_position(equalizerwin_preamp, preamp);
    equalizerwin_eq_changed();
}

void equalizerwin_set_band(gint band, gfloat value)
{
    g_return_if_fail(band >= 0 && band < 10);
    eqslider_set_position(equalizerwin_bands[band], value);
    equalizerwin_eq_changed();
}

gfloat equalizerwin_get_preamp(void)
{
    return eqslider_get_position(equalizerwin_preamp);
}

gfloat equalizerwin_get_band(gint band)
{
    g_return_val_if_fail(band >= 0 && band < 10, 0);
    return eqslider_get_position(equalizerwin_bands[band]);
}

static void equalizerwin_conf_apply_changes(void)
{
    gchar* start;

    g_free(cfg.eqpreset_default_file);
    g_free(cfg.eqpreset_extension);

    cfg.eqpreset_default_file = gtk_editable_get_chars(GTK_EDITABLE(eqconfwin_options_eqdf_entry), 0, -1);
    cfg.eqpreset_extension    = gtk_editable_get_chars(GTK_EDITABLE(eqconfwin_options_eqef_entry), 0, -1);

    g_strstrip(cfg.eqpreset_default_file);
    start = cfg.eqpreset_default_file;

    /* Strip leading '.' */
    while (*start == '.')
    {
        start++;
    }

    if (start != cfg.eqpreset_default_file)
    {
        memmove(cfg.eqpreset_default_file, start, strlen(start) + 1);
    }

    g_strstrip(cfg.eqpreset_extension);
    start = cfg.eqpreset_extension;

    while (*start == '.')
    {
        start++;
    }

    if (start != cfg.eqpreset_extension)
    {
        memmove(cfg.eqpreset_extension, start, strlen(start) + 1);
    }
}

static void equalizerwin_conf_ok_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;

    equalizerwin_conf_apply_changes();
    gtk_widget_destroy(equalizerwin_configure_window);
}

static void equalizerwin_conf_apply_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;

    equalizerwin_conf_apply_changes();
}

GtkWidget* equalizerwin_create_conf_window(void)
{
    GtkWidget* window, * notebook;
    GtkWidget* options_eqdf_box;
    GtkWidget* options_eqe_box;
    GtkWidget* options_eqdf;
    GtkWidget* options_eqe;
    GtkWidget* options_frame, * options_vbox;
    GtkWidget* options_table;
    GtkWidget* vbox, * hbox, * instructions;
    GtkWidget* ok, * cancel, * apply;

    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), _("Configure Equalizer"));
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(mainwin));
    gtk_container_set_border_width(GTK_CONTAINER(window), 10);

    vbox     = gtk_vbox_new(FALSE, 10);
    gtk_container_add(GTK_CONTAINER(window), vbox);
    notebook = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(vbox), notebook, TRUE, TRUE, 0);

    options_vbox  = gtk_vbox_new(FALSE, 10);
    gtk_container_set_border_width(GTK_CONTAINER(options_vbox), 5);
    options_frame = gtk_frame_new(_("Options"));
    gtk_box_pack_start(GTK_BOX(options_vbox), options_frame, FALSE, FALSE, 0);
    gtk_container_set_border_width(GTK_CONTAINER(options_frame), 0);
    options_table = gtk_table_new(1, 2, FALSE);
    gtk_table_set_col_spacings(GTK_TABLE(options_table), 10);
    gtk_container_add(GTK_CONTAINER(options_frame), options_table);
    gtk_container_set_border_width(GTK_CONTAINER(options_table), 5);

    options_eqdf_box             = gtk_hbox_new(FALSE, 5);
    options_eqdf                 = gtk_label_new(_("Directory preset file:"));
    gtk_box_pack_start(GTK_BOX(options_eqdf_box), options_eqdf, FALSE, FALSE, 0);
    eqconfwin_options_eqdf_entry = gtk_entry_new();
    gtk_widget_set_size_request(eqconfwin_options_eqdf_entry, 115, -1);
    gtk_box_pack_start(GTK_BOX(options_eqdf_box), eqconfwin_options_eqdf_entry, FALSE, FALSE, 0);
    gtk_table_attach_defaults(GTK_TABLE(options_table), options_eqdf_box, 0, 1, 0, 1);

    options_eqe_box              = gtk_hbox_new(FALSE, 5);
    options_eqe                  = gtk_label_new(_("File preset extension:"));
    gtk_box_pack_start(GTK_BOX(options_eqe_box), options_eqe, FALSE, FALSE, 0);
    eqconfwin_options_eqef_entry = gtk_entry_new();
    gtk_widget_set_size_request(eqconfwin_options_eqef_entry, 55, -1);
    gtk_box_pack_start(GTK_BOX(options_eqe_box), eqconfwin_options_eqef_entry, FALSE, FALSE, 0);
    gtk_table_attach_defaults(GTK_TABLE(options_table), options_eqe_box, 1, 2, 0, 1);
    instructions =
        gtk_label_new(_("If \"Auto\" is enabled on the equalizer, xmms "
                        "will try to load equalizer presets like this:\n"
                        "1: Look for a preset file in the directory of the "
                        "file we are about to play.\n"
                        "2: Look for a directory preset file in the same "
                        "directory.\n"
                        "3: Look for a preset saved with the "
                        "\"auto-load\" feature\n"
                        "4: Finally, try to load the \"default\" preset"));
    gtk_label_set_justify(GTK_LABEL(instructions), GTK_JUSTIFY_LEFT);
    gtk_box_pack_start(GTK_BOX(options_vbox), instructions, TRUE, TRUE, 0);

    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), options_vbox, gtk_label_new(_("Options")));

    /*
     * Ok, Cancel & Apply
     */

    hbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(hbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(hbox), 5);

    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

    ok = gtk_button_new_with_label(_("Ok"));
    g_signal_connect(G_OBJECT(ok), "clicked", G_CALLBACK(equalizerwin_conf_ok_cb), NULL);
    gtk_widget_set_can_default(ok, TRUE);
    gtk_box_pack_start(GTK_BOX(hbox), ok, TRUE, TRUE, 0);
    cancel = gtk_button_new_with_label(_("Cancel"));
    g_signal_connect_swapped(G_OBJECT(cancel), "clicked",
                             G_CALLBACK(gtk_widget_destroy),
                             G_OBJECT(window));
    gtk_widget_set_can_default(cancel, TRUE);
    gtk_box_pack_start(GTK_BOX(hbox), cancel, TRUE, TRUE, 0);
    apply = gtk_button_new_with_label(_("Apply"));
    g_signal_connect(G_OBJECT(apply), "clicked", G_CALLBACK(equalizerwin_conf_apply_cb), NULL);
    gtk_widget_set_can_default(apply, TRUE);
    gtk_box_pack_start(GTK_BOX(hbox), apply, TRUE, TRUE, 0);

    gtk_entry_set_text(GTK_ENTRY(eqconfwin_options_eqdf_entry), cfg.eqpreset_default_file);
    gtk_entry_set_text(GTK_ENTRY(eqconfwin_options_eqef_entry), cfg.eqpreset_extension);

    gtk_widget_show_all(window);
    gtk_widget_grab_default(ok);

    return window;
}
