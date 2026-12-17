/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2001  Peter Alm, Mikael Alm, Olle Hallnas,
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
#include "libxmms/util.h"
#include "libxmms/titlestring.h"
#ifdef HAVE_MPRIS
#include "mpris.h"
#endif

static GtkWidget* prefswin, * prefswin_notebook, * prefswin_ok;
static GtkWidget* prefswin_audio_ie_cbox;
static GtkWidget* prefswin_audio_iconfig, * prefswin_audio_iabout;
static GtkWidget* prefswin_gplugins_config, * prefswin_gplugins_about;
static GtkWidget* prefswin_gplugins_use_cbox;
static GtkWidget* prefswin_vplugins_use_cbox, * prefswin_vplugins_list;
static GtkWidget* prefswin_vplugins_config, * prefswin_vplugins_about;
static GtkWidget* prefswin_audio_oconfig, * prefswin_audio_oabout;
static GtkWidget* prefswin_eplugins_list, * prefswin_eplugins_config;
static GtkWidget* prefswin_eplugins_about, * prefswin_eplugins_use_cbox;
static GtkWidget* prefswin_eplugins_up, * prefswin_eplugins_down;

static GtkWidget* prefswin_options_sd_entry, * prefswin_options_pbs_entry;

static GtkWidget* prefswin_options_font_entry, * prefswin_options_font_browse;
static GtkWidget* prefswin_mainwin_font_entry;
static GtkWidget* prefswin_mainwin_xfont, * prefswin_options_mouse_spin;
static gboolean   updating_ilist = FALSE, updating_glist = FALSE, updating_vlist = FALSE, updating_elist = FALSE;

static GtkWidget* prefswin_title_entry;

extern MenuRow*   mainwin_menurow;

extern PButton*   playlistwin_shade, * playlistwin_close, * equalizerwin_close;
extern PButton*   mainwin_menubtn, * mainwin_minimize, * mainwin_shade, * mainwin_close;
extern TextBox*   mainwin_info;
extern gboolean   mainwin_focus, equalizerwin_focus, playlistwin_focus;

static gboolean   is_opening = FALSE;
static gint       selected_oplugin;

static GList*     option_list = NULL;

void        add_input_plugins(GtkTreeView* clist);
void        add_general_plugins(GtkTreeView* clist);
void        add_vis_plugins(GtkTreeView* clist);
void        add_effect_plugins(GtkTreeView* clist);
void        gen_module_description(gchar* file, gchar* desc, gchar** full_desc);
void        add_output_plugins(GtkComboBox* omenu);
static void prefswin_output_changed(GtkComboBox* combo, gpointer data);

/*
 * The plugin lists are single column GtkTreeViews; rows are
 * identified by their index, like the GtkCList rows were.
 */
static GtkWidget* prefs_list_new(const gchar* title)
{
    GtkListStore* store = gtk_list_store_new(1, G_TYPE_STRING);
    GtkWidget*    view  = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));

    g_object_unref(store);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(view), -1, title,
                                                gtk_cell_renderer_text_new(),
                                                "text", 0, NULL);
    gtk_tree_view_set_headers_clickable(GTK_TREE_VIEW(view), FALSE);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(view)),
                                GTK_SELECTION_SINGLE);
    return view;
}

static gint prefs_list_selected(GtkTreeView* view)
{
    GtkTreeModel* model;
    GtkTreeIter   iter;
    GtkTreePath*  path;
    gint          row;

    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(view), &model, &iter))
    {
        return -1;
    }

    path = gtk_tree_model_get_path(model, &iter);
    row  = gtk_tree_path_get_indices(path)[0];
    gtk_tree_path_free(path);
    return row;
}

static void prefs_list_select(GtkTreeView* view, gint row)
{
    GtkTreeIter iter;

    if (gtk_tree_model_iter_nth_child(gtk_tree_view_get_model(view), &iter, NULL, row))
    {
        gtk_tree_selection_select_iter(gtk_tree_view_get_selection(view), &iter);
    }
}

static void prefs_list_clear(GtkTreeView* view)
{
    gtk_list_store_clear(GTK_LIST_STORE(gtk_tree_view_get_model(view)));
}

static void prefs_list_append(GtkTreeView* view, const gchar* text)
{
    gtk_list_store_insert_with_values(GTK_LIST_STORE(gtk_tree_view_get_model(view)),
                                      NULL, -1, 0, text, -1);
}

/*
 * The effect plugin list has its own model: rows are in chain order, not
 * in effect_list order, so each row keeps its plugin's effect_list index.
 */
enum { EP_COL_ORDER, EP_COL_NAME, EP_COL_WEIGHT, EP_COL_INDEX, EP_N_COLS };

static GtkWidget* eplugins_list_new(void)
{
    GtkListStore*    store = gtk_list_store_new(EP_N_COLS, G_TYPE_STRING, G_TYPE_STRING,
                                                G_TYPE_INT, G_TYPE_INT);
    GtkWidget*       view  = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    GtkCellRenderer* r     = gtk_cell_renderer_text_new();

    g_object_unref(store);
    g_object_set(r, "xalign", 1.0, NULL);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(view), -1, "#", r,
                                                "text", EP_COL_ORDER,
                                                "weight", EP_COL_WEIGHT, NULL);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(view), -1, _("Effects plugins"),
                                                gtk_cell_renderer_text_new(),
                                                "text", EP_COL_NAME,
                                                "weight", EP_COL_WEIGHT, NULL);
    gtk_tree_view_set_headers_clickable(GTK_TREE_VIEW(view), FALSE);
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(view)),
                                GTK_SELECTION_MULTIPLE);
    return view;
}

static gint eplugins_row_index(GtkTreeModel* model, GtkTreePath* path)
{
    GtkTreeIter iter;
    gint        index = -1;

    if (gtk_tree_model_get_iter(model, &iter, path))
    {
        gtk_tree_model_get(model, &iter, EP_COL_INDEX, &index, -1);
    }

    return index;
}

/* The selected plugins (EffectPlugin*), top to bottom. */
static GList* eplugins_selected(GtkTreeView* view)
{
    GtkTreeModel* model;
    GList*        rows = gtk_tree_selection_get_selected_rows(gtk_tree_view_get_selection(view), &model);
    GList*        l, * eps = NULL;

    for (l = rows; l; l = l->next)
    {
        eps = g_list_append(eps, g_list_nth_data(get_effect_list(),
                                                 eplugins_row_index(model, l->data)));
    }

    g_list_free_full(rows, (GDestroyNotify) gtk_tree_path_free);
    return eps;
}

/* effect_list index of the selected row if exactly one is selected, else -1. */
static gint eplugins_selected_index(GtkTreeView* view)
{
    GtkTreeSelection* sel = gtk_tree_view_get_selection(view);
    GtkTreeModel*     model;
    GList*            rows;
    gint              index;

    if (gtk_tree_selection_count_selected_rows(sel) != 1)
    {
        return -1;
    }

    rows  = gtk_tree_selection_get_selected_rows(sel, &model);
    index = eplugins_row_index(model, rows->data);
    g_list_free_full(rows, (GDestroyNotify) gtk_tree_path_free);
    return index;
}

/* n: position in the chain (1 = called first), 0 = disabled. */
static void eplugins_append(GtkListStore* store, EffectPlugin* ep, gint n)
{
    gchar* description, * order = n ? g_strdup_printf("%d", n) : NULL;

    gen_module_description(ep->filename, ep->description, &description);
    gtk_list_store_insert_with_values(store, NULL, -1,
                                      EP_COL_ORDER, order,
                                      EP_COL_NAME, description,
                                      EP_COL_WEIGHT, n ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL,
                                      EP_COL_INDEX, g_list_index(get_effect_list(), ep),
                                      -1);
    g_free(description);
    g_free(order);
}

static void prefswin_options_write_data(void);

gint prefswin_delete_event(GtkWidget* widget, GdkEvent* event, gpointer data)
{
    (void) widget;
    (void) event;
    (void) data;
    gtk_widget_hide(prefswin);
    return (TRUE);
}

void prefswin_ilist_clicked(GtkTreeSelection* selection, gpointer data)
{
    (void) data;
    GtkTreeView* clist = gtk_tree_selection_get_tree_view(selection);
    InputPlugin* ip;
    gint         index;
    GList*       iplist;

    if (prefs_list_selected(clist) >= 0)
    {
        iplist = get_input_list();
        index  = prefs_list_selected(clist);
        ip     = g_list_nth(iplist, index)->data;

        gtk_widget_set_sensitive(prefswin_audio_ie_cbox, 1);
        updating_ilist = TRUE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(prefswin_audio_ie_cbox),
                                     (g_list_find(disabled_iplugins, ip) ? FALSE : TRUE));
        updating_ilist = FALSE;

        if (ip->configure != NULL)
        {
            gtk_widget_set_sensitive(prefswin_audio_iconfig, 1);
        }
        else
        {
            gtk_widget_set_sensitive(prefswin_audio_iconfig, 0);
        }

        if (ip->about != NULL)
        {
            gtk_widget_set_sensitive(prefswin_audio_iabout, 1);
        }
        else
        {
            gtk_widget_set_sensitive(prefswin_audio_iabout, 0);
        }
    }
    else
    {
        gtk_widget_set_sensitive(prefswin_audio_iconfig, FALSE);
        gtk_widget_set_sensitive(prefswin_audio_iabout, FALSE);
        gtk_widget_set_sensitive(prefswin_audio_ie_cbox, FALSE);
    }
}

