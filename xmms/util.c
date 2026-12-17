/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2001  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
 *  Copyright (C) 1999-2001  Haavard Kvaalen <havardk@xmms.org>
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
#include <X11/Xlib.h>
#include <sys/ipc.h>
#include <ctype.h>
#ifdef HAVE_FTS_H
#include <fts.h>
#endif

/*
 * find_file_recursively() by Joerg Schuler Wed, 17 Feb 1999 23:50:52
 * +0100 Placed under GPL version 2 or (at your option) any later
 * version
 */
/*
 * find <file> in directory <dirname> or subdirectories.  return
 * pointer to complete filename which has to be freed by calling
 * "g_free()" after use. Returns NULL if file could not be found.
 */
gchar* find_file_recursively(const char* dirname, const char* file)
{
    DIR*           dir;
    struct dirent* dirent;
    char*          result, * found;
    struct stat    buf;

    if ((dir = opendir(dirname)) == NULL)
    {
        return NULL;
    }

    while ((dirent = readdir(dir)) != NULL)
    {
        /* Don't scan "." and ".." */
        if (!strcmp(dirent->d_name, ".") ||
            !strcmp(dirent->d_name, "..") ||
            (dirent->d_type != DT_REG && dirent->d_type != DT_DIR && dirent->d_type != DT_UNKNOWN))
        {
            continue;
        }

        /* We need this in order to find out if file is directory */
        found = g_strconcat(dirname, "/", dirent->d_name, NULL);

        if (lstat(found, &buf) != 0)
        {
            /* Error occured */
            g_free(found);
            closedir(dir);
            return NULL;
        }

        if (S_ISREG(buf.st_mode))
        {
            /* Normal file -- maybe just what we are looking for? */
            if (!strcasecmp(dirent->d_name, file))
            {
                if (strlen(found) > FILENAME_MAX)
                {
                    /* No good! File + path too long */
                    g_free(found);
                    closedir(dir);
                    return NULL;
                }
                else
                {
                    closedir(dir);
                    return found;
                }
            }
        }

        g_free(found);
    }

    rewinddir(dir);

    while ((dirent = readdir(dir)) != NULL)
    {
        /* Don't scan "." and ".." */
        if (!strcmp(dirent->d_name, ".") ||
            !strcmp(dirent->d_name, "..") ||
            (dirent->d_type != DT_REG && dirent->d_type != DT_DIR && dirent->d_type != DT_UNKNOWN))
        {
            continue;
        }

        /* We need this in order to find out if file is directory */
        found = g_strconcat(dirname, "/", dirent->d_name, NULL);

        if (lstat(found, &buf) != 0)
        {
            /* Error occured */
            g_free(found);
            closedir(dir);
            return NULL;
        }

        if (S_ISDIR(buf.st_mode))
        {
            /* Found directory -- descend into it */
            result = find_file_recursively(found, file);

            if (result != NULL)
            {                   /* Found file there -- exit */
                g_free(found);
                closedir(dir);
                return result;
            }
        }

        g_free(found);
    }

    closedir(dir);
    return NULL;
}

void del_directory(const char* dirname)
{
#ifdef HAVE_FTS_H
    char* const argv[2] = {(char*) dirname, NULL};
    FTS*        fts;
    FTSENT*     p;

    fts = fts_open(argv, FTS_PHYSICAL, (int(*)())NULL);

    while ((p = fts_read(fts)) != NULL)
    {
        switch (p->fts_info)
        {
        case FTS_D:
            break;
        case FTS_DNR:
        case FTS_ERR:
            break;
        case FTS_DP:
            rmdir(p->fts_accpath);
            break;
        default:
            unlink(p->fts_accpath);
            break;
        }
    }

    fts_close(fts);
#else /* !HAVE_FTS_H */
    DIR*           dir;
    struct dirent* dirent;
    char*          file;

    if ((dir = opendir(dirname)) != NULL)
    {
        while ((dirent = readdir(dir)) != NULL)
        {
            if (strcmp(dirent->d_name, ".") && strcmp(dirent->d_name, ".."))
            {
                file = g_strdup_printf("%s/%s", dirname, dirent->d_name);

                if (unlink(file) == -1)
                {
                    if (errno == EISDIR)
                    {
                        del_directory(file);
                    }
                }

                g_free(file);
            }
        }

        closedir(dir);
    }

    rmdir(dirname);
#endif /* !HAVE_FTS_H */
}

