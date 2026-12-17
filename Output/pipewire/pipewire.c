/*  XMMS - PipeWire output plugin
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

#include "pipewire.h"

#include <string.h>

#define PIPEWIRE_DEFAULT_BUFFER_TIME 500

PipeWireConfig pipewire_cfg;

OutputPlugin   pipewire_op =
{
    NULL,
    NULL,
    NULL,
    pipewire_init,
    pipewire_about,
    pipewire_configure,
    pipewire_get_volume,
    pipewire_set_volume,
    pipewire_open,
    pipewire_write,
    pipewire_close,
    pipewire_flush,
    pipewire_pause,
    pipewire_free,
    pipewire_playing,
    pipewire_get_output_time,
    pipewire_get_written_time,
};

OutputPlugin* get_oplugin_info(void)
{
    pipewire_op.description = g_strdup_printf(_("PipeWire %s output plugin"), VERSION);
    return &pipewire_op;
}

void pipewire_init(void)
{
    ConfigFile* cfgfile;

    pipewire_cfg.target      = NULL;
    pipewire_cfg.buffer_time = PIPEWIRE_DEFAULT_BUFFER_TIME;

    if ((cfgfile = xmms_cfg_open_default_file()) != NULL)
    {
        xmms_cfg_read_string(cfgfile, "PipeWire", "target", &pipewire_cfg.target);
        xmms_cfg_read_int(cfgfile, "PipeWire", "buffer_time", &pipewire_cfg.buffer_time);
        xmms_cfg_free(cfgfile);
    }

    pipewire_cfg.buffer_time = CLAMP(pipewire_cfg.buffer_time, 50, 10000);
}

void pipewire_save_config(void)
{
    ConfigFile* cfgfile;

    if ((cfgfile = xmms_cfg_open_default_file()) == NULL)
    {
        cfgfile = xmms_cfg_new();
    }

    xmms_cfg_write_string(cfgfile, "PipeWire", "target",
                          pipewire_cfg.target ? pipewire_cfg.target : "");
    xmms_cfg_write_int(cfgfile, "PipeWire", "buffer_time", pipewire_cfg.buffer_time);
    xmms_cfg_write_default_file(cfgfile);
    xmms_cfg_free(cfgfile);
}

/* ---------------------------------------------------------------- */
/* About box                                                          */

void pipewire_about(void)
{
    static GtkWidget* dialog;

    if (dialog != NULL)
    {
        gtk_window_present(GTK_WINDOW(dialog));
        return;
    }

    dialog = xmms_show_message(
        _("About PipeWire Output Plugin"),
        _("XMMS PipeWire output plugin\n\n"
          "Plays audio directly through PipeWire."),
        _("Ok"), FALSE, NULL, NULL);
    g_signal_connect(G_OBJECT(dialog), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), &dialog);
}

/* ---------------------------------------------------------------- */
/* Configuration dialog                                               */

static GtkWidget* configure_win;
static GtkWidget* target_combo, * buffer_spin;
/* Sink node names, in the same order as the combo rows after "Default" */
static GList*     sink_names;

static void free_sink_names(void)
{
    g_list_free_full(sink_names, g_free);
    sink_names = NULL;
}

/*
 * The combo shows "Default" plus the descriptions of PipeWire's audio
 * sinks.  A node name that isn't in the list can be typed in.
 */
static void fill_target_combo(void)
{
    GtkComboBoxText* combo = GTK_COMBO_BOX_TEXT(target_combo);
    GtkWidget*       entry = gtk_bin_get_child(GTK_BIN(target_combo));
    GList*           descriptions, * n, * d;
    gint             active = 0, i;

    free_sink_names();
    gtk_combo_box_text_remove_all(combo);
    gtk_combo_box_text_append(combo, "", _("Default"));

    sink_names = pipewire_get_sinks(&descriptions);

    for (n = sink_names, d = descriptions, i = 1; n && d; n = n->next, d = d->next, i++)
    {
        gtk_combo_box_text_append(combo, n->data, d->data);

        if (pipewire_cfg.target && !strcmp(pipewire_cfg.target, n->data))
        {
            active = i;
        }
    }

    g_list_free_full(descriptions, g_free);

    if (pipewire_cfg.target && *pipewire_cfg.target && active == 0)
    {
        /* Configured sink not available; keep showing its name */
        gtk_entry_set_text(GTK_ENTRY(entry), pipewire_cfg.target);
    }
    else
    {
        gtk_combo_box_set_active(GTK_COMBO_BOX(target_combo), active);
    }
}

/* The node name for what is shown in the combo */
static gchar* get_selected_target(void)
{
    const gchar* id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(target_combo));
    const gchar* text;

    if (id)
    {
        return g_strdup(id);
    }

    /* Typed in by the user */
    text = gtk_entry_get_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(target_combo))));
    return g_strstrip(g_strdup(text));
}

static void configure_ok_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;

    g_free(pipewire_cfg.target);
    pipewire_cfg.target      = get_selected_target();
    pipewire_cfg.buffer_time = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(buffer_spin));

    pipewire_save_config();
    gtk_widget_destroy(configure_win);
}

static void configure_destroy_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;

    free_sink_names();
    configure_win = NULL;
}

void pipewire_configure(void)
{
    GtkWidget*     vbox, * frame, * grid, * label, * bbox, * ok, * cancel;
    GtkAdjustment* adj;

    if (configure_win)
    {
        gtk_window_present(GTK_WINDOW(configure_win));
        return;
    }

    configure_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(configure_win), _("PipeWire Configuration"));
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

    label = gtk_label_new(_("Device:"));
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), label, 0, 0, 1, 1);
    target_combo = gtk_combo_box_text_new_with_entry();
    gtk_widget_set_tooltip_text(target_combo,
                                _("The PipeWire sink to play to.  "
                                  "Changes take effect for the next song."));
    gtk_widget_set_hexpand(target_combo, TRUE);
    gtk_grid_attach(GTK_GRID(grid), target_combo, 1, 0, 1, 1);

    frame = gtk_frame_new(_("Buffering:"));
    gtk_box_pack_start(GTK_BOX(vbox), frame, FALSE, FALSE, 0);
    grid  = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(grid), 5);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 5);
    gtk_container_add(GTK_CONTAINER(frame), grid);
    label       = gtk_label_new(_("Buffer length (ms):"));
    gtk_grid_attach(GTK_GRID(grid), label, 0, 0, 1, 1);
    adj         = gtk_adjustment_new(pipewire_cfg.buffer_time, 50, 10000, 10, 100, 0);
    buffer_spin = gtk_spin_button_new(adj, 10, 0);
    gtk_widget_set_tooltip_text(buffer_spin,
                                _("Audio buffered by XMMS ahead of PipeWire.  "
                                  "Changes take effect for the next song."));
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

    /* Talks to PipeWire; done after the widgets exist */
    fill_target_combo();

    gtk_widget_grab_default(ok);
    gtk_widget_show_all(configure_win);
}