void prefswin_iconfigure(GtkButton* w, gpointer data)
{
    (void) w;
    GtkTreeView* clist = GTK_TREE_VIEW(data);

    if (prefs_list_selected(clist) >= 0)
    {
        input_configure(prefs_list_selected(clist));
    }
}

void prefswin_iabout(GtkButton* w, gpointer data)
{
    (void) w;
    GtkTreeView* clist = GTK_TREE_VIEW(data);

    if (prefs_list_selected(clist) >= 0)
    {
        input_about(prefs_list_selected(clist));
    }
}

void prefswin_oconfigure(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    output_configure(selected_oplugin);
}

void prefswin_oabout(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    output_about(selected_oplugin);
}

void prefswin_gconfigure(GtkButton* w, gpointer data)
{
    (void) w;
    GtkTreeView* clist = GTK_TREE_VIEW(data);
    gint         sel   = prefs_list_selected(clist);

    general_configure(sel);
}

void prefswin_gabout(GtkButton* w, gpointer data)
{
    (void) w;
    GtkTreeView* clist = GTK_TREE_VIEW(data);
    gint         sel   = prefs_list_selected(clist);

    general_about(sel);
}

void prefswin_glist_clicked(GtkTreeSelection* selection, gpointer data)
{
    (void) data;
    GtkTreeView*   clist = gtk_tree_selection_get_tree_view(selection);
    GeneralPlugin* gp;
    gint           index;
    GList*         gplist;

    if (prefs_list_selected(clist) >= 0)
    {
        gplist = get_general_list();
        index  = prefs_list_selected(clist);
        gp     = g_list_nth(gplist, index)->data;

        gtk_widget_set_sensitive(prefswin_gplugins_use_cbox, 1);
        updating_glist = TRUE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(prefswin_gplugins_use_cbox), general_enabled(index));
        updating_glist = FALSE;

        if (gp && gp->configure)
        {
            gtk_widget_set_sensitive(prefswin_gplugins_config, 1);
        }
        else
        {
            gtk_widget_set_sensitive(prefswin_gplugins_config, 0);
        }

        if (gp && gp->about)
        {
            gtk_widget_set_sensitive(prefswin_gplugins_about, 1);
        }
        else
        {
            gtk_widget_set_sensitive(prefswin_gplugins_about, 0);
        }
    }
    else
    {
        gtk_widget_set_sensitive(prefswin_gplugins_config, FALSE);
        gtk_widget_set_sensitive(prefswin_gplugins_about, FALSE);
        gtk_widget_set_sensitive(prefswin_gplugins_use_cbox, FALSE);
    }
}

void prefswin_vconfigure(GtkButton* w, gpointer data)
{
    (void) w;
    GtkTreeView* clist = GTK_TREE_VIEW(data);
    gint         sel   = prefs_list_selected(clist);

    vis_configure(sel);
}

void prefswin_vabout(GtkButton* w, gpointer data)
{
    (void) w;
    GtkTreeView* clist = GTK_TREE_VIEW(data);
    gint         sel   = prefs_list_selected(clist);

    vis_about(sel);
}

void prefswin_vlist_clicked(GtkTreeSelection* selection, gpointer data)
{
    (void) data;
    GtkTreeView* clist = gtk_tree_selection_get_tree_view(selection);
    VisPlugin*   vp;
    gint         index;
    GList*       vplist;

    if (prefs_list_selected(clist) >= 0)
    {
        vplist = get_vis_list();
        index  = prefs_list_selected(clist);
        vp     = g_list_nth(vplist, index)->data;

        gtk_widget_set_sensitive(prefswin_vplugins_use_cbox, 1);
        updating_vlist = TRUE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(prefswin_vplugins_use_cbox), vis_enabled(index));
        updating_vlist = FALSE;

        if (vp && vp->configure)
        {
            gtk_widget_set_sensitive(prefswin_vplugins_config, 1);
        }
        else
        {
            gtk_widget_set_sensitive(prefswin_vplugins_config, 0);
        }

        if (vp && vp->about)
        {
            gtk_widget_set_sensitive(prefswin_vplugins_about, 1);
        }
        else
        {
            gtk_widget_set_sensitive(prefswin_vplugins_about, 0);
        }
    }
    else
    {
        gtk_widget_set_sensitive(prefswin_vplugins_config, FALSE);
        gtk_widget_set_sensitive(prefswin_vplugins_about, FALSE);
        gtk_widget_set_sensitive(prefswin_vplugins_use_cbox, FALSE);
    }
}

void prefswin_econfigure(GtkButton* w, gpointer data)
{
    (void) w;
    gint index = eplugins_selected_index(GTK_TREE_VIEW(data));

    if (index >= 0)
    {
        effect_configure(index);
    }
}

void prefswin_eabout(GtkButton* w, gpointer data)
{
    (void) w;
    gint index = eplugins_selected_index(GTK_TREE_VIEW(data));

    if (index >= 0)
    {
        effect_about(index);
    }
}

void prefswin_elist_clicked(GtkTreeSelection* selection, gpointer data)
{
    (void) data;
    GtkTreeView*  clist = gtk_tree_selection_get_tree_view(selection);
    gint          index = eplugins_selected_index(clist);
    EffectPlugin* ep    = index >= 0 ? g_list_nth_data(get_effect_list(), index) : NULL;
    GList*        sel   = eplugins_selected(clist);
    GList*        l;
    gboolean      can_up = FALSE, can_down = FALSE;

    /* Same rule as effect_move_enabled(). */
    for (l = get_effect_enabled_list(); l; l = l->next)
    {
        if (g_list_find(sel, l->data))
        {
            can_up   |= l->prev && !g_list_find(sel, l->prev->data);
            can_down |= l->next && !g_list_find(sel, l->next->data);
        }
    }

    g_list_free(sel);

    gtk_widget_set_sensitive(prefswin_eplugins_up, can_up);
    gtk_widget_set_sensitive(prefswin_eplugins_down, can_down);
    gtk_widget_set_sensitive(prefswin_eplugins_use_cbox, ep != NULL);
    gtk_widget_set_sensitive(prefswin_eplugins_config, ep && ep->configure);
    gtk_widget_set_sensitive(prefswin_eplugins_about, ep && ep->about);

    if (ep)
    {
        updating_elist = TRUE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(prefswin_eplugins_use_cbox),
                                     effect_enabled(index));
        updating_elist = FALSE;
    }
}

void prefswin_rt_callback(GtkToggleButton* w, gpointer data)
{
    (void) data;

    if (!gtk_toggle_button_get_active(w) || is_opening)
    {
        return;
    }

    xmms_show_message(
        _("Warning"),
        _("Realtime priority is a way for XMMS to get a higher\n"
          "priority  for CPU time.  This might give less \"skips\".\n\n"
          "This requires that XMMS is run with root privileges and\n"
          "may, although it's very unusual, lock up your computer.\n"
          "Running XMMS with root privileges might also have other\n"
          "security implications.\n\n"
          "Using this feature is not recommended.\n"
          "To activate this you need to restart XMMS."),
        _("Ok"), FALSE, NULL, NULL);
}

static void prefswin_toggle_wm_decorations(void)
{
    gboolean hide_player = !cfg.player_visible;

    if (hide_player)
    {
        mainwin_real_show();
    }

    gtk_widget_hide(mainwin);

    if (cfg.playlist_visible)
    {
        gtk_widget_hide(playlistwin);
    }

    if (cfg.equalizer_visible)
    {
        gtk_widget_hide(equalizerwin);
    }

    mainwin_recreate();
    equalizerwin_recreate();
    playlistwin_recreate();
    gtk_widget_show(mainwin);

    if (hide_player)
    {
        mainwin_real_hide();
    }

    if (cfg.playlist_visible)
    {
        gtk_widget_show(playlistwin);
    }

    if (cfg.equalizer_visible)
    {
        gtk_widget_show(equalizerwin);
    }

    hint_set_always(cfg.always_on_top);
    hint_set_sticky(cfg.sticky);
    hint_set_skip_winlist(equalizerwin);
    hint_set_skip_winlist(playlistwin);
    gtk_window_set_transient_for(GTK_WINDOW(prefswin), GTK_WINDOW(mainwin));
}

