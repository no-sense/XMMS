/*  XMMS - PulseAudio output plugin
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

#include "pulse.h"

#include <string.h>

#define PULSE_DEFAULT_BUFFER_TIME 500

PulseConfig  pulse_cfg;

OutputPlugin pulse_op =
{
    NULL,
    NULL,
    NULL,
    pulse_init,
    pulse_about,
    pulse_configure,
    pulse_get_volume,
    pulse_set_volume,
    pulse_open,
    pulse_write,
    pulse_close,
    pulse_flush,
    pulse_pause,
    pulse_free,
    pulse_playing,
    pulse_get_output_time,
    pulse_get_written_time,
};

OutputPlugin* get_oplugin_info(void)
{
    pulse_op.description = g_strdup_printf(_("PulseAudio %s output plugin"), VERSION);
    return &pulse_op;
}

void pulse_init(void)
{
    ConfigFile* cfgfile;

    pulse_cfg.server      = NULL;
    pulse_cfg.sink        = NULL;
    pulse_cfg.buffer_time = PULSE_DEFAULT_BUFFER_TIME;

    if ((cfgfile = xmms_cfg_open_default_file()) != NULL)
    {
        xmms_cfg_read_string(cfgfile, "PulseAudio", "server", &pulse_cfg.server);
        xmms_cfg_read_string(cfgfile, "PulseAudio", "sink", &pulse_cfg.sink);
        xmms_cfg_read_int(cfgfile, "PulseAudio", "buffer_time", &pulse_cfg.buffer_time);
        xmms_cfg_free(cfgfile);
    }

    pulse_cfg.buffer_time = CLAMP(pulse_cfg.buffer_time, 50, 10000);
}

void pulse_save_config(void)
{
    ConfigFile* cfgfile;

    if ((cfgfile = xmms_cfg_open_default_file()) == NULL)
    {
        cfgfile = xmms_cfg_new();
    }

    xmms_cfg_write_string(cfgfile, "PulseAudio", "server",
                          pulse_cfg.server ? pulse_cfg.server : "");
    xmms_cfg_write_string(cfgfile, "PulseAudio", "sink",
                          pulse_cfg.sink ? pulse_cfg.sink : "");
    xmms_cfg_write_int(cfgfile, "PulseAudio", "buffer_time", pulse_cfg.buffer_time);
    xmms_cfg_write_default_file(cfgfile);
    xmms_cfg_free(cfgfile);
}

/* ---------------------------------------------------------------- */
/* About box                                                          */

void pulse_about(void)
{
    static GtkWidget* dialog;

    if (dialog != NULL)
    {
        gtk_window_present(GTK_WINDOW(dialog));
        return;
    }

    dialog = xmms_show_message(
        _("About PulseAudio Output Plugin"),
        _("PulseAudio output plugin\n\n"
          "Plays audio through a PulseAudio sound server."),
        _("Ok"), FALSE, NULL, NULL);
    g_signal_connect(G_OBJECT(dialog), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), &dialog);
}

/* ---------------------------------------------------------------- */
/* Configuration dialog                                               */

static GtkWidget* configure_win;
static GtkWidget* server_entry, * sink_combo, * buffer_spin;
static gchar*     listed_server;     /* server whose sinks the combo shows */
/* Sink names, in the same order as the combo rows after "Default" */
static GList*     sink_names;

static void free_sink_names(void)
{
    g_list_free_full(sink_names, g_free);
    sink_names = NULL;
}

/*
 * The combo shows "Default" plus the descriptions of server's sinks,
 * with sink selected.  A sink name that isn't in the list can be typed
 * in.
 */
static void fill_sink_combo(const gchar* server, const gchar* sink)
{
    GtkComboBoxText* combo = GTK_COMBO_BOX_TEXT(sink_combo);
    GtkWidget*       entry = gtk_bin_get_child(GTK_BIN(sink_combo));
    GList*           descriptions, * n, * d;
    gint             active = 0, i;

    free_sink_names();
    gtk_combo_box_text_remove_all(combo);
    gtk_combo_box_text_append(combo, "", _("Default"));

    g_free(listed_server);
    listed_server = g_strdup(server ? server : "");
    sink_names    = pulse_get_sinks(server, &descriptions);

    for (n = sink_names, d = descriptions, i = 1; n && d; n = n->next, d = d->next, i++)
    {
        gtk_combo_box_text_append(combo, n->data, d->data);

        if (sink && !strcmp(sink, n->data))
        {
            active = i;
        }
    }

    g_list_free_full(descriptions, g_free);

    if (sink && *sink && active == 0)
    {
        /* Sink not available; keep showing its name */
        gtk_entry_set_text(GTK_ENTRY(entry), sink);
    }
    else
    {
        gtk_combo_box_set_active(GTK_COMBO_BOX(sink_combo), active);
    }
}