static char* read_string(const char* filename, const char* section, const char* key, gboolean comment)
{
    char*   buffer, * ret_buffer = NULL;
    size_t  length, off = 0, len = 0;
    GError* error         = NULL;
    int     found_section = 0;

    if (!filename)
    {
        return NULL;
    }

    if (!g_file_get_contents(filename, &buffer, &length, &error))
    {
        g_printerr("Error opening %s: %s\n", filename, error->message);
        g_clear_error(&error);
        return NULL;
    }

    while (!ret_buffer && off < length)
    {
        while (off < length &&
               (buffer[off] == '\r' || buffer[off] == '\n' ||
                buffer[off] == ' ' || buffer[off] == '\t'))
        {
            off++;
        }

        if (off >= length)
        {
            break;
        }

        if (buffer[off] == '[')
        {
            int slen = strlen(section);
            off++;
            found_section = 0;

            if (off + slen + 1 < length &&
                !strncasecmp(section, &buffer[off], slen))
            {
                off += slen;

                if (buffer[off] == ']')
                {
                    off++;
                    found_section = 1;
                }
            }
        }
        else if (found_section && off + strlen(key) < length &&
                 !strncasecmp(key, &buffer[off], strlen(key)))
        {
            off += strlen(key);

            while (off < length &&
                   (buffer[off] == ' ' || buffer[off] == '\t'))
            {
                off++;
            }

            if (off >= length)
            {
                break;
            }

            if (buffer[off] == '=')
            {
                off++;

                while (off < length &&
                       (buffer[off] == ' ' ||
                        buffer[off] == '\t'))
                {
                    off++;
                }

                if (off >= length)
                {
                    break;
                }

                len = 0;

                while (off + len < length &&
                       buffer[off + len] != '\r' &&
                       buffer[off + len] != '\n' &&
                       (!comment ||
                        buffer[off + len] != ';'))
                {
                    len++;
                }

                ret_buffer = g_strndup(&buffer[off], len);
                off       += len;
            }
        }

        while (off < length &&
               buffer[off] != '\r' && buffer[off] != '\n')
        {
            off++;
        }
    }

    g_free(buffer);
    return ret_buffer;
}

char* read_ini_string(const char* filename, const char* section, const char* key)
{
    return read_string(filename, section, key, TRUE);
}

char* read_ini_string_no_comment(const char* filename, const char* section, const char* key)
{
    return read_string(filename, section, key, FALSE);
}

GArray* string_to_garray(const gchar* str)
{
    GArray*      array;
    long         temp;
    const gchar* ptr = str;
    gchar*       endptr;

    array = g_array_new(FALSE, TRUE, sizeof(gint));

    for (;;)
    {
        gint val;
        temp = strtol(ptr, &endptr, 10);

        if (ptr == endptr)
        {
            break;
        }

        val = (gint) CLAMP(temp, G_MININT, G_MAXINT);
        g_array_append_val(array, val);
        ptr = endptr;

        while (!isdigit((unsigned char)*ptr) && (*ptr) != '\0')
        {
            ptr++;
        }

        if (*ptr == '\0')
        {
            break;
        }
    }

    return (array);
}

GArray* read_ini_array(const gchar* filename, const gchar* section, const gchar* key)
{
    gchar*  temp;
    GArray* a;

    if ((temp = read_ini_string(filename, section, key)) == NULL)
    {
        return NULL;
    }

    a = string_to_garray(temp);
    g_free(temp);
    return a;
}

void glist_movedown(GList* list)
{
    gpointer temp;

    if (g_list_next(list))
    {
        temp             = list->data;
        list->data       = list->next->data;
        list->next->data = temp;
    }
}

void glist_moveup(GList* list)
{
    gpointer temp;

    if (g_list_previous(list))
    {
        temp             = list->data;
        list->data       = list->prev->data;
        list->prev->data = temp;
    }
}

/*
 * Menus.  All menus are GMenuModels whose items refer to actions in
 * the "app." namespace, i.e. GActions added to the GtkApplication
 * (xmms_app).  Keyboard accelerators are registered with
 * gtk_application_set_accels_for_action().
 */

