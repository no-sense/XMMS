/*  XMMS - ALSA output plugin
 *  Copyright (C) 2001-2003 Matthieu Sozeau <mattam@altern.org>
 *  Copyright (C) 2003-2004 Haavard Kvaalen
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
#include "alsa.h"
#include <stdio.h>

static GtkWidget* configure_win = NULL;
static GtkWidget* buffer_time_spin, * period_time_spin;
static GtkWidget* mmap_button, * mixer_card_combo, * softvolume_toggle_button;

static GtkWidget* devices_combo, * mixer_devices_combo;

#define GET_SPIN_INT(spin) \
        gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(spin))
#define GET_TOGGLE(tb)  gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(tb))
#define GET_CHARS(edit) gtk_editable_get_chars(GTK_EDITABLE(edit), 0, -1)

static void configure_win_ok_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    g_free(alsa_cfg.pcm_device);
    alsa_cfg.pcm_device  = GET_CHARS(gtk_bin_get_child(GTK_BIN(devices_combo)));
    alsa_cfg.buffer_time = GET_SPIN_INT(buffer_time_spin);
    alsa_cfg.period_time = GET_SPIN_INT(period_time_spin);
    alsa_cfg.mmap        = GET_TOGGLE(mmap_button);
    alsa_cfg.soft_volume = GET_TOGGLE(softvolume_toggle_button);

    if (gtk_combo_box_get_active_id(GTK_COMBO_BOX(mixer_card_combo)))
    {
        alsa_cfg.mixer_card = atoi(
            gtk_combo_box_get_active_id(GTK_COMBO_BOX(mixer_card_combo)));
    }

    g_free(alsa_cfg.mixer_device);
    alsa_cfg.mixer_device = GET_CHARS(gtk_bin_get_child(GTK_BIN(mixer_devices_combo)));

    alsa_save_config();
    gtk_widget_destroy(configure_win);
}

void alsa_save_config(void)
{
    ConfigFile* cfgfile = xmms_cfg_open_default_file();

    xmms_cfg_write_int(cfgfile, "ALSA", "buffer_time", alsa_cfg.buffer_time);
    xmms_cfg_write_int(cfgfile, "ALSA", "period_time", alsa_cfg.period_time);
    xmms_cfg_write_boolean(cfgfile, "ALSA", "mmap", alsa_cfg.mmap);
    xmms_cfg_write_string(cfgfile, "ALSA", "pcm_device", alsa_cfg.pcm_device);
    xmms_cfg_write_int(cfgfile, "ALSA", "mixer_card", alsa_cfg.mixer_card);
    xmms_cfg_write_string(cfgfile, "ALSA", "mixer_device", alsa_cfg.mixer_device);
    xmms_cfg_write_boolean(cfgfile, "ALSA", "soft_volume",
                           alsa_cfg.soft_volume);
    xmms_cfg_write_int(cfgfile, "ALSA", "volume_left", alsa_cfg.vol.left);
    xmms_cfg_write_int(cfgfile, "ALSA", "volume_right", alsa_cfg.vol.right);
    xmms_cfg_write_default_file(cfgfile);
    xmms_cfg_free(cfgfile);
}

/*
 * Lists the controls of `card` that have a playback volume in `combo`
 * (NULL: only count them).  Returns their number, < 0 if the mixer can't
 * be opened.
 */
static int get_mixer_devices(GtkComboBoxText* combo, int card)
{
    int               err = 0, count = 0;
    snd_mixer_t*      mixer = NULL;
    snd_mixer_elem_t* current;

    if (combo)
    {
        gtk_combo_box_text_remove_all(combo);
    }

    if ((err = alsa_get_mixer(&mixer, card)) < 0)
    {
        return err;
    }

    current = snd_mixer_first_elem(mixer);

    while (current)
    {
        const char* sname = snd_mixer_selem_get_name(current);

        if (snd_mixer_selem_is_active(current) &&
            snd_mixer_selem_has_playback_volume(current))
        {
            if (combo)
            {
                gtk_combo_box_text_append_text(combo, sname);
            }

            count++;
        }

        current = snd_mixer_elem_next(current);
    }

    snd_mixer_close(mixer);

    return count;
}

/*
 * Fills the mixer card list: the card's name is shown, its number is the
 * entry's ID (that is what gets stored).  Only cards with a playback
 * volume control are listed (not webcams or HDMI-only cards), except card
 * `selected`, which is always listed and selected; if it isn't present (an
 * unplugged USB device) it is listed by number, so the setting isn't
 * changed by just opening the dialog.
 */
