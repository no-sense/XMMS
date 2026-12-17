/*
 *  cddb.c  Copyright 1999-2003 Haavard Kvaalen <havardk@xmms.org>
 *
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

#include "cddb.h"
#include "http.h"
#include "cdaudio.h"
#include "cdinfo.h"
#include <libxmms/util.h>
#include <gtk/gtk.h>
#include <stdarg.h>
#include <dirent.h>
#include <pthread.h>
#include "xmms/i18n.h"

static guint32         cached_id      = 0;
static GtkWidget*      debug_window, * debug_clist;
static GList*          debug_messages = NULL;
static GList*          temp_messages  = NULL;
static pthread_mutex_t list_mutex     = PTHREAD_MUTEX_INITIALIZER;
static guint           cddb_timeout_id;

void configure_set_cddb_server(gchar* server);

static void cddb_log(gchar* str, ...)
{
    static GList* end_ptr     = NULL;
    static gint   message_num = 0;
    va_list       args;
    char*         text;

    va_start(args, str);
    text = g_strdup_vprintf(str, args);
    va_end(args);

    pthread_mutex_lock(&list_mutex);

    message_num++;
    debug_messages = g_list_prepend(debug_messages, text);

    if (!end_ptr)
    {
        end_ptr = debug_messages;
    }

    if (message_num > CDDB_LOG_MAX)
    {
        GList* temp;

        temp       = g_list_previous(end_ptr);
        temp->next = NULL;
        g_free(end_ptr->data);
        g_list_free_1(end_ptr);
        end_ptr = temp;
        message_num--;
    }

    if (debug_window)
    {
        temp_messages = g_list_append(temp_messages, g_strdup(text));
    }

    pthread_mutex_unlock(&list_mutex);
}

static gint cddb_sum(gint in)
{
    gint retval = 0;

    while (in > 0)
    {
        retval += in % 10;
        in     /= 10;
    }

    return retval;
}

guint32 cdda_cddb_compute_discid(cdda_disc_toc_t* info)
{
    gint  i;
    guint high = 0, low;

    for (i = info->first_track; i <= info->last_track; i++)
    {
        high += cddb_sum(info->track[i].minute * 60 + info->track[i].second);
    }

    low = (info->leadout.minute * 60 + info->leadout.second) -
          (info->track[info->first_track].minute * 60 +
           info->track[info->first_track].second);

    return ((high % 0xff) << 24 | low << 8 | (info->last_track - info->first_track + 1));
}

static char* cddb_generate_offset_string(cdda_disc_toc_t* info)
{
    GString* buffer;
    int      i;

    /*
     * Don't sprintf() the buffer into itself: that is undefined and
     * current C libraries leave only the last offset in it.
     */
    buffer = g_string_new(NULL);
    g_string_printf(buffer, "%d", LBA(info->track[info->first_track]));

    for (i = info->first_track + 1; i <= info->last_track; i++)
    {
        g_string_append_printf(buffer, "+%d", LBA(info->track[i]));
    }

    return g_string_free(buffer, FALSE);
}

static gchar* cddb_generate_hello_string(void)
{
    static char* buffer;

    if (buffer == NULL)
    {
        char* env, * client = NULL, * version = NULL, ** strs = NULL;

        env = getenv("XMMS_CDDB_CLIENT_NAME");

        if (env)
        {
            strs = g_strsplit(env, " ", 2);

            if (strs && strs[0] && strs[1])
            {
                client  = strs[0];
                version = strs[1];
            }
        }

        if (!client || !version)
        {
            client  = PACKAGE;
            version = VERSION;
        }

        buffer = g_strdup_printf("&hello=nobody+localhost+%s+%s",
                                 client, version);

        if (strs)
        {
            g_strfreev(strs);
        }
    }

    return buffer;
}

static gint cddb_http_open_connection(gchar* server, gint port)
{
    (void) port;
    gint   sock;
    gchar* status;

    if ((sock = http_open_connection(server, 80)) == 0)
    {
        status = "Failed";
    }
    else
    {
        status = "Ok";
    }

    cddb_log("Connecting to CDDB-server %s: %s", server, status);
    return sock;
}