struct MenuPos
{
    gint x, y;
};

static void util_menu_position(GtkMenu* menu, gint* x, gint* y, gboolean* push_in, gpointer data)
{
    GtkRequisition  requisition;
    struct MenuPos* pos     = data;
    GdkRectangle    area;
    GdkDisplay*     display = gtk_widget_get_display(GTK_WIDGET(menu));
    GdkMonitor*     monitor = gdk_display_get_monitor_at_point(display, pos->x, pos->y);

    gtk_widget_get_preferred_size(GTK_WIDGET(menu), NULL, &requisition);

    if (monitor)
    {
        gdk_monitor_get_geometry(monitor, &area);
    }
    else
    {
        area.x      = area.y = 0;
        area.width  = gdk_screen_width();
        area.height = gdk_screen_height();
    }

    /* The menu is always kept within the screen */
    *x       = CLAMP(pos->x - 2, area.x, MAX(area.x, area.x + area.width - requisition.width));
    *y       = CLAMP(pos->y - 2, area.y, MAX(area.y, area.y + area.height - requisition.height));
    *push_in = FALSE;
}

/*
 * Pop up a menu for 'model' at root coordinates (x,y).  The GtkMenu
 * is created once per model and cached.
 */
void util_menu_popup(GMenuModel* model, guint x, guint y,
                     guint mouse_button, guint32 time)
{
    static struct MenuPos pos;
    GtkWidget*            menu;

    menu = g_object_get_data(G_OBJECT(model), "xmms-popup-menu");

    if (!menu)
    {
        menu = gtk_menu_new_from_model(model);
        /* Actions are looked up through the attach widget */
        gtk_menu_attach_to_widget(GTK_MENU(menu), mainwin, NULL);
        g_object_set_data(G_OBJECT(model), "xmms-popup-menu", menu);
    }

    pos.x = x;
    pos.y = y;
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, util_menu_position,
                   &pos, mouse_button, time);
}

/*
 * Append an item for action "app.<action>" to 'menu'.  For radio
 * items 'target' is the string state the item represents.
 */
void util_menu_append(GMenu* menu, const gchar* label, const gchar* action, const gchar* target)
{
    GMenuItem* item;
    gchar*     detailed = g_strconcat("app.", action, NULL);

    item = g_menu_item_new(label, NULL);

    if (target)
    {
        g_menu_item_set_action_and_target_value(item, detailed, g_variant_new_string(target));
    }
    else
    {
        g_menu_item_set_detailed_action(item, detailed);
    }

    g_menu_append_item(menu, item);
    g_object_unref(item);
    g_free(detailed);
}

/*
 * Start a new section in 'menu'.  Sections are separated by
 * separators when shown.
 */
GMenu* util_menu_new_section(GMenu* menu)
{
    GMenu* section = g_menu_new();

    g_menu_append_section(menu, NULL, G_MENU_MODEL(section));
    g_object_unref(section);
    return section;
}

GMenu* util_menu_new_submenu(GMenu* menu, const gchar* label)
{
    GMenu* submenu = g_menu_new();

    g_menu_append_submenu(menu, label, G_MENU_MODEL(submenu));
    g_object_unref(submenu);
    return submenu;
}

void util_set_accel(const gchar* action, const gchar* accel)
{
    gchar*       detailed  = g_strconcat("app.", action, NULL);
    const gchar* accels[2] = {accel, NULL};

    gtk_application_set_accels_for_action(xmms_app, detailed, accels);
    g_free(detailed);
}

GSimpleAction* util_action_lookup(const gchar* name)
{
    GAction* action = g_action_map_lookup_action(G_ACTION_MAP(xmms_app), name);

    if (!action)
    {
        g_warning("Unknown action: %s", name);
    }

    return G_SIMPLE_ACTION(action);
}

gboolean util_action_get_active(const gchar* name)
{
    GVariant* state;
    gboolean  ret;

    state = g_action_group_get_action_state(G_ACTION_GROUP(xmms_app), name);

    if (!state)
    {
        return FALSE;
    }

    ret = g_variant_get_boolean(state);
    g_variant_unref(state);
    return ret;
}