void prefswin_apply_changes(void)
{
    gboolean show_wm_old = cfg.show_wm_decorations;
    g_free(cfg.playlist_font);
    g_free(cfg.mainwin_font);
    g_free(cfg.gentitle_format);
    prefswin_options_write_data();
    cfg.snap_distance            = CLAMP(atoi(gtk_entry_get_text(GTK_ENTRY(prefswin_options_sd_entry))), 0, 1000);
    cfg.playlist_font            = g_strdup(gtk_entry_get_text(GTK_ENTRY(prefswin_options_font_entry)));
    cfg.mainwin_font             = g_strdup(gtk_entry_get_text(GTK_ENTRY(prefswin_mainwin_font_entry)));
    cfg.gentitle_format          = g_strdup(gtk_entry_get_text(GTK_ENTRY(prefswin_title_entry)));
    cfg.pause_between_songs_time = CLAMP(atoi(gtk_entry_get_text(GTK_ENTRY(prefswin_options_pbs_entry))), 0, 1000);
    cfg.mouse_change             = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(prefswin_options_mouse_spin));

    set_current_output_plugin(selected_oplugin);

    equalizerwin_set_doublesize(cfg.doublesize && cfg.eq_doublesize_linked);

    if (cfg.dim_titlebar)
    {
        mainwin_menubtn->pb_allow_draw    = mainwin_focus;
        mainwin_minimize->pb_allow_draw   = mainwin_focus;
        mainwin_shade->pb_allow_draw      = mainwin_focus;
        mainwin_close->pb_allow_draw      = mainwin_focus;
        equalizerwin_close->pb_allow_draw = equalizerwin_focus;
        playlistwin_shade->pb_allow_draw  = playlistwin_focus;
        playlistwin_close->pb_allow_draw  = playlistwin_focus;
    }
    else
    {
        mainwin_menubtn->pb_allow_draw    = TRUE;
        mainwin_minimize->pb_allow_draw   = TRUE;
        mainwin_shade->pb_allow_draw      = TRUE;
        mainwin_close->pb_allow_draw      = TRUE;
        equalizerwin_close->pb_allow_draw = TRUE;
        playlistwin_shade->pb_allow_draw  = TRUE;
        playlistwin_close->pb_allow_draw  = TRUE;
    }

    if (cfg.get_info_on_load)
    {
        playlist_start_get_info_scan();
    }

    if (mainwin_info->tb_timeout_tag)
    {
        textbox_set_scroll(mainwin_info, FALSE);
        textbox_set_scroll(mainwin_info, TRUE);
    }

    if (show_wm_old != cfg.show_wm_decorations)
    {
        prefswin_toggle_wm_decorations();
    }

#ifdef HAVE_MPRIS
    mpris_set_enabled(cfg.mpris);
#endif

    textbox_set_xfont(mainwin_info, cfg.mainwin_use_xfont, cfg.mainwin_font);
    playlist_list_set_font(cfg.playlist_font);
    playlistwin_update_list();
    mainwin_set_info_text();

    draw_main_window(TRUE);
    draw_playlist_window(TRUE);
    draw_equalizer_window(TRUE);

    save_config();
}

void prefswin_ok_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    prefswin_apply_changes();
    gtk_widget_hide(prefswin);
}

void prefswin_cancel_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    gtk_widget_hide(prefswin);
}

void prefswin_apply_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    prefswin_apply_changes();
}

static void prefswin_font_response(GtkDialog* dialog, gint response, gpointer data)
{
    GtkWidget* entry = data;

    if (response == GTK_RESPONSE_OK)
    {
        gchar* fontname = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(dialog));

        if (fontname)
        {
            gtk_entry_set_text(GTK_ENTRY(entry), fontname);
        }

        g_free(fontname);
    }

    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static void prefswin_font_dialog(GtkWidget** fontsel, const gchar* title, GtkWidget* entry)
{
    PangoFontDescription* desc;

    if (*fontsel != NULL)
    {
        gtk_window_present(GTK_WINDOW(*fontsel));
        return;
    }

    *fontsel = gtk_font_chooser_dialog_new(title, GTK_WINDOW(prefswin));
    /* Old configurations may contain X11 font names */
    desc     = util_font_load(gtk_entry_get_text(GTK_ENTRY(entry)));
    gtk_font_chooser_set_font_desc(GTK_FONT_CHOOSER(*fontsel), desc);
    pango_font_description_free(desc);
    g_signal_connect(G_OBJECT(*fontsel), "response", G_CALLBACK(prefswin_font_response), entry);
    g_signal_connect(G_OBJECT(*fontsel), "destroy", G_CALLBACK(gtk_widget_destroyed), fontsel);
    gtk_widget_show(*fontsel);
}

void prefswin_font_browse_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    static GtkWidget* fontsel;

    prefswin_font_dialog(&fontsel, _("Select playlist font:"), prefswin_options_font_entry);
}

void prefswin_mainwin_font_browse_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    static GtkWidget* fontsel;

    prefswin_font_dialog(&fontsel, _("Select main window font:"), prefswin_mainwin_font_entry);
}

void prefswin_gplugins_use_cb(GtkToggleButton* w, gpointer data)
{
    gint           sel;
    GtkAdjustment* adj;
    gfloat         pos;
    GtkTreeView*   clist = GTK_TREE_VIEW(data);

    if (prefs_list_selected(clist) < 0 || updating_glist)
    {
        return;
    }

    sel = prefs_list_selected(clist);

    enable_general_plugin(sel, gtk_toggle_button_get_active(w));
    adj = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(clist));
    pos = gtk_adjustment_get_value(adj);
    add_general_plugins(clist);
    gtk_adjustment_set_value(adj, pos);
    prefs_list_select(clist, sel);
}

void prefswin_vplugins_rescan(void)
{
    gint           sel;
    GtkAdjustment* adj;
    gfloat         pos;
    GtkTreeView*   clist = GTK_TREE_VIEW(prefswin_vplugins_list);

    if (prefs_list_selected(clist) >= 0)
    {
        sel = prefs_list_selected(clist);
    }
    else
    {
        sel = -1;
    }

    adj = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(clist));
    pos = gtk_adjustment_get_value(adj);
    add_vis_plugins(clist);
    gtk_adjustment_set_value(adj, pos);

    if (sel != -1)
    {
        prefs_list_select(clist, sel);
    }
}

void prefswin_vplugins_use_cb(GtkToggleButton* w, gpointer data)
{
    gint         sel;
    GtkTreeView* clist = GTK_TREE_VIEW(data);

    if (prefs_list_selected(clist) < 0 || updating_vlist)
    {
        return;
    }

    sel = prefs_list_selected(clist);

    enable_vis_plugin(sel, gtk_toggle_button_get_active(w));

    prefswin_vplugins_rescan();
}

/* Rebuild the list; the selection follows the plugins, not the rows. */
void prefswin_eplugins_rescan(void)
{
    GtkTreeView*   clist = GTK_TREE_VIEW(prefswin_eplugins_list);
    GtkTreeModel*  model = gtk_tree_view_get_model(clist);
    GList*         sel   = eplugins_selected(clist);
    GtkAdjustment* adj   = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(clist));
    gdouble        pos   = gtk_adjustment_get_value(adj);
    GtkTreeIter    iter;
    gboolean       valid, first = TRUE;
    gint           index;

    add_effect_plugins(clist);
    gtk_adjustment_set_value(adj, pos);

    for (valid = gtk_tree_model_get_iter_first(model, &iter); valid;
         valid = gtk_tree_model_iter_next(model, &iter))
    {
        gtk_tree_model_get(model, &iter, EP_COL_INDEX, &index, -1);

        if (g_list_find(sel, g_list_nth_data(get_effect_list(), index)))
        {
            gtk_tree_selection_select_iter(gtk_tree_view_get_selection(clist), &iter);

            if (first)          /* keep a moved block in view */
            {
                GtkTreePath* path = gtk_tree_model_get_path(model, &iter);

                gtk_tree_view_scroll_to_cell(clist, path, NULL, FALSE, 0, 0);
                gtk_tree_path_free(path);
                first = FALSE;
            }
        }
    }

    g_list_free(sel);
}

void prefswin_eplugins_use_cb(GtkToggleButton* w, gpointer data)
{
    gint index = eplugins_selected_index(GTK_TREE_VIEW(data));

    if (index < 0 || updating_elist)
    {
        return;
    }

    enable_effect_plugin(index, gtk_toggle_button_get_active(w));
    prefswin_eplugins_rescan();
}

static void prefswin_eplugins_move(GtkButton* w, gpointer data)
{
    (void) w;
    GList* sel = eplugins_selected(GTK_TREE_VIEW(prefswin_eplugins_list));

    effect_move_enabled(sel, GPOINTER_TO_INT(data));
    g_list_free(sel);
    prefswin_eplugins_rescan();
}

void prefswin_ip_toggled(GtkToggleButton* w, gpointer data)
{
    InputPlugin*   selected;
    gint           sel;
    GtkAdjustment* adj;
    gfloat         pos;
    GtkTreeView*   clist = GTK_TREE_VIEW(data);

    if (prefs_list_selected(clist) < 0 || updating_ilist)
    {
        return;
    }

    sel      = prefs_list_selected(clist);

    selected = (InputPlugin*) (g_list_nth(get_input_list(), sel)->data);

    input_set_plugin_enabled(selected, gtk_toggle_button_get_active(w));

    adj = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(clist));
    pos = gtk_adjustment_get_value(adj);
    add_input_plugins(clist);
    gtk_adjustment_set_value(adj, pos);
    prefs_list_select(clist, sel);
}