static gboolean cddb_query(gchar* server, cdda_disc_toc_t* info, cddb_disc_header_t* cddb_info)
{
    /*
     * Query the cddb-server for the cd.
     * Returns the *real* diskid and category.
     */

    gint    sock;
    gchar*  offsets, * getstr;
    gchar   buffer[256];
    gchar** response;
    gint    i;

    if ((sock = cddb_http_open_connection(server, 80)) == 0)
    {
        return FALSE;
    }

    offsets = cddb_generate_offset_string(info);

    cddb_log("Sending query-command. Disc ID: %08x", cdda_cddb_compute_discid(info));

    getstr = g_strdup_printf(
        "GET /~cddb/cddb.cgi?cmd=cddb+query+%08x+%d+%s+%d%s&proto=%d HTTP/1.0\r\n\r\n",
        cdda_cddb_compute_discid(info), info->last_track - info->first_track + 1,
        offsets, (info->leadout.minute * 60 + info->leadout.second),
        cddb_generate_hello_string(), cdda_cfg.cddb_protocol_level);

    g_free(offsets);
    xmms_write_all(sock, getstr, strlen(getstr));
    g_free(getstr);

    if (http_read_first_line(sock, buffer, 256) < 0)
    {
        http_close_connection(sock);
        return FALSE;
    }

    http_close_connection(sock);
    response = g_strsplit(buffer, " ", 4);

    cddb_log("Query response: %s", buffer);

    if (response == NULL || response[0] == NULL)
    {
        g_strfreev(response);
        return FALSE;
    }

    switch (strtol(response[0], NULL, 10))
    {
    case 200:

        /* One exact match */
        for (i = 0; i < 4; i++)
        {
            if (response[i] == NULL)
            {
                g_strfreev(response);
                return FALSE;
            }
        }

        cddb_info->category = g_strdup(response[1]);
        cddb_info->discid   = strtoul(response[2], NULL, 16);
        break;
    default:             /* FIXME: Handle other 2xx */
        g_strfreev(response);
        return FALSE;
    }

    g_strfreev(response);
    return TRUE;
}

static gint cddb_check_protocol_level(gchar* server)
{
    int   level = 0, sock, n;
    char* str, buffer[256];

    if ((sock = cddb_http_open_connection(server, 80)) == 0)
    {
        return 0;
    }

    str = g_strdup_printf(
        "GET /~cddb/cddb.cgi?cmd=stat%s&proto=1 HTTP/1.0\r\n\r\n",
        cddb_generate_hello_string());

    xmms_write_all(sock, str, strlen(str));
    g_free(str);

    if ((n = http_read_first_line(sock, buffer, 256)) < 0 ||
        atoi(buffer) != 210)
    {
        if (n > 0)
        {
            cddb_log("Getting cddb protocol level failed: %s",
                     buffer);
        }
        else
        {
            cddb_log("Getting cddb protocol level failed.");
        }

        http_close_connection(sock);
        return 0;
    }

    while (xmms_read_line(sock, buffer, 256, NULL) >= 0)
    {
        g_strstrip(buffer);

        if (!strncmp(buffer, "max proto:", 10))
        {
            level = atoi(buffer + 10);
        }

        if (!strcmp(buffer, "."))
        {
            break;
        }
    }

    http_close_connection(sock);
    cddb_log("Getting cddb protocol level. Got level %d", level);
    return (MIN(level, CDDB_MAX_PROTOCOL_LEVEL));
}

#define BUF2SIZE (80 * 3)