/*
 * Set the state of a boolean (toggle) action.  Like
 * gtk_check_menu_item_set_active() did, this runs the action's
 * handler if the state changes.
 */
void util_action_set_active(const gchar* name, gboolean active)
{
    if (util_action_get_active(name) != active)
    {
        g_action_group_change_action_state(G_ACTION_GROUP(xmms_app), name,
                                           g_variant_new_boolean(active));
    }
}

/* Set the state of a toggle or radio action without running its handler */
void util_action_set_state(const gchar* name, GVariant* state)
{
    GSimpleAction* action = util_action_lookup(name);

    if (action)
    {
        g_simple_action_set_state(action, state);
    }
}

void util_action_set_enabled(const gchar* name, gboolean enabled)
{
    GSimpleAction* action = util_action_lookup(name);

    if (action)
    {
        g_simple_action_set_enabled(action, enabled);
    }
}

static gint util_find_compare_func(gconstpointer a, gconstpointer b)
{
    return strcasecmp(a, b);
}

static void util_add_url_callback(GtkWidget* w, GtkWidget* entry)
{
    (void)       w;
    const gchar* text;
    GList*       node;

    text = gtk_entry_get_text(GTK_ENTRY(entry));

    if (!g_list_find_custom(cfg.url_history, text, util_find_compare_func))
    {
        cfg.url_history = g_list_prepend(cfg.url_history, g_strdup(text));

        while (g_list_length(cfg.url_history) > 30)
        {
            node            = g_list_last(cfg.url_history);
            g_free(node->data);
            cfg.url_history = g_list_remove_link(cfg.url_history, node);
        }
    }
}

GtkWidget* util_create_add_url_window(gchar* caption, GCallback ok_func, GCallback enqueue_func)
{
    GtkWidget* win, * vbox, * bbox, * ok, * enqueue, * cancel, * combo, * entry;
    GList*     node;

    win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win), caption);
    gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_MOUSE);
    gtk_window_set_default_size(GTK_WINDOW(win), 400, -1);
    gtk_container_set_border_width(GTK_CONTAINER(win), 10);

    vbox = gtk_vbox_new(FALSE, 10);
    gtk_container_add(GTK_CONTAINER(win), vbox);

    combo = gtk_combo_box_text_new_with_entry();

    for (node = cfg.url_history; node; node = node->next)
    {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combo), node->data);
    }

    entry = gtk_bin_get_child(GTK_BIN(combo));
    g_signal_connect(G_OBJECT(entry), "activate", G_CALLBACK(util_add_url_callback), entry);
    g_signal_connect(G_OBJECT(entry), "activate", G_CALLBACK(ok_func), entry);
    gtk_box_pack_start(GTK_BOX(vbox), combo, FALSE, FALSE, 0);
    gtk_window_set_focus(GTK_WINDOW(win), entry);
    gtk_entry_set_text(GTK_ENTRY(entry), "");
    gtk_widget_show(combo);

    bbox = gtk_hbutton_box_new();
    gtk_box_pack_start(GTK_BOX(vbox), bbox, FALSE, FALSE, 0);
    gtk_widget_show(bbox);
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bbox), 5);

    ok = gtk_button_new_with_label(_("Ok"));
    g_signal_connect(G_OBJECT(ok), "clicked", G_CALLBACK(util_add_url_callback), entry);
    g_signal_connect(G_OBJECT(ok), "clicked", G_CALLBACK(ok_func), entry);

    gtk_widget_set_can_default(ok, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), ok, FALSE, FALSE, 0);
    gtk_widget_grab_default(ok);
    gtk_widget_show(ok);

    if (enqueue_func)
    {
        /* I18N: "Enqueue" here means "Add to playlist" */
        enqueue = gtk_button_new_with_label(_("Enqueue"));
        g_signal_connect(G_OBJECT(enqueue), "clicked", G_CALLBACK(util_add_url_callback), entry);
        g_signal_connect(G_OBJECT(enqueue), "clicked", G_CALLBACK(enqueue_func), entry);
        gtk_widget_set_can_default(enqueue, TRUE);
        gtk_box_pack_start(GTK_BOX(bbox), enqueue, FALSE, FALSE, 0);
        gtk_widget_show(enqueue);
    }

    cancel = gtk_button_new_with_label(_("Cancel"));
    g_signal_connect_swapped(G_OBJECT(cancel), "clicked", G_CALLBACK(gtk_widget_destroy), G_OBJECT(win));
    gtk_widget_set_can_default(cancel, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), cancel, FALSE, FALSE, 0);
    gtk_widget_show(cancel);

    gtk_widget_show(vbox);
    return win;
}