static GtkWidget* prefswin_option_new(gboolean* cfg)
{
    struct option_info* info;
    info         = g_malloc(sizeof(struct option_info));
    info->button = gtk_check_button_new();
    info->cfg    = cfg;
    option_list  = g_list_prepend(option_list, info);

    return info->button;
}

static GtkWidget* prefswin_option_new_with_label(gboolean* cfg, char* label)
{
    GtkWidget* buttonw, * labelw;
    buttonw = prefswin_option_new(cfg);
    labelw  = gtk_label_new(label);
    gtk_misc_set_alignment(GTK_MISC(labelw), 0.0, 0.5);
    gtk_container_add(GTK_CONTAINER(buttonw), labelw);

    return buttonw;
}

static GtkWidget* prefswin_option_new_with_label_to_table(gboolean* cfg, char* label, GtkTable* table, int x, int y)
{
    GtkWidget* buttonw;
    buttonw = prefswin_option_new_with_label(cfg, label);
    gtk_table_attach_defaults(table, buttonw, x, x + 1, y, y + 1);

    return buttonw;
}

static GtkWidget* prefswin_option_new_to_table(gboolean* cfg, GtkTable* table, int x, int y)
{
    GtkWidget* buttonw;
    buttonw = prefswin_option_new(cfg);
    gtk_table_attach_defaults(table, buttonw, x, x + 1, y, y + 1);

    return buttonw;
}

static GtkWidget* prefswin_radio_new(gboolean* cfg, GtkRadioButton* group)
{
    struct option_info* info;
    GtkWidget*          button = gtk_radio_button_new_from_widget(group);

    if (cfg != NULL)
    {
        info         = g_malloc(sizeof(struct option_info));
        info->button = button;
        info->cfg    = cfg;
        option_list  = g_list_prepend(option_list, info);
    }

    return button;
}

static GtkWidget* prefswin_radio_new_with_label(gboolean* cfg, GtkRadioButton* group, char* label)
{
    GtkWidget* buttonw, * labelw;
    buttonw = prefswin_radio_new(cfg, group);
    labelw  = gtk_label_new(label);
    gtk_misc_set_alignment(GTK_MISC(labelw), 0.0, 0.5);
    gtk_container_add(GTK_CONTAINER(buttonw), labelw);

    return buttonw;
}

static void prefswin_options_read_data(void)
{
    GList* node;

    for (node = option_list; node; node = g_list_next(node))
    {
        struct option_info* info = node->data;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(info->button), *(info->cfg));
    }
}

static void prefswin_options_write_data(void)
{
    GList* node;

    for (node = option_list; node; node = g_list_next(node))
    {
        struct option_info* info = node->data;
        *info->cfg = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(info->button));
    }
}