static gboolean cddb_read(gchar* server, cddb_disc_header_t* cddb_info, cdinfo_t* cdinfo)
{
    gint   sock;
    gchar* readstr;
    gchar  buffer[256], buffer2[BUF2SIZE];
    gchar* realstr, * temp;
    gint   len, command, bufs;
    gint   num, oldnum;

    if ((sock = cddb_http_open_connection(server, 80)) == 0)
    {
        return FALSE;
    }

    cddb_log("Sending read-command. Disc ID: %08x. Category: %s",
             cddb_info->discid, cddb_info->category);

    readstr = g_strdup_printf(
        "GET /~cddb/cddb.cgi?cmd=cddb+read+%s+%08x%s&proto=%d HTTP/1.0\r\n\r\n",
        cddb_info->category, cddb_info->discid, cddb_generate_hello_string(),
        cdda_cfg.cddb_protocol_level);

    xmms_write_all(sock, readstr, strlen(readstr));
    g_free(readstr);

    if (http_read_first_line(sock, buffer, 256) < 0)
    {
        http_close_connection(sock);
        return FALSE;
    }

    cddb_log("Read response: %s", buffer);

    // check if the entry was found (210)
    if (strncmp(buffer, "210", 3) != 0)
    {
        // if entry is not found, 401 is returned
        // all other codes are invalid
        if (strncmp(buffer, "401", 3) != 0)
        {
            g_log(NULL, G_LOG_LEVEL_WARNING, "%s: invalid response: %s", PACKAGE, buffer);
        }

        http_close_connection(sock);
        return FALSE;
    }

    command = 1;
    bufs    = 0;
    oldnum  = -1;

    do
    {
        /* fprintf(stderr,"%s\n",buffer); */
        realstr = strchr(buffer, '=');

        if (buffer[0] == '#' || !realstr)
        {
            continue;
        }

        /* Protocol fields we don't use */
        if (strncmp(buffer, "DYEAR=", 6) == 0 ||
            strncmp(buffer, "DGENRE=", 7) == 0 ||
            strncmp(buffer, "EXTD", 4) == 0 ||
            strncmp(buffer, "EXTT", 4) == 0 ||
            strncmp(buffer, "PLAYORDER", 9) == 0)
        {
            continue;
        }

        realstr++;
        len = strlen(realstr);

        if (command == 1)
        {
            if (strncmp(buffer, "DISCID", 6) != 0)
            {
                command++;
            }
        }

        if (command == 2)
        {
            if (strncmp(buffer, "DTITLE", 6) == 0)
            {
                g_strlcpy(buffer2 + bufs, realstr, BUF2SIZE - bufs);
                bufs = MIN(bufs + len, BUF2SIZE - 1);
            }
            else
            {
                if (bufs > 0)
                {
                    if ((temp = strstr(buffer2, " / ")) != NULL)
                    {
                        cdda_cdinfo_cd_set(cdinfo, g_strdup(temp + 3), g_strndup(buffer2, temp - buffer2));
                    }
                    else
                    {
                        cdda_cdinfo_cd_set(cdinfo, g_strdup(buffer2), g_strdup(buffer2));
                    }

                    bufs = 0;
                }

                command++;
            }
        }

        if (command == 3)
        {
            if (strncmp(buffer, "TTITLE", 6) == 0)
            {
                num = atoi(buffer + 6);

                if (oldnum < 0 || num == oldnum)
                {
                    g_strlcpy(buffer2 + bufs, realstr, BUF2SIZE - bufs);
                    bufs = MIN(bufs + len, BUF2SIZE - 1);
                }
                else
                {
                    cdda_cdinfo_track_set(cdinfo, oldnum + 1, NULL, g_strdup(buffer2));
                    g_strlcpy(buffer2, realstr, BUF2SIZE);
                    bufs = MIN(len, BUF2SIZE - 1);
                }

                oldnum = num;
            }
            else
            {
                if (oldnum >= 0)
                {
                    cdda_cdinfo_track_set(cdinfo, oldnum + 1, NULL, g_strdup(buffer2));
                }

                bufs   = 0;
                oldnum = -1;
                command++;
            }
        }

        if (command > 3)
        {
            g_log(NULL, G_LOG_LEVEL_WARNING, "%s: illegal cddb-data: %s", PACKAGE, buffer);
        }
    } while (xmms_read_line(sock, buffer, 256, NULL) >= 0);

    if (oldnum >= 0)
    {
        cdda_cdinfo_track_set(cdinfo, oldnum + 1, NULL, g_strdup(buffer2));
    }

    http_close_connection(sock);
    return TRUE;
}

static gint cddb_get_protocol_level(void)
{
    if (cdda_cfg.cddb_protocol_level < 1)
    {
        cdda_cfg.cddb_protocol_level =
            cddb_check_protocol_level(cdda_cfg.cddb_server);
    }

    return cdda_cfg.cddb_protocol_level;
}