static void get_mixer_cards(GtkComboBoxText* combo, int selected)
{
    snd_ctl_card_info_t* info;
    snd_ctl_t*           ctl;
    int                  card  = -1;
    gboolean             found = FALSE;
    char                 dev[32], id[16];

    snd_ctl_card_info_alloca(&info);

    while (snd_card_next(&card) == 0 && card >= 0)
    {
        snprintf(dev, sizeof(dev), "hw:%d", card);

        if (snd_ctl_open(&ctl, dev, 0) < 0)
        {
            continue;
        }

        if (snd_ctl_card_info(ctl, info) >= 0 &&
            (card == selected || get_mixer_devices(NULL, card) > 0))
        {
            snprintf(id, sizeof(id), "%d", card);
            gtk_combo_box_text_append(combo, id, snd_ctl_card_info_get_name(info));
            found |= card == selected;
        }

        snd_ctl_close(ctl);
    }

    snprintf(id, sizeof(id), "%d", selected);

    if (!found)
    {
        char* descr = g_strdup_printf(_("Card %d (not present)"), selected);

        gtk_combo_box_text_append(combo, id, descr);
        g_free(descr);
    }

    gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), id);
}

static void add_device(GtkComboBox* combo, const char* device,
                       const char* descr)
{
    GtkListStore* store = GTK_LIST_STORE(gtk_combo_box_get_model(combo));
    GtkTreeIter   iter;

    /* column 0 is put into the entry, column 1 is shown in the list */
    gtk_list_store_append(store, &iter);
    gtk_list_store_set(store, &iter, 0, device, 1, descr, -1);
}

static void get_devices_for_card(GtkComboBox* combo, int card)
{
    int             pcm_device = -1;
    int             err        = 0;
    snd_pcm_info_t* pcm_info;
    snd_ctl_t*      ctl;
    char            dev[64];
    char*           card_name;

    sprintf(dev, "hw:%i", card);

    if ((err = snd_ctl_open(&ctl, dev, 0)) < 0)
    {
        printf("snd_ctl_open() failed: %s", snd_strerror(-err));
        return;
    }

    if ((err = snd_card_get_name(card, &card_name)) != 0)
    {
        g_warning("snd_card_get_name() failed: %s", snd_strerror(-err));
        card_name = _("Unknown soundcard");
    }

    snd_pcm_info_alloca(&pcm_info);

    for (;;)
    {
        char* device, * descr;

        if ((err = snd_ctl_pcm_next_device(ctl, &pcm_device)) < 0)
        {
            g_warning("snd_ctl_pcm_next_device() failed: %s",
                      snd_strerror(-err));
            pcm_device = -1;
        }

        if (pcm_device < 0)
        {
            break;
        }

        snd_pcm_info_set_device(pcm_info, pcm_device);
        snd_pcm_info_set_subdevice(pcm_info, 0);
        snd_pcm_info_set_stream(pcm_info, SND_PCM_STREAM_PLAYBACK);

        if ((err = snd_ctl_pcm_info(ctl, pcm_info)) < 0)
        {
            if (err != -ENOENT)
            {
                g_warning("get_devices_for_card(): "
                          "snd_ctl_pcm_info() "
                          "failed (%d:%d): %s.", card,
                          pcm_device, snd_strerror(-err));
            }

            continue;
        }

        device = g_strdup_printf("hw:%d,%d", card, pcm_device);
        descr  = g_strconcat(card_name, ": ",
                             snd_pcm_info_get_name(pcm_info),
                             " (", device, ")", NULL);
        add_device(combo, device, descr);
        g_free(descr);
        g_free(device);
    }

    snd_ctl_close(ctl);
}

static void get_devices(GtkComboBox* combo)
{
    int   card = -1;
    int   err  = 0;
    char* descr;

    descr = g_strdup_printf(_("Default PCM device (%s)"), "default");
    add_device(combo, "default", descr);
    g_free(descr);

    if ((err = snd_card_next(&card)) != 0)
    {
        g_warning("snd_next_card() failed: %s", snd_strerror(-err));
        return;
    }

    while (card > -1)
    {
        get_devices_for_card(combo, card);

        if ((err = snd_card_next(&card)) != 0)
        {
            g_warning("snd_next_card() failed: %s",
                      snd_strerror(-err));
            break;
        }
    }
}

static void mixer_card_cb(GtkComboBox* combo, gpointer data)
{
    (void) data;
    const char* id = gtk_combo_box_get_active_id(combo);

    if (id)
    {
        /* A card that isn't present leaves the list of controls empty */
        get_mixer_devices(GTK_COMBO_BOX_TEXT(mixer_devices_combo), atoi(id));
    }
}