/* The sink name for what is shown in the combo */
static gchar* get_selected_sink(void)
{
    const gchar* id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(sink_combo));
    const gchar* text;

    if (id)
    {
        return g_strdup(id);
    }

    /* Typed in by the user */
    text = gtk_entry_get_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(sink_combo))));
    return g_strstrip(g_strdup(text));
}

/* List the sinks of the server in the entry if it changed */
static void server_changed(void)
{
    gchar* server;

    /* Focus can leave the entry while the dialog is being destroyed */
    if (!configure_win || gtk_widget_in_destruction(configure_win))
    {
        return;
    }

    server = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(server_entry))));

    if (g_strcmp0(server, listed_server))
    {
        gchar* sink = get_selected_sink();

        fill_sink_combo(server, sink);
        g_free(sink);
    }

    g_free(server);
}

static void server_activate_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    server_changed();
}

static gboolean server_focus_out_cb(GtkWidget* w, GdkEvent* event, gpointer data)
{
    (void) w;
    (void) event;
    (void) data;
    server_changed();
    return FALSE;
}

static void configure_ok_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    pulse_set_config(g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(server_entry)))),
                     get_selected_sink(),
                     gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(buffer_spin)));

    pulse_save_config();
    gtk_widget_destroy(configure_win);
}

static void configure_destroy_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    free_sink_names();
    g_free(listed_server);
    listed_server = NULL;
    configure_win = NULL;
}

void pulse_configure(void)
{
    GtkWidget*     vbox, * frame, * grid, * label, * bbox, * ok, * cancel;
    GtkAdjustment* adj;

    if (configure_win)
    {
        gtk_window_present(GTK_WINDOW(configure_win));
        return;
    }

    configure_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(configure_win), _("PulseAudio Configuration"));
    gtk_window_set_resizable(GTK_WINDOW(configure_win), FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(configure_win), 10);
    g_signal_connect(G_OBJECT(configure_win), "destroy",
                     G_CALLBACK(configure_destroy_cb), NULL);

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_add(GTK_CONTAINER(configure_win), vbox);

    frame = gtk_frame_new(_("Output:"));
    gtk_box_pack_start(GTK_BOX(vbox), frame, FALSE, FALSE, 0);
    grid  = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 5);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 5);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 5);
    gtk_container_add(GTK_CONTAINER(frame), grid);

    label = gtk_label_new(_("Server:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 0, 1, 1);
    server_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(server_entry), _("Default"));

    if (pulse_cfg.server)
    {
        gtk_entry_set_text(GTK_ENTRY(server_entry), pulse_cfg.server);
    }

    gtk_widget_set_tooltip_text(server_entry,
                                _("Leave empty to use the default server.  "
                                  "Changes take effect for the next song."));
    gtk_widget_set_hexpand(server_entry, TRUE);
    gtk_grid_attach(GTK_GRID(grid), server_entry, 1, 0, 1, 1);
    /* Another server: list its sinks */
    g_signal_connect(G_OBJECT(server_entry), "activate", G_CALLBACK(server_activate_cb), NULL);
    g_signal_connect(G_OBJECT(server_entry), "focus-out-event", G_CALLBACK(server_focus_out_cb), NULL);

    label = gtk_label_new(_("Device:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 1, 1, 1);
    sink_combo = gtk_combo_box_text_new_with_entry();
    gtk_widget_set_tooltip_text(sink_combo,
                                _("The PulseAudio sink to play to.  "
                                  "Changes take effect for the next song."));
    gtk_grid_attach(GTK_GRID(grid), sink_combo, 1, 1, 1, 1);

    frame = gtk_frame_new(_("Buffering:"));
    gtk_box_pack_start(GTK_BOX(vbox), frame, FALSE, FALSE, 0);
    grid  = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 5);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 5);
    gtk_container_add(GTK_CONTAINER(frame), grid);
    label       = gtk_label_new(_("Buffer length (ms):"));
    gtk_grid_attach(GTK_GRID(grid), label, 0, 0, 1, 1);
    adj         = gtk_adjustment_new(pulse_cfg.buffer_time, 50, 10000, 10, 100, 0);
    buffer_spin = gtk_spin_button_new(adj, 10, 0);
    gtk_grid_attach(GTK_GRID(grid), buffer_spin, 1, 0, 1, 1);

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

    /* Talks to the server; done after the widgets exist */
    fill_sink_combo(pulse_cfg.server, pulse_cfg.sink);

    gtk_widget_grab_default(ok);
    gtk_widget_show_all(configure_win);
}