int search_for_discid(char* abs_filename, char** cddb_file, guint32 disc_id)
{
    struct dirent* tmpdir;
    DIR*           dir;
    char           tmp_id[10];

    if ((dir = opendir(abs_filename)) == NULL)
    {
        return(0);
    }

    memset(tmp_id, 0, 10);

    sprintf(tmp_id, "%08x", disc_id);

    while ((tmpdir = readdir(dir)) != NULL)
    {
        if (!strncmp(tmp_id, tmpdir->d_name, 8))
        {
            if ((cddb_file[0] = (char*) g_malloc(strlen(abs_filename) + strlen(tmpdir->d_name) + 1)) == NULL)
            {
                return(0);
            }

            strcpy(cddb_file[0], abs_filename);

            if (cddb_file[0][strlen(cddb_file[0]) - 1] != '/')
            {
                strcat(cddb_file[0], "/");
            }

            strcat(cddb_file[0], tmpdir->d_name);

            closedir(dir);
            return(1);
        }
    }

    closedir(dir);

    return(0);
}

int scan_cddb_dir(char* server, char** cddb_file, guint32 disc_id)
{
    struct dirent* tmp;
    DIR*           dir;
    char           abs_filename[FILENAME_MAX];
    struct stat    st;

    if ((dir = opendir(&server[7])) == NULL)
    {
        return 0;
    }

    while (((tmp = readdir(dir)) != NULL))
    {
        strcpy(abs_filename, &server[7]);

        if (abs_filename[strlen(abs_filename) - 1] != '/')
        {
            strcat(abs_filename, "/");
        }

        strcat(abs_filename, tmp->d_name);

        if ((tmp->d_name[0] != '.') && (stat(abs_filename,
                                             &st) != -1) && (S_ISDIR(st.st_mode)) && (search_for_discid(abs_filename,
                                                                                                        cddb_file,
                                                                                                        disc_id)))
        {
            break;
        }
    }

    closedir(dir);
    return(cddb_file[0] != NULL);
}

int cddb_read_file(char* file, cddb_disc_header_t* cddb_info, cdinfo_t* cdinfo)
{
    (void) cddb_info;
    FILE*  fd;
    gchar  buffer[256], buffer2[BUF2SIZE];
    gchar* realstr, * temp;
    gint   len, command, bufs;
    gint   num, oldnum;

    if ((fd = fopen(file, "r")) == NULL)
    {
        return 0;
    }

    command = 1;
    bufs    = 0;
    oldnum  = -1;

    while (fgets(buffer, 256, fd) != NULL)
    {
        realstr = strchr(buffer, '=');

        if (buffer[0] == '#' || !realstr)
        {
            continue;
        }

        /* Protocol fields we don't use */
        if (strncmp(buffer, "DYEAR=", 6) == 0 ||
            strncmp(buffer, "DGENRE=", 7) == 0 ||
            strncmp(buffer, "EXTD", 4) == 0 ||
            strncmp(buffer, "EXTT", 4) == 0 ||
            strncmp(buffer, "PLAYORDER", 9) == 0)
        {
            continue;
        }

        realstr++;
        len = strlen(realstr);

        if (realstr[len - 1] == '\n')
        {
            realstr[--len] = '\0';      /* remove newline */
        }

        if (command == 1)
        {
            if (strncmp(buffer, "DISCID", 6) != 0)
            {
                command++;
            }
        }

        if (command == 2)
        {
            if (strncmp(buffer, "DTITLE", 6) == 0)
            {
                g_strlcpy(buffer2 + bufs, realstr, BUF2SIZE - bufs);
                bufs = MIN(bufs + len, BUF2SIZE - 1);
            }
            else
            {
                if (bufs > 0)
                {
                    if ((temp = strstr(buffer2, " / ")) != NULL)
                    {
                        cdda_cdinfo_cd_set(cdinfo, g_strdup(temp + 3), g_strndup(buffer2, temp - buffer2));
                    }
                    else
                    {
                        cdda_cdinfo_cd_set(cdinfo, g_strdup(buffer2), g_strdup(buffer2));
                    }

                    bufs = 0;
                }

                command++;
            }
        }

        if (command == 3)
        {
            if (strncmp(buffer, "TTITLE", 6) == 0)
            {
                num = atoi(buffer + 6);

                if (oldnum < 0 || num == oldnum)
                {
                    g_strlcpy(buffer2 + bufs, realstr, BUF2SIZE - bufs);
                    bufs = MIN(bufs + len, BUF2SIZE - 1);
                }
                else
                {
                    cdda_cdinfo_track_set(cdinfo, oldnum + 1, NULL, g_strdup(buffer2));
                    g_strlcpy(buffer2, realstr, BUF2SIZE);
                    bufs = MIN(len, BUF2SIZE - 1);
                }

                oldnum = num;
            }
            else
            {
                if (oldnum >= 0)
                {
                    cdda_cdinfo_track_set(cdinfo, oldnum + 1, NULL, g_strdup(buffer2));
                }

                bufs   = 0;
                oldnum = -1;
                command++;
            }
        }

        if (command > 3)
        {
            g_log(NULL, G_LOG_LEVEL_WARNING, "%s: illegal cddb-data: %s", PACKAGE, buffer);
        }
    }

    if (oldnum >= 0)
    {
        cdda_cdinfo_track_set(cdinfo, oldnum + 1, NULL, g_strdup(buffer2));
    }

    fclose(fd);
    return(1);
}