void create_prefs_window(void)
{
    GtkWidget*     prefswin_audio_vbox;
    GtkWidget*     prefswin_audio_ilist, * prefswin_audio_iframe, * prefswin_audio_ivbox;
    GtkWidget*     prefswin_audio_ihbox, * prefswin_audio_ihbbox;
    GtkWidget*     prefswin_audio_oframe, * prefswin_audio_ovbox, * prefswin_audio_olist;
    GtkWidget*     prefswin_audio_ohbox, * prefswin_eplugins_vbox;
    GtkWidget*     prefswin_eplugins_frame, * prefswin_eplugins_hbox;
    GtkWidget*     prefswin_eplugins_hbbox, * prefswin_gplugins_hbbox;
    GtkWidget*     prefswin_gplugins_frame, * prefswin_gplugins_vbox;
    GtkWidget*     prefswin_gplugins_hbox, * prefswin_gplugins_list;

    GtkWidget*     prefswin_vplugins_box, * prefswin_vplugins_vbox;
    GtkWidget*     prefswin_vplugins_frame, * prefswin_vplugins_hbox;
    GtkWidget*     prefswin_vplugins_hbbox;

    GtkWidget*     prefswin_options_frame, * prefswin_options_vbox;
    GtkWidget*     prefswin_mainwin_frame, * prefswin_mainwin_vbox;
    GtkWidget*     prefswin_fonts_vbox, * prefswin_fonts_playlist_frame;
    GtkWidget*     prefswin_fonts_options_vbox, * prefswin_fonts_options_frame;
    GtkWidget*     prefswin_mainwin_font_hbox, * prefswin_mainwin_font_browse;
    GtkWidget*     scrolled_win, * ep_list_hbox, * ep_move_vbox;
    GtkWidget*     prefswin_vbox, * prefswin_hbox, * prefswin_cancel, * prefswin_apply;

    GtkWidget*     prefswin_title_frame, * prefswin_title_vbox;
    GtkWidget*     prefswin_title_hbox, * prefswin_title_vbox2;

    GtkWidget*     options_table;
    GtkWidget*     options_giop, * options_giod, * options_giol, * options_rt;
    GtkWidget*     options_sw, * options_sw_box, * options_sw_label;
    GtkWidget*     options_pbs, * options_pbs_box, * options_pbs_label;
    GtkWidget*     options_pbs_label2, * options_sd_label;
    GtkWidget*     options_gi_box, * options_gi_label;
    GtkWidget*     options_font_hbox, * options_font_vbox;
    GtkWidget*     options_mouse_box, * options_mouse_label;
    GtkAdjustment* options_mouse_adj;
    GtkWidget*     prefswin_title_desc, * prefswin_title_label, * opt;

    char*          titles[1];

    prefswin = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(prefswin), _("Preferences"));
    gtk_window_set_resizable(GTK_WINDOW(prefswin), FALSE);
    gtk_window_set_transient_for(GTK_WINDOW(prefswin), GTK_WINDOW(mainwin));
    g_signal_connect(G_OBJECT(prefswin), "delete_event", G_CALLBACK(prefswin_delete_event), NULL);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin), 10);

    prefswin_vbox     = gtk_vbox_new(FALSE, 10);
    gtk_container_add(GTK_CONTAINER(prefswin), prefswin_vbox);
    prefswin_notebook = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(prefswin_vbox), prefswin_notebook, TRUE, TRUE, 0);

    /*
     * Audio I/O Page
     */

    prefswin_audio_vbox = gtk_vbox_new(FALSE, 0);

    /*
     * Input plugins
     */

    prefswin_audio_iframe = gtk_frame_new(_("Input Plugins"));
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_audio_iframe), 5);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_vbox), prefswin_audio_iframe, TRUE, TRUE, 0);

    prefswin_audio_ivbox = gtk_vbox_new(FALSE, 5);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_audio_ivbox), 5);
    gtk_container_add(GTK_CONTAINER(prefswin_audio_iframe), prefswin_audio_ivbox);

    titles[0]            = _("Input plugins");
    prefswin_audio_ilist = prefs_list_new(titles[0]);
    gtk_widget_set_size_request(prefswin_audio_ilist, -1, 80);
    g_signal_connect(G_OBJECT(gtk_tree_view_get_selection(GTK_TREE_VIEW(prefswin_audio_ilist))), "changed",
                     G_CALLBACK(prefswin_ilist_clicked), NULL);
    scrolled_win = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scrolled_win), prefswin_audio_ilist);
    gtk_container_set_border_width(GTK_CONTAINER(scrolled_win), 5);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_win), GTK_POLICY_AUTOMATIC, GTK_POLICY_ALWAYS);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_ivbox), scrolled_win, TRUE, TRUE, 0);

    prefswin_audio_ihbox = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_ivbox), prefswin_audio_ihbox, FALSE, FALSE, 5);

    prefswin_audio_ihbbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(prefswin_audio_ihbbox), GTK_BUTTONBOX_START);
    gtk_box_set_spacing(GTK_BOX(prefswin_audio_ihbbox), 10);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_ihbox), prefswin_audio_ihbbox, TRUE, TRUE, 0);

    prefswin_audio_iconfig = gtk_button_new_with_label(_("Configure"));
    g_signal_connect(G_OBJECT(prefswin_audio_iconfig), "clicked", G_CALLBACK(prefswin_iconfigure),
                     prefswin_audio_ilist);
    g_signal_connect_swapped(G_OBJECT(prefswin_audio_ilist),
                             "row-activated",
                             G_CALLBACK(gtk_button_clicked),
                             prefswin_audio_iconfig);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_ihbbox), prefswin_audio_iconfig, TRUE, TRUE, 0);
    prefswin_audio_iabout = gtk_button_new_with_label(_("About"));
    g_signal_connect(G_OBJECT(prefswin_audio_iabout), "clicked", G_CALLBACK(prefswin_iabout), prefswin_audio_ilist);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_ihbbox), prefswin_audio_iabout, TRUE, TRUE, 0);

    prefswin_audio_ie_cbox = gtk_check_button_new_with_label(_("Enable plugin"));
    g_signal_connect(G_OBJECT(prefswin_audio_ie_cbox), "toggled", G_CALLBACK(prefswin_ip_toggled),
                     prefswin_audio_ilist);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_ihbox), prefswin_audio_ie_cbox, FALSE, FALSE, 10);

    /*
     * Output plugin
     */

    prefswin_audio_oframe = gtk_frame_new(_("Output Plugin"));
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_audio_oframe), 5);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_vbox), prefswin_audio_oframe, FALSE, FALSE, 0);

    prefswin_audio_ovbox = gtk_vbox_new(FALSE, 10);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_audio_ovbox), 5);
    gtk_container_add(GTK_CONTAINER(prefswin_audio_oframe), prefswin_audio_ovbox);

    prefswin_audio_olist = gtk_combo_box_text_new();
    g_signal_connect(G_OBJECT(prefswin_audio_olist), "changed", G_CALLBACK(prefswin_output_changed), NULL);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_ovbox), prefswin_audio_olist, TRUE, TRUE, 0);

    prefswin_audio_ohbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(prefswin_audio_ohbox), GTK_BUTTONBOX_START);
    gtk_box_set_spacing(GTK_BOX(prefswin_audio_ohbox), 10);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_ovbox), prefswin_audio_ohbox, FALSE, FALSE, 6);

    prefswin_audio_oconfig = gtk_button_new_with_label(_("Configure"));
    g_signal_connect(G_OBJECT(prefswin_audio_oconfig), "clicked", G_CALLBACK(prefswin_oconfigure), NULL);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_ohbox), prefswin_audio_oconfig, TRUE, TRUE, 0);

    prefswin_audio_oabout = gtk_button_new_with_label(_("About"));
    g_signal_connect(G_OBJECT(prefswin_audio_oabout), "clicked", G_CALLBACK(prefswin_oabout), NULL);
    gtk_box_pack_start(GTK_BOX(prefswin_audio_ohbox), prefswin_audio_oabout, TRUE, TRUE, 0);

    gtk_notebook_append_page(GTK_NOTEBOOK(prefswin_notebook), prefswin_audio_vbox,
                             gtk_label_new(_("Audio I/O Plugins")));

    /*
     * Effect plugins
     */

    prefswin_eplugins_frame = gtk_frame_new(_("Effects Plugins"));
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_eplugins_frame), 5);

    prefswin_eplugins_vbox = gtk_vbox_new(FALSE, 10);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_eplugins_vbox), 5);
    gtk_container_add(GTK_CONTAINER(prefswin_eplugins_frame), prefswin_eplugins_vbox);

    prefswin_eplugins_list = eplugins_list_new();
    g_signal_connect(G_OBJECT(gtk_tree_view_get_selection(GTK_TREE_VIEW(prefswin_eplugins_list))),
                     "changed",
                     G_CALLBACK(prefswin_elist_clicked),
                     NULL);
    scrolled_win = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scrolled_win), prefswin_eplugins_list);
    gtk_container_set_border_width(GTK_CONTAINER(scrolled_win), 5);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_win), GTK_POLICY_AUTOMATIC, GTK_POLICY_ALWAYS);

    ep_list_hbox = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(ep_list_hbox), scrolled_win, TRUE, TRUE, 0);

    ep_move_vbox = gtk_vbox_new(FALSE, 5);
    gtk_widget_set_valign(ep_move_vbox, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(ep_list_hbox), ep_move_vbox, FALSE, FALSE, 5);

    prefswin_eplugins_up = gtk_button_new_with_label("↑");
    gtk_widget_set_tooltip_text(prefswin_eplugins_up, _("Move up (called earlier)"));
    g_signal_connect(prefswin_eplugins_up, "clicked",
                     G_CALLBACK(prefswin_eplugins_move), GINT_TO_POINTER(TRUE));
    gtk_box_pack_start(GTK_BOX(ep_move_vbox), prefswin_eplugins_up, FALSE, FALSE, 0);

    prefswin_eplugins_down = gtk_button_new_with_label("↓");
    gtk_widget_set_tooltip_text(prefswin_eplugins_down, _("Move down (called later)"));
    g_signal_connect(prefswin_eplugins_down, "clicked",
                     G_CALLBACK(prefswin_eplugins_move), GINT_TO_POINTER(FALSE));
    gtk_box_pack_start(GTK_BOX(ep_move_vbox), prefswin_eplugins_down, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(prefswin_eplugins_vbox), ep_list_hbox, TRUE, TRUE, 0);

    prefswin_eplugins_hbox = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(prefswin_eplugins_vbox), prefswin_eplugins_hbox, FALSE, FALSE, 5);

    prefswin_eplugins_hbbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(prefswin_eplugins_hbbox), GTK_BUTTONBOX_START);
    gtk_box_set_spacing(GTK_BOX(prefswin_eplugins_hbbox), 10);
    gtk_box_pack_start(GTK_BOX(prefswin_eplugins_hbox), prefswin_eplugins_hbbox, TRUE, TRUE, 0);

    prefswin_eplugins_config = gtk_button_new_with_label(_("Configure"));
    g_signal_connect(G_OBJECT(prefswin_eplugins_config),
                     "clicked",
                     G_CALLBACK(prefswin_econfigure),
                     prefswin_eplugins_list);
    g_signal_connect_swapped(G_OBJECT(prefswin_eplugins_list),
                             "row-activated",
                             G_CALLBACK(gtk_button_clicked),
                             prefswin_eplugins_config);
    gtk_box_pack_start(GTK_BOX(prefswin_eplugins_hbbox), prefswin_eplugins_config, TRUE, TRUE, 0);

    prefswin_eplugins_about = gtk_button_new_with_label(_("About"));
    g_signal_connect(G_OBJECT(prefswin_eplugins_about), "clicked", G_CALLBACK(prefswin_eabout), prefswin_eplugins_list);
    gtk_box_pack_start(GTK_BOX(prefswin_eplugins_hbbox), prefswin_eplugins_about, TRUE, TRUE, 0);

    prefswin_eplugins_use_cbox = gtk_check_button_new_with_label(_("Enable plugin"));
    g_signal_connect(G_OBJECT(prefswin_eplugins_use_cbox),
                     "toggled",
                     G_CALLBACK(prefswin_eplugins_use_cb),
                     prefswin_eplugins_list);
    gtk_box_pack_start(GTK_BOX(prefswin_eplugins_hbox), prefswin_eplugins_use_cbox, FALSE, FALSE, 10);

    gtk_notebook_append_page(GTK_NOTEBOOK(prefswin_notebook), prefswin_eplugins_frame,
                             gtk_label_new(_("Effects Plugins")));

    /*
     * General plugins
     */

    prefswin_gplugins_frame = gtk_frame_new(_("General Plugins"));
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_gplugins_frame), 5);

    prefswin_gplugins_vbox = gtk_vbox_new(FALSE, 10);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_gplugins_vbox), 5);
    gtk_container_add(GTK_CONTAINER(prefswin_gplugins_frame), prefswin_gplugins_vbox);
    titles[0]              = _("General plugins");
    prefswin_gplugins_list = prefs_list_new(titles[0]);
    g_signal_connect(G_OBJECT(gtk_tree_view_get_selection(GTK_TREE_VIEW(prefswin_gplugins_list))),
                     "changed",
                     G_CALLBACK(prefswin_glist_clicked),
                     NULL);
    scrolled_win = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scrolled_win), prefswin_gplugins_list);
    gtk_container_set_border_width(GTK_CONTAINER(scrolled_win), 5);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_win), GTK_POLICY_AUTOMATIC, GTK_POLICY_ALWAYS);
    gtk_box_pack_start(GTK_BOX(prefswin_gplugins_vbox), scrolled_win, TRUE, TRUE, 0);

    prefswin_gplugins_hbox = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(prefswin_gplugins_vbox), prefswin_gplugins_hbox, FALSE, FALSE, 5);

    prefswin_gplugins_hbbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(prefswin_gplugins_hbbox), GTK_BUTTONBOX_START);
    gtk_box_set_spacing(GTK_BOX(prefswin_gplugins_hbbox), 10);
    gtk_box_pack_start(GTK_BOX(prefswin_gplugins_hbox), prefswin_gplugins_hbbox, TRUE, TRUE, 0);

    prefswin_gplugins_config = gtk_button_new_with_label(_("Configure"));
    g_signal_connect(G_OBJECT(prefswin_gplugins_config),
                     "clicked",
                     G_CALLBACK(prefswin_gconfigure),
                     prefswin_gplugins_list);
    g_signal_connect_swapped(G_OBJECT(prefswin_gplugins_list),
                             "row-activated",
                             G_CALLBACK(gtk_button_clicked),
                             prefswin_gplugins_config);
    gtk_box_pack_start(GTK_BOX(prefswin_gplugins_hbbox), prefswin_gplugins_config, TRUE, TRUE, 0);

    prefswin_gplugins_about = gtk_button_new_with_label(_("About"));
    g_signal_connect(G_OBJECT(prefswin_gplugins_about), "clicked", G_CALLBACK(prefswin_gabout), prefswin_gplugins_list);
    gtk_box_pack_start(GTK_BOX(prefswin_gplugins_hbbox), prefswin_gplugins_about, TRUE, TRUE, 0);

    prefswin_gplugins_use_cbox = gtk_check_button_new_with_label(_("Enable plugin"));
    g_signal_connect(G_OBJECT(prefswin_gplugins_use_cbox),
                     "toggled",
                     G_CALLBACK(prefswin_gplugins_use_cb),
                     prefswin_gplugins_list);
    gtk_box_pack_start(GTK_BOX(prefswin_gplugins_hbox), prefswin_gplugins_use_cbox, FALSE, FALSE, 10);

    gtk_notebook_append_page(GTK_NOTEBOOK(prefswin_notebook), prefswin_gplugins_frame,
                             gtk_label_new(_("General Plugins")));

    /*
     * Visualization plugins page
     */

    prefswin_vplugins_box   = gtk_vbox_new(FALSE, 0);

    prefswin_vplugins_frame = gtk_frame_new(_("Visualization Plugins"));
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_vplugins_frame), 5);
    gtk_box_pack_start(GTK_BOX(prefswin_vplugins_box), prefswin_vplugins_frame, TRUE, TRUE, 0);

    prefswin_vplugins_vbox = gtk_vbox_new(FALSE, 10);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_vplugins_vbox), 5);
    gtk_container_add(GTK_CONTAINER(prefswin_vplugins_frame), prefswin_vplugins_vbox);

    titles[0]              = _("Visualization plugins");
    prefswin_vplugins_list = prefs_list_new(titles[0]);
    g_signal_connect(G_OBJECT(gtk_tree_view_get_selection(GTK_TREE_VIEW(prefswin_vplugins_list))),
                     "changed",
                     G_CALLBACK(prefswin_vlist_clicked),
                     NULL);

    scrolled_win = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(scrolled_win), prefswin_vplugins_list);
    gtk_container_set_border_width(GTK_CONTAINER(scrolled_win), 5);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled_win), GTK_POLICY_AUTOMATIC, GTK_POLICY_ALWAYS);
    gtk_box_pack_start(GTK_BOX(prefswin_vplugins_vbox), scrolled_win, TRUE, TRUE, 0);

    prefswin_vplugins_hbox = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(prefswin_vplugins_vbox), prefswin_vplugins_hbox, FALSE, FALSE, 5);

    prefswin_vplugins_hbbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(prefswin_vplugins_hbbox), GTK_BUTTONBOX_START);
    gtk_box_set_spacing(GTK_BOX(prefswin_vplugins_hbbox), 10);
    gtk_box_pack_start(GTK_BOX(prefswin_vplugins_hbox), prefswin_vplugins_hbbox, TRUE, TRUE, 0);

    prefswin_vplugins_config = gtk_button_new_with_label(_("Configure"));
    g_signal_connect(G_OBJECT(prefswin_vplugins_config),
                     "clicked",
                     G_CALLBACK(prefswin_vconfigure),
                     prefswin_vplugins_list);
    g_signal_connect_swapped(G_OBJECT(prefswin_vplugins_list),
                             "row-activated",
                             G_CALLBACK(gtk_button_clicked),
                             prefswin_vplugins_config);
    gtk_box_pack_start(GTK_BOX(prefswin_vplugins_hbbox), prefswin_vplugins_config, TRUE, TRUE, 0);

    prefswin_vplugins_about = gtk_button_new_with_label(_("About"));
    g_signal_connect(G_OBJECT(prefswin_vplugins_about), "clicked", G_CALLBACK(prefswin_vabout), prefswin_vplugins_list);
    gtk_box_pack_start(GTK_BOX(prefswin_vplugins_hbbox), prefswin_vplugins_about, TRUE, TRUE, 0);

    prefswin_vplugins_use_cbox = gtk_check_button_new_with_label(_("Enable plugin"));
    g_signal_connect(G_OBJECT(prefswin_vplugins_use_cbox),
                     "toggled",
                     G_CALLBACK(prefswin_vplugins_use_cb),
                     prefswin_vplugins_list);
    gtk_box_pack_start(GTK_BOX(prefswin_vplugins_hbox), prefswin_vplugins_use_cbox, FALSE, FALSE, 10);

    gtk_notebook_append_page(GTK_NOTEBOOK(prefswin_notebook), prefswin_vplugins_box,
                             gtk_label_new(_("Visualization Plugins")));

    /*
     * Options page
     */

    prefswin_options_vbox  = gtk_vbox_new(FALSE, 0);
    prefswin_options_frame = gtk_frame_new(_("Options"));
    gtk_box_pack_start(GTK_BOX(prefswin_options_vbox), prefswin_options_frame, FALSE, FALSE, 0);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_options_frame), 5);
    options_table = gtk_table_new(10, 2, FALSE);
    gtk_container_add(GTK_CONTAINER(prefswin_options_frame), options_table);
    gtk_container_set_border_width(GTK_CONTAINER(options_table), 5);

    options_gi_box   = gtk_hbox_new(FALSE, 3);
    options_gi_label = gtk_label_new(_("Read info on"));
    gtk_box_pack_start(GTK_BOX(options_gi_box), options_gi_label, FALSE, FALSE, 0);
    options_giop     = prefswin_radio_new_with_label(NULL, NULL, _("play"));
    gtk_widget_set_tooltip_text(options_giop, _("Read song title and length only when starting to play"));
    gtk_box_pack_start(GTK_BOX(options_gi_box), options_giop, FALSE, FALSE, 0);
    options_giod = prefswin_radio_new_with_label(&cfg.get_info_on_demand, GTK_RADIO_BUTTON(options_giop), _("demand"));
    gtk_widget_set_tooltip_text(options_giod, _("Read song title and length when the song is visible in the playlist"));
    gtk_box_pack_start(GTK_BOX(options_gi_box), options_giod, FALSE, FALSE, 0);
    options_giol = prefswin_radio_new_with_label(&cfg.get_info_on_load, GTK_RADIO_BUTTON(options_giop), _("load"));
    gtk_widget_set_tooltip_text(options_giol,
                                _("Read song title and length as soon as the song is loaded to the playlist"));
    gtk_box_pack_start(GTK_BOX(options_gi_box), options_giol, FALSE, FALSE, 0);
    gtk_table_attach_defaults(GTK_TABLE(options_table), options_gi_box, 0, 1, 0, 1);
    prefswin_option_new_with_label_to_table(&cfg.allow_multiple_instances, _("Allow multiple instances"),
                                            GTK_TABLE(options_table), 1, 0);

    prefswin_option_new_with_label_to_table(&cfg.convert_twenty,
                                            _("Convert %20 to space"),
                                            GTK_TABLE(options_table),
                                            0,
                                            1);
    opt = prefswin_option_new_with_label_to_table(&cfg.always_show_cb, _("Always show clutterbar"),
                                                  GTK_TABLE(options_table), 1, 1);
    gtk_widget_set_tooltip_text(opt, _("The \"clutterbar\" is the row of buttons at the left side of the main window"));

    prefswin_option_new_with_label_to_table(&cfg.convert_underscore, _("Convert underscore to space"),
                                            GTK_TABLE(options_table), 0, 2);
    prefswin_option_new_with_label_to_table(&cfg.save_window_position, _("Save window positions"),
                                            GTK_TABLE(options_table), 1, 2);

    prefswin_option_new_with_label_to_table(&cfg.dim_titlebar,
                                            _("Dim titlebar when inactive"),
                                            GTK_TABLE(options_table),
                                            0,
                                            3);
    prefswin_option_new_with_label_to_table(&cfg.show_numbers_in_pl, _("Show numbers in playlist"),
                                            GTK_TABLE(options_table), 1, 3);

    prefswin_option_new_with_label_to_table(&cfg.sort_jump_to_file,
                                            _("Sort \"Jump to file\" alphabetically"),
                                            GTK_TABLE(options_table),
                                            0,
                                            4);
    prefswin_option_new_with_label_to_table(&cfg.eq_doublesize_linked, _("Equalizer doublesize linked"),
                                            GTK_TABLE(options_table), 1, 4);

    options_rt = prefswin_option_new_with_label_to_table(&cfg.use_realtime,
                                                         _("Use realtime priority when available"),
                                                         GTK_TABLE(options_table),
                                                         0,
                                                         5);
    gtk_widget_set_tooltip_text(options_rt, _("Run XMMS with higher priority (not recommended)"));
    g_signal_connect(G_OBJECT(options_rt), "toggled", G_CALLBACK(prefswin_rt_callback), NULL);
    prefswin_option_new_with_label_to_table(&cfg.smooth_title_scroll,
                                            _("Smooth title scroll"),
                                            GTK_TABLE(options_table),
                                            1,
                                            5);

    options_pbs                = prefswin_option_new_to_table(&cfg.pause_between_songs, GTK_TABLE(options_table), 0, 6);
    options_pbs_box            = gtk_hbox_new(FALSE, 5);
    options_pbs_label          = gtk_label_new(_("Pause between songs for"));
    gtk_box_pack_start(GTK_BOX(options_pbs_box), options_pbs_label, FALSE, FALSE, 0);
    prefswin_options_pbs_entry = gtk_entry_new();
    gtk_widget_set_size_request(prefswin_options_pbs_entry, 30, -1);
    gtk_box_pack_start(GTK_BOX(options_pbs_box), prefswin_options_pbs_entry, FALSE, FALSE, 0);
    options_pbs_label2 = gtk_label_new(_("seconds"));
    gtk_box_pack_start(GTK_BOX(options_pbs_box), options_pbs_label2, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(options_pbs), options_pbs_box);

    options_sw                = prefswin_option_new_to_table(&cfg.snap_windows, GTK_TABLE(options_table), 1, 6);
    options_sw_box            = gtk_hbox_new(FALSE, 5);
    options_sw_label          = gtk_label_new(_("Snap windows at"));
    gtk_box_pack_start(GTK_BOX(options_sw_box), options_sw_label, FALSE, FALSE, 0);
    prefswin_options_sd_entry = gtk_entry_new();
    gtk_widget_set_size_request(prefswin_options_sd_entry, 30, -1);
    gtk_box_pack_start(GTK_BOX(options_sw_box), prefswin_options_sd_entry, FALSE, FALSE, 0);
    options_sd_label = gtk_label_new(_("pixels"));
    gtk_box_pack_start(GTK_BOX(options_sw_box), options_sd_label, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(options_sw), options_sw_box);

    prefswin_option_new_with_label_to_table(&cfg.show_wm_decorations,
                                            _("Show window manager decorations"),
                                            GTK_TABLE(options_table), 0, 7);
    opt = prefswin_option_new_with_label_to_table(
        &cfg.use_backslash_as_dir_delimiter,
        _("Use \'\\\' as a directory delimiter"),
        GTK_TABLE(options_table), 1, 7);
    gtk_widget_set_tooltip_text(opt, _("Recommended if you want to load playlists "
                                       "that was created in MS Windows"));

    options_mouse_box           = gtk_hbox_new(FALSE, 5);
    options_mouse_label         = gtk_label_new(_("Mouse Wheel adjusts Volume by (%)"));
    gtk_box_pack_start(GTK_BOX(options_mouse_box), options_mouse_label, FALSE, FALSE, 0);
    options_mouse_adj           = gtk_adjustment_new(cfg.mouse_change, 1, 100, 1, 1, 1);
    prefswin_options_mouse_spin = gtk_spin_button_new(GTK_ADJUSTMENT(options_mouse_adj), 1, 0);
    gtk_widget_set_size_request(prefswin_options_mouse_spin, 45, -1);
    gtk_box_pack_start(GTK_BOX(options_mouse_box), prefswin_options_mouse_spin, FALSE, FALSE, 0);
    gtk_table_attach_defaults(GTK_TABLE(options_table), options_mouse_box, 0, 1, 8, 9);

    prefswin_option_new_with_label_to_table(&cfg.use_pl_metadata,
                                            _("Use meta-data in playlists"),
                                            GTK_TABLE(options_table), 1, 8);