static void softvolume_toggle_cb(GtkToggleButton* widget, gpointer data)
{
    (void) data;
    gboolean softvolume = gtk_toggle_button_get_active(widget);
    gtk_widget_set_sensitive(GTK_WIDGET(mixer_card_combo), !softvolume);
    gtk_widget_set_sensitive(GTK_WIDGET(mixer_devices_combo), !softvolume);
}

void alsa_configure(void)
{
    GtkWidget*       vbox, * notebook;
    GtkWidget*       dev_vbox, * adevice_frame, * adevice_box;
    GtkWidget*       mixer_frame, * mixer_box, * mixer_card_box;
    GtkWidget*       buffer_frame, * buffer_vbox, * buffer_table;
    GtkWidget*       buffer_time_label, * period_time_label;
    GtkAdjustment*   buffer_time_adj, * period_time_adj;
    GtkWidget*       bbox, * ok, * cancel;
    GtkListStore*    devices_store;
    GtkCellRenderer* renderer;

    if (configure_win)
    {
        gtk_window_present(GTK_WINDOW(configure_win));
        return;
    }

    configure_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    g_signal_connect(G_OBJECT(configure_win), "destroy",
                     G_CALLBACK(gtk_widget_destroyed),
                     &configure_win);
    gtk_window_set_title(GTK_WINDOW(configure_win),
                         _("ALSA Driver configuration"));
    gtk_window_set_resizable(GTK_WINDOW(configure_win), FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(configure_win), 10);

    vbox = gtk_vbox_new(FALSE, 10);
    gtk_container_add(GTK_CONTAINER(configure_win), vbox);

    notebook = gtk_notebook_new();
    gtk_box_pack_start(GTK_BOX(vbox), notebook, TRUE, TRUE, 0);

    dev_vbox = gtk_vbox_new(FALSE, 5);
    gtk_container_set_border_width(GTK_CONTAINER(dev_vbox), 5);

    adevice_frame = gtk_frame_new(_("Audio device:"));
    gtk_box_pack_start(GTK_BOX(dev_vbox), adevice_frame, FALSE, FALSE, 0);

    adevice_box = gtk_vbox_new(FALSE, 5);
    gtk_container_set_border_width(GTK_CONTAINER(adevice_box), 5);
    gtk_container_add(GTK_CONTAINER(adevice_frame), adevice_box);

    devices_store = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    devices_combo = gtk_combo_box_new_with_model_and_entry(
        GTK_TREE_MODEL(devices_store));
    g_object_unref(devices_store);
    gtk_combo_box_set_entry_text_column(GTK_COMBO_BOX(devices_combo), 0);
    /* Show the description in the popup, not the device name */
    gtk_cell_layout_clear(GTK_CELL_LAYOUT(devices_combo));
    renderer = gtk_cell_renderer_text_new();
    gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(devices_combo), renderer, TRUE);
    gtk_cell_layout_set_attributes(GTK_CELL_LAYOUT(devices_combo), renderer,
                                   "text", 1, NULL);
    gtk_box_pack_start(GTK_BOX(adevice_box), devices_combo,
                       FALSE, FALSE, 0);
    get_devices(GTK_COMBO_BOX(devices_combo));
    gtk_entry_set_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(devices_combo))),
                       alsa_cfg.pcm_device);

    mixer_frame = gtk_frame_new(_("Mixer:"));
    gtk_box_pack_start(GTK_BOX(dev_vbox), mixer_frame, FALSE, FALSE, 0);

    mixer_box = gtk_vbox_new(FALSE, 5);
    gtk_container_set_border_width(GTK_CONTAINER(mixer_box), 5);
    gtk_container_add(GTK_CONTAINER(mixer_frame), mixer_box);

    softvolume_toggle_button = gtk_check_button_new_with_label(
        _("Use software volume control"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(softvolume_toggle_button),
                                 alsa_cfg.soft_volume);

    g_signal_connect(G_OBJECT(softvolume_toggle_button), "toggled",
                     G_CALLBACK(softvolume_toggle_cb), NULL);

    gtk_box_pack_start(GTK_BOX(mixer_box), softvolume_toggle_button,
                       FALSE, FALSE, 0);

    mixer_card_box = gtk_hbox_new(FALSE, 5);
    gtk_box_pack_start(GTK_BOX(mixer_box), mixer_card_box,
                       FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(mixer_card_box),
                       gtk_label_new(_("Mixer card:")), FALSE, FALSE, 0);

    mixer_devices_combo = gtk_combo_box_text_new_with_entry();

    mixer_card_combo    = gtk_combo_box_text_new();
    get_mixer_cards(GTK_COMBO_BOX_TEXT(mixer_card_combo), alsa_cfg.mixer_card);
    get_mixer_devices(GTK_COMBO_BOX_TEXT(mixer_devices_combo), alsa_cfg.mixer_card);
    gtk_entry_set_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(mixer_devices_combo))),
                       alsa_cfg.mixer_device);

    g_signal_connect(G_OBJECT(mixer_card_combo), "changed",
                     G_CALLBACK(mixer_card_cb), NULL);

    gtk_box_pack_start(GTK_BOX(mixer_card_box), mixer_card_combo,
                       TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(mixer_card_box),
                       gtk_label_new(_("Mixer device:")), FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(mixer_card_box),
                       mixer_devices_combo, TRUE, TRUE, 0);

    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), dev_vbox,
                             gtk_label_new(_("Device settings")));

    buffer_frame = gtk_frame_new(_("Advanced settings:"));
    gtk_container_set_border_width(GTK_CONTAINER(buffer_frame), 5);

    buffer_vbox = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(buffer_frame), buffer_vbox);

    gtk_container_set_border_width(GTK_CONTAINER(buffer_vbox), 5);

    buffer_table = gtk_table_new(2, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(buffer_table), 5);
    gtk_table_set_col_spacings(GTK_TABLE(buffer_table), 5);
    gtk_box_pack_start(GTK_BOX(buffer_vbox), buffer_table, FALSE, FALSE, 0);

    buffer_time_label = gtk_label_new(_("Buffer time (ms):"));
    gtk_label_set_justify(GTK_LABEL(buffer_time_label), GTK_JUSTIFY_LEFT);
    gtk_misc_set_alignment(GTK_MISC(buffer_time_label), 0, 0.5);
    gtk_table_attach(GTK_TABLE(buffer_table), buffer_time_label,
                     0, 1, 0, 1, GTK_FILL, 0, 0, 0);

    buffer_time_adj  = gtk_adjustment_new(alsa_cfg.buffer_time,
                                          200, 1000000, 100, 100, 0);
    buffer_time_spin = gtk_spin_button_new(GTK_ADJUSTMENT(buffer_time_adj),
                                           8, 0);
    gtk_widget_set_size_request(buffer_time_spin, 60, -1);
    gtk_table_attach(GTK_TABLE(buffer_table), buffer_time_spin,
                     1, 2, 0, 1, 0, 0, 0, 0);

    period_time_label = gtk_label_new(_("Period time (ms):"));
    gtk_label_set_justify(GTK_LABEL(period_time_label), GTK_JUSTIFY_LEFT);
    gtk_misc_set_alignment(GTK_MISC(period_time_label), 0, 0.5);
    gtk_table_attach(GTK_TABLE(buffer_table), period_time_label,
                     0, 1, 1, 2, GTK_FILL, 0, 0, 0);
    period_time_adj  = gtk_adjustment_new(alsa_cfg.period_time,
                                          1, 500, 1, 100, 0);
    period_time_spin = gtk_spin_button_new(GTK_ADJUSTMENT(period_time_adj),
                                           8, 0);

    gtk_widget_set_size_request(period_time_spin, 60, -1);
    gtk_table_attach(GTK_TABLE(buffer_table), period_time_spin,
                     1, 2, 1, 2, 0, 0, 0, 0);

    mmap_button = gtk_check_button_new_with_label(_("Mmap mode"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(mmap_button),
                                 alsa_cfg.mmap);
    gtk_box_pack_start(GTK_BOX(buffer_vbox), mmap_button, FALSE, FALSE, 0);

    gtk_notebook_append_page(GTK_NOTEBOOK(notebook), buffer_frame,
                             gtk_label_new(_("Advanced settings")));

    bbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bbox), 5);
    gtk_box_pack_start(GTK_BOX(vbox), bbox, FALSE, FALSE, 0);

    ok = gtk_button_new_with_label(_("Ok"));
    g_signal_connect(G_OBJECT(ok), "clicked", G_CALLBACK(configure_win_ok_cb), NULL);
    gtk_widget_set_can_default(ok, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), ok, TRUE, TRUE, 0);
    gtk_widget_grab_default(ok);

    cancel = gtk_button_new_with_label(_("Cancel"));
    g_signal_connect_swapped(G_OBJECT(cancel), "clicked",
                             G_CALLBACK(gtk_widget_destroy), G_OBJECT(configure_win));
    gtk_widget_set_can_default(cancel, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), cancel, TRUE, TRUE, 0);

    gtk_widget_show_all(configure_win);

    softvolume_toggle_cb(GTK_TOGGLE_BUTTON(softvolume_toggle_button), NULL);
}