void cdda_cddb_get_info(cdda_disc_toc_t* toc, cdinfo_t* cdinfo)
{
    guint32            disc_id;
    cddb_disc_header_t cddb_disc_info;
    char*              cddb_file[1];
    disc_id      = cdda_cddb_compute_discid(toc);
    cddb_file[0] = NULL;

    if ((cached_id != disc_id) && (strncmp(cdda_cfg.cddb_server, "file://", 7) != 0))
    {
        if (cddb_get_protocol_level() == 0)
        {
            return;
        }

        cached_id = disc_id;

        if (!cddb_query(cdda_cfg.cddb_server, toc, &cddb_disc_info))
        {
            return;
        }

        if (!cddb_read(cdda_cfg.cddb_server, &cddb_disc_info, cdinfo))
        {
            return;
        }

        cdinfo->is_valid = TRUE;
    }
    else if ((cached_id != disc_id) && (strncmp(cdda_cfg.cddb_server, "file://", 7) == 0))
    {
        cached_id = disc_id;

        if (!scan_cddb_dir(cdda_cfg.cddb_server, cddb_file, disc_id))
        {
            return;
        }

        if (!cddb_read_file(cddb_file[0], &cddb_disc_info, cdinfo))
        {
            g_free(cddb_file[0]);
            return;
        }

        cdinfo->is_valid = TRUE;
        g_free(cddb_file[0]);
    }
}

void cdda_cddb_set_server(const gchar* new_server)
{
    if (strcmp(cdda_cfg.cddb_server, new_server))
    {
        g_free(cdda_cfg.cddb_server);
        cdda_cfg.cddb_server         = g_strdup(new_server);
        cdda_cfg.cddb_protocol_level = 0;
        cached_id                    = 0;
    }
}

static GtkWidget* cddb_list_new(gint columns, char** titles)
{
    GtkListStore* store;
    GtkWidget*    view;
    GType         types[4];
    int           i;

    for (i = 0; i < columns; i++)
    {
        types[i] = G_TYPE_STRING;
    }

    store = gtk_list_store_newv(columns, types);
    view  = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
    g_object_unref(store);

    for (i = 0; i < columns; i++)
    {
        gtk_tree_view_append_column(GTK_TREE_VIEW(view),
                                    gtk_tree_view_column_new_with_attributes(
                                        titles ? titles[i] : NULL,
                                        gtk_cell_renderer_text_new(), "text", i, NULL));
    }

    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(view), titles != NULL);
    return view;
}

static void cddb_list_scroll_to_end(GtkWidget* view, gfloat align)
{
    GtkTreeModel* model = gtk_tree_view_get_model(GTK_TREE_VIEW(view));
    gint          rows  = gtk_tree_model_iter_n_children(model, NULL);
    GtkTreePath*  path;

    if (rows <= 0)
    {
        return;
    }

    path = gtk_tree_path_new_from_indices(rows - 1, -1);
    gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(view), path, NULL, TRUE, align, 0);
    gtk_tree_path_free(path);
}