#ifdef HAVE_MPRIS
    opt = prefswin_option_new_with_label_to_table(&cfg.mpris,
                                                  _("Media player control (MPRIS)"),
                                                  GTK_TABLE(options_table), 0, 9);
    gtk_widget_set_tooltip_text(opt, _("Let media keys and desktop player controls "
                                       "control XMMS over D-Bus"));
#endif

    gtk_notebook_append_page(GTK_NOTEBOOK(prefswin_notebook), prefswin_options_vbox, gtk_label_new(_("Options")));

    /*
     * Fonts page
     */

    prefswin_fonts_vbox          = gtk_vbox_new(FALSE, 0);
    prefswin_fonts_options_frame = gtk_frame_new(_("Options"));
    gtk_box_pack_start(GTK_BOX(prefswin_fonts_vbox), prefswin_fonts_options_frame, FALSE, FALSE, 0);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_fonts_options_frame), 5);
    prefswin_fonts_options_vbox = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(prefswin_fonts_options_frame), prefswin_fonts_options_vbox);
    /* The "use fontsets" option is obsolete; Pango handles all scripts */

    prefswin_fonts_playlist_frame = gtk_frame_new(_("Playlist"));
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_fonts_playlist_frame), 5);
    gtk_box_pack_start(GTK_BOX(prefswin_fonts_vbox), prefswin_fonts_playlist_frame, FALSE, FALSE, 0);
    options_font_vbox = gtk_vbox_new(FALSE, 5);
    gtk_container_set_border_width(GTK_CONTAINER(options_font_vbox), 5);
    gtk_container_add(GTK_CONTAINER(prefswin_fonts_playlist_frame), options_font_vbox);
    options_font_hbox            = gtk_hbox_new(FALSE, 5);
    gtk_box_pack_start(GTK_BOX(options_font_vbox), options_font_hbox, TRUE, TRUE, 0);
    prefswin_options_font_entry  = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(options_font_hbox), prefswin_options_font_entry, TRUE, TRUE, 0);
    prefswin_options_font_browse = gtk_button_new_with_label(_("Browse"));
    g_signal_connect(G_OBJECT(prefswin_options_font_browse), "clicked", G_CALLBACK(prefswin_font_browse_cb), NULL);
    gtk_widget_set_size_request(prefswin_options_font_browse, 85, 17);
    gtk_box_pack_start(GTK_BOX(options_font_hbox), prefswin_options_font_browse, FALSE, TRUE, 0);

    prefswin_mainwin_frame = gtk_frame_new(_("Main Window"));
    gtk_box_pack_start(GTK_BOX(prefswin_fonts_vbox), prefswin_mainwin_frame, FALSE, FALSE, 0);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_mainwin_frame), 5);
    prefswin_mainwin_vbox = gtk_vbox_new(FALSE, 10);
    gtk_container_add(GTK_CONTAINER(prefswin_mainwin_frame), prefswin_mainwin_vbox);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_mainwin_vbox), 5);

    prefswin_mainwin_xfont = prefswin_option_new_with_label(&cfg.mainwin_use_xfont, _("Use X font"));
    gtk_box_pack_start(GTK_BOX(prefswin_mainwin_vbox), prefswin_mainwin_xfont, TRUE, TRUE, 0);

    prefswin_mainwin_font_hbox   = gtk_hbox_new(FALSE, 5);
    gtk_box_pack_start(GTK_BOX(prefswin_mainwin_vbox), prefswin_mainwin_font_hbox, TRUE, TRUE, 0);
    prefswin_mainwin_font_entry  = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(prefswin_mainwin_font_hbox), prefswin_mainwin_font_entry, TRUE, TRUE, 0);
    prefswin_mainwin_font_browse = gtk_button_new_with_label(_("Browse"));
    g_signal_connect(G_OBJECT(prefswin_mainwin_font_browse),
                     "clicked",
                     G_CALLBACK(prefswin_mainwin_font_browse_cb),
                     NULL);
    gtk_widget_set_size_request(prefswin_mainwin_font_browse, 85, 17);
    gtk_box_pack_start(GTK_BOX(prefswin_mainwin_font_hbox), prefswin_mainwin_font_browse, FALSE, TRUE, 0);

    gtk_notebook_append_page(GTK_NOTEBOOK(prefswin_notebook), prefswin_fonts_vbox, gtk_label_new(_("Fonts")));

    /*
     * Title page
     */
    prefswin_title_vbox  = gtk_vbox_new(FALSE, 0);
    prefswin_title_frame = gtk_frame_new(_("Title"));
    gtk_box_pack_start(GTK_BOX(prefswin_title_vbox), prefswin_title_frame, FALSE, FALSE, 0);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_title_frame), 5);
    prefswin_title_vbox2 = gtk_vbox_new(FALSE, 10);
    gtk_container_add(GTK_CONTAINER(prefswin_title_frame), prefswin_title_vbox2);
    gtk_container_set_border_width(GTK_CONTAINER(prefswin_title_vbox2), 5);

    prefswin_title_hbox  = gtk_hbox_new(FALSE, 5);
    gtk_box_pack_start(GTK_BOX(prefswin_title_vbox2), prefswin_title_hbox, FALSE, FALSE, 0);
    prefswin_title_label = gtk_label_new(_("Title format:"));
    gtk_box_pack_start(GTK_BOX(prefswin_title_hbox), prefswin_title_label, FALSE, FALSE, 0);
    prefswin_title_entry = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(prefswin_title_hbox), prefswin_title_entry, TRUE, TRUE, 0);

    prefswin_title_desc = xmms_titlestring_descriptions("pagfFetndyc", 2);
    gtk_box_pack_start(GTK_BOX(prefswin_title_vbox2), prefswin_title_desc, FALSE, FALSE, 0);

    gtk_notebook_append_page(GTK_NOTEBOOK(prefswin_notebook), prefswin_title_vbox, gtk_label_new(_("Title")));

    /*
     * Ok, Cancel & Apply
     */

    prefswin_hbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(prefswin_hbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(prefswin_hbox), 5);
    gtk_box_pack_start(GTK_BOX(prefswin_vbox), prefswin_hbox, FALSE, FALSE, 0);

    prefswin_ok = gtk_button_new_with_label(_("Ok"));
    g_signal_connect(G_OBJECT(prefswin_ok), "clicked", G_CALLBACK(prefswin_ok_cb), NULL);
    gtk_widget_set_can_default(prefswin_ok, TRUE);
    gtk_box_pack_start(GTK_BOX(prefswin_hbox), prefswin_ok, TRUE, TRUE, 0);
    prefswin_cancel = gtk_button_new_with_label(_("Cancel"));
    g_signal_connect(G_OBJECT(prefswin_cancel), "clicked", G_CALLBACK(prefswin_cancel_cb), NULL);
    gtk_widget_set_can_default(prefswin_cancel, TRUE);
    gtk_box_pack_start(GTK_BOX(prefswin_hbox), prefswin_cancel, TRUE, TRUE, 0);
    prefswin_apply = gtk_button_new_with_label(_("Apply"));
    g_signal_connect(G_OBJECT(prefswin_apply), "clicked", G_CALLBACK(prefswin_apply_cb), NULL);
    gtk_widget_set_can_default(prefswin_apply, TRUE);
    gtk_box_pack_start(GTK_BOX(prefswin_hbox), prefswin_apply, TRUE, TRUE, 0);

    add_input_plugins(GTK_TREE_VIEW(prefswin_audio_ilist));
    add_output_plugins(GTK_COMBO_BOX(prefswin_audio_olist));
    add_general_plugins(GTK_TREE_VIEW(prefswin_gplugins_list));
    add_effect_plugins(GTK_TREE_VIEW(prefswin_eplugins_list));
    add_vis_plugins(GTK_TREE_VIEW(prefswin_vplugins_list));
}