/*
 * File browser.  GTK+ 1.2 used a heavily customized GtkFileSelection
 * here; GTK+ 3 uses a GtkFileChooserDialog with extra buttons.
 */

enum
{
    FILEBROWSER_RESPONSE_ADD_SELECTED = 1,
    FILEBROWSER_RESPONSE_ADD_ALL,
    FILEBROWSER_RESPONSE_ADD
};

static void filebrowser_remember_path(GtkFileChooser* chooser)
{
    gchar* folder = gtk_file_chooser_get_current_folder(chooser);

    if (!folder)
    {
        return;
    }

    g_free(cfg.filesel_path);
    /* This will give an extra slash if the current dir is the root. */
    cfg.filesel_path = g_strconcat(folder, "/", NULL);
    g_free(folder);
}

/*
 * Compare file names the way people expect: case-insensitive, and with
 * numbers compared by value, so that "Track 2" comes before "Track 10".
 * Names that are equal apart from leading zeros or case are ordered by
 * strcmp() so the result is stable.
 */
gint util_strnatcasecmp(const gchar* a, const gchar* b)
{
    const guchar* p = (const guchar*) a, * q = (const guchar*) b;

    while (*p && *q)
    {
        if (g_ascii_isdigit(*p) && g_ascii_isdigit(*q))
        {
            const guchar* ps, * qs;
            gsize         plen, qlen;

            while (*p == '0' && g_ascii_isdigit(p[1]))
            {
                p++;
            }

            while (*q == '0' && g_ascii_isdigit(q[1]))
            {
                q++;
            }

            for (ps = p; g_ascii_isdigit(*p); p++)
            { }

            for (qs = q; g_ascii_isdigit(*q); q++)
            { }

            plen = p - ps;
            qlen = q - qs;

            if (plen != qlen)
            {
                return plen < qlen ? -1 : 1;
            }

            for (; ps < p; ps++, qs++)
            {
                if (*ps != *qs)
                {
                    return *ps < *qs ? -1 : 1;
                }
            }
        }
        else
        {
            gint ca = g_ascii_tolower(*p), cb = g_ascii_tolower(*q);

            if (ca != cb)
            {
                return ca < cb ? -1 : 1;
            }

            p++;
            q++;
        }
    }

    if (*p || *q)
    {
        return *p ? 1 : -1;
    }

    return strcmp(a, b);
}

/*
 * An input plugin may "hijack" a directory (the CD audio plugin does
 * this for its CDDA directory).  If so, add the entries it provides.
 */
static gboolean filebrowser_add_scanned_dir(const gchar* dir)
{
    GList* list, * node;

    if ((list = input_scan_dir((gchar*) dir)) == NULL)
    {
        return FALSE;
    }

    for (node = list; node; node = node->next)
    {
        gchar* tmp = g_build_filename(dir, node->data, NULL);
        playlist_add(tmp);
        g_free(tmp);
        g_free(node->data);
    }

    g_list_free(list);
    return TRUE;
}

static void filebrowser_add_path(const gchar* path)
{
    if (g_file_test(path, G_FILE_TEST_IS_DIR))
    {
        if (!filebrowser_add_scanned_dir(path))
        {
            playlist_add_dir((gchar*) path);
        }
    }
    else
    {
        playlist_add((gchar*) path);
    }
}

static void filebrowser_add_files(GtkFileChooser* chooser)
{
    GSList* list, * node;

    filebrowser_remember_path(chooser);

    list = gtk_file_chooser_get_filenames(chooser);

    if (list)
    {
        list = g_slist_sort(list, (GCompareFunc) util_strnatcasecmp);

        for (node = list; node; node = node->next)
        {
            filebrowser_add_path(node->data);
            g_free(node->data);
        }

        g_slist_free(list);
    }
    else
    {
        gchar* folder = gtk_file_chooser_get_current_folder(chooser);

        if (folder)
        {
            filebrowser_add_scanned_dir(folder);
        }

        g_free(folder);
    }

    playlistwin_update_list();
}

