/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2001  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
 *  Copyright (C) 1999-2991  Haavard Kvaalen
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
#ifndef UTIL_H
#define UTIL_H

#include "i18n.h"

gchar*                find_file_recursively(const char* dirname, const char* file);
void                  del_directory(const char* dirname);
gint                  util_strnatcasecmp(const gchar* a, const gchar* b);
char*                 read_ini_string(const char* filename, const char* section, const char* key);
char*                 read_ini_string_no_comment(const char* filename, const char* section, const char* key);
GArray*               read_ini_array(const gchar* filename, const gchar* section, const gchar* key);
GArray*               string_to_garray(const gchar* str);
void                  glist_movedown(GList* list);
void                  glist_moveup(GList* list);
void                  util_menu_popup(GMenuModel* model, guint x, guint y, guint mouse_button, guint32 time);
void                  util_menu_append(GMenu* menu, const gchar* label, const gchar* action, const gchar* target);
GMenu*                util_menu_new_section(GMenu* menu);
GMenu*                util_menu_new_submenu(GMenu* menu, const gchar* label);
void                  util_set_accel(const gchar* action, const gchar* accel);
GSimpleAction*        util_action_lookup(const gchar* name);
gboolean              util_action_get_active(const gchar* name);
void                  util_action_set_active(const gchar* name, gboolean active);
void                  util_action_set_state(const gchar* name, GVariant* state);
void                  util_action_set_enabled(const gchar* name, gboolean enabled);
GtkWidget*            util_create_add_url_window(gchar* caption, GCallback ok_func, GCallback enqueue_func);
GtkWidget*            util_create_filebrowser(gboolean play_button);
GtkWidget*            util_create_file_chooser(const gchar* title, gboolean save, const gchar* filename,
                                               void(*callback) (const gchar* filename, gpointer data), gpointer data);
PangoFontDescription* util_font_load(const gchar* name);
void                  util_set_cursor(GtkWidget* window);
void                  util_dump_menu_rc(void);
void                  util_read_menu_rc(void);

#endif