void prefswin_output_cb(GtkWidget* w, gpointer item);

static void prefswin_output_changed(GtkComboBox* combo, gpointer data)
{
    (void) data;

    if (gtk_combo_box_get_active(combo) >= 0)
    {
        prefswin_output_cb(GTK_WIDGET(combo), GINT_TO_POINTER(gtk_combo_box_get_active(combo)));
    }
}

void prefswin_output_cb(GtkWidget* w, gpointer item)
{
    (void) w;
    OutputPlugin* cp;
    GList*        output;

    selected_oplugin = GPOINTER_TO_INT(item);
    output           = get_output_list();
    cp               = (OutputPlugin*) g_list_nth(output, GPOINTER_TO_INT(item))->data;

    if (cp->configure != NULL)
    {
        gtk_widget_set_sensitive(prefswin_audio_oconfig, 1);
    }
    else
    {
        gtk_widget_set_sensitive(prefswin_audio_oconfig, 0);
    }

    if (cp->about != NULL)
    {
        gtk_widget_set_sensitive(prefswin_audio_oabout, 1);
    }
    else
    {
        gtk_widget_set_sensitive(prefswin_audio_oabout, 0);
    }
}

void gen_module_description(gchar* file, gchar* desc, gchar** full_desc)
{
    (*full_desc) = g_strdup_printf("%s   [%s]", desc, g_basename(file));
}