static void filebrowser_add_all_files(GtkFileChooser* chooser)
{
    gchar*       folder;
    GDir*        dir;
    const gchar* name;
    GList*       files = NULL, * node;

    filebrowser_remember_path(chooser);

    if ((folder = gtk_file_chooser_get_current_folder(chooser)) == NULL)
    {
        return;
    }

    if (!filebrowser_add_scanned_dir(folder) &&
        (dir = g_dir_open(folder, 0, NULL)) != NULL)
    {
        while ((name = g_dir_read_name(dir)) != NULL)
        {
            gchar* path = g_build_filename(folder, name, NULL);

            if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
            {
                files = g_list_prepend(files, path);
            }
            else
            {
                g_free(path);
            }
        }

        g_dir_close(dir);
        files = g_list_sort(files, (GCompareFunc) util_strnatcasecmp);

        for (node = files; node; node = node->next)
        {
            playlist_add(node->data);
            g_free(node->data);
        }

        g_list_free(files);
    }

    g_free(folder);
    playlistwin_update_list();
}

static void filebrowser_response(GtkDialog* dialog, gint response, gpointer data)
{
    GtkFileChooser* chooser     = GTK_FILE_CHOOSER(dialog);
    gboolean        play_button = GPOINTER_TO_INT(data);

    switch (response)
    {
    case GTK_RESPONSE_ACCEPT:
        gtk_widget_hide(GTK_WIDGET(dialog));

        if (play_button)
        {
            playlist_clear();
        }

        filebrowser_add_files(chooser);
        gtk_widget_destroy(GTK_WIDGET(dialog));

        if (play_button)
        {
            playlist_play();
        }

        break;
    case FILEBROWSER_RESPONSE_ADD:
        gtk_widget_hide(GTK_WIDGET(dialog));
        filebrowser_add_files(chooser);
        gtk_widget_destroy(GTK_WIDGET(dialog));
        break;
    case FILEBROWSER_RESPONSE_ADD_SELECTED:
        filebrowser_add_files(chooser);
        gtk_file_chooser_unselect_all(chooser);
        break;
    case FILEBROWSER_RESPONSE_ADD_ALL:
        filebrowser_add_all_files(chooser);
        break;
    default:
        gtk_widget_destroy(GTK_WIDGET(dialog));
        break;
    }
}

GtkWidget* util_create_filebrowser(gboolean play_button)
{
    GtkWidget* filebrowser;
    char*      title;

    if (play_button)
    {
        title = _("Play files");
    }
    else
    {
        title = _("Load files");
    }

    filebrowser = gtk_file_chooser_dialog_new(title, NULL,
                                              GTK_FILE_CHOOSER_ACTION_OPEN,
                                              _("Add selected files"), FILEBROWSER_RESPONSE_ADD_SELECTED,
                                              _("Add all files in directory"), FILEBROWSER_RESPONSE_ADD_ALL,
                                              _("Close"), GTK_RESPONSE_CLOSE,
                                              NULL);

    if (play_button)
    {
        gtk_dialog_add_button(GTK_DIALOG(filebrowser), _("Add"), FILEBROWSER_RESPONSE_ADD);
        gtk_dialog_add_button(GTK_DIALOG(filebrowser), _("Play"), GTK_RESPONSE_ACCEPT);
    }
    else
    {
        gtk_dialog_add_button(GTK_DIALOG(filebrowser), _("Add"), GTK_RESPONSE_ACCEPT);
    }

    gtk_dialog_set_default_response(GTK_DIALOG(filebrowser), GTK_RESPONSE_ACCEPT);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(filebrowser), TRUE);
    gtk_file_chooser_set_local_only(GTK_FILE_CHOOSER(filebrowser), TRUE);

    if (cfg.filesel_path)
    {
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(filebrowser), cfg.filesel_path);
    }

    g_signal_connect(filebrowser, "response", G_CALLBACK(filebrowser_response),
                     GINT_TO_POINTER(play_button));

    gtk_widget_show(filebrowser);
    return filebrowser;
}

