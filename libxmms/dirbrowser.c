/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2002  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
 *  Copyright (C) 1999-2002  Haavard Kvaalen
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
 * GTK+ 3 port: the hand-made GtkCTree directory browser has been
 * replaced by a GtkFileChooserDialog in folder-selection mode.
 */

#include "config.h"

#include "../xmms/i18n.h"

#include <gtk/gtk.h>
#include "dirbrowser.h"

static void dirbrowser_response(GtkDialog* dialog, gint response, gpointer data)
{
    void(*handler) (gchar*) = data;

    if (response == GTK_RESPONSE_ACCEPT && handler)
    {
        GSList* list, * node;

        list = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(dialog));

        for (node = list; node; node = node->next)
        {
            handler(node->data);
            g_free(node->data);
        }

        g_slist_free(list);
    }

    gtk_widget_destroy(GTK_WIDGET(dialog));
}

GtkWidget* xmms_create_dir_browser(gchar* title, gchar* current_path, GtkSelectionMode mode, void(*handler) (gchar*))
{
    GtkWidget* dialog;

    dialog = gtk_file_chooser_dialog_new(title, NULL,
                                         GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
                                         _("_Cancel"), GTK_RESPONSE_CANCEL,
                                         _("_OK"), GTK_RESPONSE_ACCEPT,
                                         NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dialog),
                                         mode == GTK_SELECTION_MULTIPLE);
    gtk_file_chooser_set_local_only(GTK_FILE_CHOOSER(dialog), TRUE);

    if (current_path && *current_path)
    {
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), current_path);
    }

    g_signal_connect(dialog, "response", G_CALLBACK(dirbrowser_response), handler);

    return dialog;
}