void add_output_plugins(GtkComboBox* omenu)
{
    GList*        olist = get_output_list();
    gchar*        description;
    OutputPlugin* op, * cp = get_current_output_plugin();
    gint          i = 0;

    if (!olist)
    {
        gtk_widget_set_sensitive(GTK_WIDGET(omenu), FALSE);
        gtk_widget_set_sensitive(prefswin_audio_oconfig, FALSE);
        gtk_widget_set_sensitive(prefswin_audio_oabout, FALSE);
        return;
    }

    g_signal_handlers_block_by_func(omenu, prefswin_output_changed, NULL);
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(omenu));

    while (olist)
    {
        op = (OutputPlugin*) olist->data;

        if (olist->data == cp)
        {
            selected_oplugin = i;
        }

        gen_module_description(op->filename, op->description, &description);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(omenu), description);
        g_free(description);

        olist = olist->next;
        i++;
    }

    gtk_combo_box_set_active(omenu, selected_oplugin);
    g_signal_handlers_unblock_by_func(omenu, prefswin_output_changed, NULL);

    if (cp->configure != NULL)
    {
        gtk_widget_set_sensitive(prefswin_audio_oconfig, TRUE);
    }
    else
    {
        gtk_widget_set_sensitive(prefswin_audio_oconfig, FALSE);
    }

    if (cp->about != NULL)
    {
        gtk_widget_set_sensitive(prefswin_audio_oabout, TRUE);
    }
    else
    {
        gtk_widget_set_sensitive(prefswin_audio_oabout, FALSE);
    }
}

void add_effect_plugins(GtkTreeView* clist)
{
    GtkListStore* store   = GTK_LIST_STORE(gtk_tree_view_get_model(clist));
    GList*        enabled = get_effect_enabled_list();
    GList*        l;
    gint          n       = 1;

    gtk_list_store_clear(store);

    /* The enabled plugins first, in the order they are called ... */
    for (l = enabled; l; l = l->next)
    {
        eplugins_append(store, l->data, n++);
    }

    /* ... then the disabled ones, alphabetically. */
    for (l = get_effect_list(); l; l = l->next)
    {
        if (!g_list_find(enabled, l->data))
        {
            eplugins_append(store, l->data, 0);
        }
    }

    gtk_widget_set_sensitive(prefswin_eplugins_use_cbox, 0);
    gtk_widget_set_sensitive(prefswin_eplugins_config, 0);
    gtk_widget_set_sensitive(prefswin_eplugins_about, 0);
    gtk_widget_set_sensitive(prefswin_eplugins_up, 0);
    gtk_widget_set_sensitive(prefswin_eplugins_down, 0);
}

void add_general_plugins(GtkTreeView* clist)
{
    GList*         glist = get_general_list();
    gchar*         description, * temp;
    GeneralPlugin* gp;
    gint           i = 0;

    prefs_list_clear(clist);

    while (glist)
    {
        gp = (GeneralPlugin*) glist->data;
        gen_module_description(gp->filename, gp->description, &description);

        if (general_enabled(i))
        {
            temp        = g_strconcat(description, _(" (enabled)"), NULL);
            g_free(description);
            description = temp;
        }

        prefs_list_append(clist, description);
        g_free(description);
        glist = glist->next;
        i++;
    }

    gtk_widget_set_sensitive(prefswin_gplugins_use_cbox, 0);
    gtk_widget_set_sensitive(prefswin_gplugins_config, 0);
    gtk_widget_set_sensitive(prefswin_gplugins_about, 0);
}

void add_vis_plugins(GtkTreeView* clist)
{
    GList*     glist = get_vis_list();
    gchar*     description, * temp;
    VisPlugin* vp;
    gint       i = 0;

    prefs_list_clear(clist);

    while (glist)
    {
        vp = (VisPlugin*) glist->data;
        gen_module_description(vp->filename, vp->description, &description);

        if (vis_enabled(i))
        {
            temp        = g_strconcat(description, _(" (enabled)"), NULL);
            g_free(description);
            description = temp;
        }

        prefs_list_append(clist, description);
        g_free(description);
        glist = glist->next;
        i++;
    }

    gtk_widget_set_sensitive(prefswin_vplugins_use_cbox, 0);
    gtk_widget_set_sensitive(prefswin_vplugins_config, 0);
    gtk_widget_set_sensitive(prefswin_vplugins_about, 0);
}

void add_input_plugins(GtkTreeView* clist)
{
    GList*       ilist = get_input_list();
    gchar*       description, * temp;
    InputPlugin* ip;

    prefs_list_clear(clist);

    while (ilist)
    {
        ip = (InputPlugin*) ilist->data;

        gen_module_description(ip->filename, ip->description, &description);

        if (g_list_find(disabled_iplugins, ip))
        {
            temp        = g_strconcat(description, _(" (disabled)"), NULL);
            g_free(description);
            description = temp;
        }

        prefs_list_append(clist, description);
        g_free(description);
        ilist = ilist->next;
    }

    gtk_widget_set_sensitive(prefswin_audio_ie_cbox, 0);
    gtk_widget_set_sensitive(prefswin_audio_iconfig, 0);
    gtk_widget_set_sensitive(prefswin_audio_iabout, 0);
}

void show_prefs_window(void)
{
    char temp[10];

    if (gtk_widget_get_visible(prefswin))
    {
        gtk_window_present(GTK_WINDOW(prefswin));
        return;
    }

    is_opening = TRUE;

    gtk_entry_set_text(GTK_ENTRY(prefswin_options_font_entry), cfg.playlist_font);
    gtk_entry_set_text(GTK_ENTRY(prefswin_mainwin_font_entry), cfg.mainwin_font);
    gtk_entry_set_text(GTK_ENTRY(prefswin_title_entry), cfg.gentitle_format);
    sprintf(temp, "%u", cfg.snap_distance);
    gtk_entry_set_text(GTK_ENTRY(prefswin_options_sd_entry), temp);
    prefswin_options_read_data();
    sprintf(temp, "%u", cfg.pause_between_songs_time);
    gtk_entry_set_text(GTK_ENTRY(prefswin_options_pbs_entry), temp);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(prefswin_options_mouse_spin), cfg.mouse_change);

    gtk_widget_show_all(prefswin);
    gtk_widget_grab_default(prefswin_ok);

    GDK_THREADS_LEAVE();

    while (g_main_context_iteration(NULL, FALSE))
    { }

    GDK_THREADS_ENTER();

    is_opening = FALSE;
}

void prefswin_show_vis_plugins_page(void)
{
    gtk_notebook_set_current_page(GTK_NOTEBOOK(prefswin_notebook), 3);
}