/*
 * Simple single file chooser used for loading and saving playlists
 * and equalizer presets.  'callback' is called with the selected
 * filename when the user accepts the dialog; the dialog is destroyed
 * afterwards.
 */
struct util_file_chooser_data
{
    void     (*callback) (const gchar* filename, gpointer data);
    gpointer data;
};

static void util_file_chooser_response(GtkDialog* dialog, gint response, gpointer data)
{
    struct util_file_chooser_data* d = data;

    if (response == GTK_RESPONSE_ACCEPT)
    {
        gchar* filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));

        if (filename)
        {
            gtk_widget_hide(GTK_WIDGET(dialog));
            d->callback(filename, d->data);
            g_free(filename);
        }
    }

    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static void free_user_data(gpointer user_data, GClosure* closure)
{
    (void) closure;
    g_free(user_data);
}

GtkWidget* util_create_file_chooser(const gchar* title, gboolean save,
                                    const gchar* filename,
                                    void(*callback) (const gchar* filename, gpointer data),
                                    gpointer data)
{
    GtkWidget*                     dialog;
    struct util_file_chooser_data* d;

    dialog = gtk_file_chooser_dialog_new(title, NULL,
                                         save ? GTK_FILE_CHOOSER_ACTION_SAVE : GTK_FILE_CHOOSER_ACTION_OPEN,
                                         _("Cancel"), GTK_RESPONSE_CANCEL,
                                         save ? _("Save") : _("Ok"), GTK_RESPONSE_ACCEPT,
                                         NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_file_chooser_set_local_only(GTK_FILE_CHOOSER(dialog), TRUE);

    if (save)
    {
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dialog), FALSE);
    }

    if (filename && *filename)
    {
        if (g_file_test(filename, G_FILE_TEST_IS_DIR))
        {
            gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), filename);
        }
        else if (save && !g_file_test(filename, G_FILE_TEST_EXISTS))
        {
            gchar* dir  = g_path_get_dirname(filename);
            gchar* base = g_path_get_basename(filename);

            gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), dir);
            gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), base);
            g_free(dir);
            g_free(base);
        }
        else
        {
            gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(dialog), filename);
        }
    }

    d           = g_new0(struct util_file_chooser_data, 1);
    d->callback = callback;
    d->data     = data;
    g_signal_connect_data(dialog, "response", G_CALLBACK(util_file_chooser_response),
                          d, free_user_data, 0);
    return dialog;
}

/*
 * Convert a font name to a Pango font description.  Old
 * configuration files contain X11 font names (XLFD), possibly a
 * comma separated fontset; those are converted as well as possible.
 */
PangoFontDescription* util_font_load(const gchar* name)
{
    PangoFontDescription* desc;

    if (!name || !*name)
    {
        return pango_font_description_from_string("Sans Bold 8");
    }

    if (name[0] == '-')
    {
        gchar* first, ** fields;
        gint   n;

        first  = g_strndup(name, strcspn(name, ","));
        fields = g_strsplit(first, "-", 15);
        g_free(first);
        n      = g_strv_length(fields);

        desc   = pango_font_description_new();

        if (n > 2 && *fields[2] && strcmp(fields[2], "*"))
        {
            pango_font_description_set_family(desc, fields[2]);
        }
        else
        {
            pango_font_description_set_family(desc, "Sans");
        }

        if (n > 3 && (!g_ascii_strcasecmp(fields[3], "bold") ||
                      !g_ascii_strcasecmp(fields[3], "demibold")))
        {
            pango_font_description_set_weight(desc, PANGO_WEIGHT_BOLD);
        }

        if (n > 4 && (!g_ascii_strcasecmp(fields[4], "i") ||
                      !g_ascii_strcasecmp(fields[4], "o")))
        {
            pango_font_description_set_style(desc, PANGO_STYLE_ITALIC);
        }

        if (n > 7 && atoi(fields[7]) > 0)
        {
            pango_font_description_set_absolute_size(desc, atoi(fields[7]) * PANGO_SCALE);
        }
        else if (n > 8 && atoi(fields[8]) > 0)
        {
            pango_font_description_set_size(desc, atoi(fields[8]) * PANGO_SCALE / 10);
        }
        else
        {
            pango_font_description_set_absolute_size(desc, 10 * PANGO_SCALE);
        }

        g_strfreev(fields);
        return desc;
    }

    desc = pango_font_description_from_string(name);

    if (pango_font_description_get_size(desc) == 0)
    {
        pango_font_description_set_size(desc, 8 * PANGO_SCALE);
    }

    return desc;
}