static gboolean cddb_update_log_window(gpointer data)
{
    (void) data;

    if (!debug_window)
    {
        cddb_timeout_id = 0;
        return FALSE;
    }

    pthread_mutex_lock(&list_mutex);

    if (temp_messages != NULL)
    {
        GList*        temp;
        GtkListStore* store;
        GtkTreeIter   iter;
        GDK_THREADS_ENTER();
        store = GTK_LIST_STORE(gtk_tree_view_get_model(GTK_TREE_VIEW(debug_clist)));

        for (temp = temp_messages; temp; temp = temp->next)
        {
            char* text = temp->data;
            gtk_list_store_append(store, &iter);
            gtk_list_store_set(store, &iter, 0, text, -1);
            g_free(text);
        }

        gtk_tree_view_columns_autosize(GTK_TREE_VIEW(debug_clist));
        cddb_list_scroll_to_end(debug_clist, 0.5);
        GDK_THREADS_LEAVE();
        g_list_free(temp_messages);
        temp_messages = NULL;
    }

    pthread_mutex_unlock(&list_mutex);
    return TRUE;
}

void cdda_cddb_show_network_window(GtkWidget* w, gpointer data)
{
    (void)        w;
    (void)        data;
    GtkWidget*    vbox, * bbox, * close, * scroll_win;
    GList*        temp;
    GtkListStore* store;
    GtkTreeIter   iter;

    if (debug_window)
    {
        return;
    }

    debug_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    g_signal_connect(G_OBJECT(debug_window), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), &debug_window);
    gtk_window_set_title(GTK_WINDOW(debug_window), "CDDB networkdebug");
    gtk_window_set_resizable(GTK_WINDOW(debug_window), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(debug_window), 400, 150);
    gtk_container_set_border_width(GTK_CONTAINER(debug_window), 10);

    vbox = gtk_vbox_new(FALSE, 10);
    gtk_container_add(GTK_CONTAINER(debug_window), vbox);

    scroll_win = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll_win),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_ALWAYS);
    debug_clist = cddb_list_new(1, NULL);
    store       = GTK_LIST_STORE(gtk_tree_view_get_model(GTK_TREE_VIEW(debug_clist)));
    gtk_container_add(GTK_CONTAINER(scroll_win), debug_clist);
    gtk_box_pack_start(GTK_BOX(vbox), scroll_win, TRUE, TRUE, 0);

    pthread_mutex_lock(&list_mutex);
    g_list_free_full(temp_messages, g_free);
    temp_messages = NULL;
    temp          = debug_messages;

    while (temp)
    {
        gtk_list_store_prepend(store, &iter);
        gtk_list_store_set(store, &iter, 0, (gchar*)temp->data, -1);
        temp = g_list_next(temp);
    }

    pthread_mutex_unlock(&list_mutex);

    bbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_SPREAD);
    gtk_box_set_spacing(GTK_BOX(bbox), 5);
    gtk_box_pack_start(GTK_BOX(vbox), bbox, FALSE, FALSE, 0);

    close = gtk_button_new_with_label(_("Close"));
    g_signal_connect_swapped(G_OBJECT(close), "clicked",
                             G_CALLBACK(gtk_widget_destroy), G_OBJECT(debug_window));
    gtk_widget_set_can_default(close, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), close, TRUE, TRUE, 0);
    gtk_widget_grab_default(close);

    gtk_tree_view_columns_autosize(GTK_TREE_VIEW(debug_clist));
    gtk_tree_selection_set_mode(gtk_tree_view_get_selection(GTK_TREE_VIEW(debug_clist)), GTK_SELECTION_NONE);
    cddb_list_scroll_to_end(debug_clist, 0);

    cddb_timeout_id = g_timeout_add(500, cddb_update_log_window, NULL);
    gtk_widget_show_all(debug_window);
}

void cddb_quit(void)
{
    if (cddb_timeout_id)
    {
        g_source_remove(cddb_timeout_id);
    }

    cddb_timeout_id = 0;
}