void util_set_cursor(GtkWidget* window)
{
    static GdkCursor* cursor;

    if (!window)
    {
        if (cursor)
        {
            g_object_unref(cursor);
            cursor = NULL;
        }

        return;
    }

    if (!cursor)
    {
        cursor = gdk_cursor_new_for_display(gtk_widget_get_display(window), GDK_LEFT_PTR);
    }

    if (gtk_widget_get_window(window))
    {
        gdk_window_set_cursor(gtk_widget_get_window(window), cursor);
    }
}

/*
 * The keyboard shortcuts can be customized in ~/.xmms/menurc, which
 * contains lines of the form "app.action-name <accelerator>".
 */
void util_dump_menu_rc(void)
{
    char*    filename = g_strconcat(g_get_home_dir(), "/.xmms/menurc", NULL);
    gchar**  actions;
    GString* str;
    gint     i, j;

    str     = g_string_new("; XMMS keyboard shortcuts: <action> <accelerator> ...\n");
    /* Detailed names, e.g. "app.timer-mode(0)" for radio items */
    actions = gtk_application_list_action_descriptions(xmms_app);

    for (i = 0; actions[i]; i++)
    {
        gchar** accels = gtk_application_get_accels_for_action(xmms_app, actions[i]);

        if (accels && accels[0])
        {
            g_string_append(str, actions[i]);

            for (j = 0; accels[j]; j++)
            {
                g_string_append_printf(str, " %s", accels[j]);
            }

            g_string_append_c(str, '\n');
        }

        g_strfreev(accels);
    }

    g_strfreev(actions);
    g_file_set_contents(filename, str->str, str->len, NULL);
    g_string_free(str, TRUE);
    g_free(filename);
}

void util_read_menu_rc(void)
{
    char*     filename = g_strconcat(g_get_home_dir(), "/.xmms/menurc", NULL);
    gchar*    contents, ** lines, * name;
    GVariant* target;
    gint      i;

    if (g_file_get_contents(filename, &contents, NULL, NULL))
    {
        lines = g_strsplit(contents, "\n", -1);

        for (i = 0; lines[i]; i++)
        {
            gchar** fields;

            g_strstrip(lines[i]);

            /* Ignore comments and the GTK+ 1.2 menurc format */
            if (strncmp(lines[i], "app.", 4))
            {
                continue;
            }

            fields = g_strsplit_set(lines[i], " \t", -1);
            name   = NULL;
            target = NULL;

            if (fields[0] && g_action_parse_detailed_name(fields[0] + 4, &name, &target, NULL) &&
                g_action_group_has_action(G_ACTION_GROUP(xmms_app), name))
            {
                GPtrArray* accels = g_ptr_array_new();
                gint       j;

                for (j = 1; fields[j]; j++)
                {
                    if (*fields[j])
                    {
                        g_ptr_array_add(accels, fields[j]);
                    }
                }

                g_ptr_array_add(accels, NULL);
                gtk_application_set_accels_for_action(xmms_app, fields[0],
                                                      (const gchar* const*) accels->pdata);
                g_ptr_array_free(accels, TRUE);
            }

            g_free(name);

            if (target)
            {
                g_variant_unref(target);
            }

            g_strfreev(fields);
        }

        g_strfreev(lines);
        g_free(contents);
    }

    g_free(filename);
}

#if defined(USE_DMALLOC)

/*
 * We sometimes need a function pointer for g_free().  If dmalloc is
 * used we must create such a function in place of the g_free function
 * which is expanded as a macro.
 */
void g_free_func(gpointer mem)
{
    g_free(mem);
}

/*
 * When allocating via, say, g_strdup the wrapper macro must free the
 * previously allocated string through the original g_free function.
 */
void g_free_orig(gpointer mem)
{
#undef g_free
    void g_free(gpointer);
    g_free(mem);
}

#endif
