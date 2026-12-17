/*  XMMS - Cross-platform multimedia player
 *  Copyright (C) 1998-2002  Peter Alm, Mikael Alm, Olle Hallnas,
 *                           Thomas Nilsson and 4Front Technologies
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
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/Xlib.h>
#include <X11/Xatom.h>

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "xmms/i18n.h"

#include "libxmms/xmmsctrl.h"
#include "xmms-dock-master.xpm"

#include "getopt.h"

typedef struct
{
    int      x, y, width, height, pressed_x, pressed_y, normal_x, normal_y;
    gboolean focus, pressed;
    void(*callback) (void);
}
Button;

void action_play(void);
void action_pause(void);
void action_eject(void);
void action_prev(void);
void action_next(void);
void action_stop(void);

Button buttons[] =
{
    {21, 28, 9, 11, 20, 64, 0,  64, FALSE, FALSE, action_play },     /* PLAY */
    {33, 28, 9, 11, 30, 64, 10, 64, FALSE, FALSE, action_pause},     /* PAUSE */
    {45, 28, 9, 11, 20, 75, 0,  75, FALSE, FALSE, action_eject},     /* EJECT */
    {21, 42, 9, 11, 20, 86, 0,  86, FALSE, FALSE, action_prev },     /* PREV */
    {33, 42, 9, 11, 30, 86, 10, 86, FALSE, FALSE, action_next },     /* NEXT */
    {45, 42, 9, 11, 30, 75, 10, 75, FALSE, FALSE, action_stop },     /* STOP */
};

#define NUM_BUTTONS 6

GList* button_list;

#define VOLSLIDER_X           11
#define VOLSLIDER_Y           12
#define VOLSLIDER_WIDTH       6
#define VOLSLIDER_HEIGHT      40

#define SEEKSLIDER_X          21
#define SEEKSLIDER_Y          16
#define SEEKSLIDER_WIDTH      30
#define SEEKSLIDER_HEIGHT     7
#define SEEKSLIDER_KNOB_WIDTH 3
#define SEEKSLIDER_MAX        (SEEKSLIDER_WIDTH - SEEKSLIDER_KNOB_WIDTH)

gboolean volslider_dragging = FALSE;
int      volslider_pos      = 0;
gboolean seekslider_visible = FALSE, seekslider_dragging = FALSE;
int      seekslider_pos = -1, seekslider_drag_offset = 0;
int      timeout_tag = 0;

void init(int argc, char** argv);
void set_shape(cairo_region_t* region);

GtkWidget*       window, * icon_win;
GdkPixbuf*       pixmap;
cairo_surface_t* launch_pixmap;
cairo_region_t*  mask, * launch_mask;
Window           dock_xwin;
GdkWindow*       dock_win;

int              xmms_session = 0;
char*            xmms_cmd     = "xmms";
gboolean         xmms_running = FALSE;

gboolean         has_geometry = FALSE, single_click = FALSE, song_title = FALSE;
char*            icon_name = NULL;
int              win_x, win_y;

GtkTargetEntry   drop_types[] =
{
    {"text/plain", 0, 1}
};

void action_play(void)
{
    xmms_remote_play(xmms_session);
}

void action_pause(void)
{
    xmms_remote_pause(xmms_session);
}

void action_eject(void)
{
    xmms_remote_eject(xmms_session);
}

void action_prev(void)
{
    xmms_remote_playlist_prev(xmms_session);
}

void action_next(void)
{
    xmms_remote_playlist_next(xmms_session);
}

void action_stop(void)
{
    xmms_remote_stop(xmms_session);
}

gboolean inside_region(int mx, int my, int x, int y, int w, int h)
{
    if ((mx >= x && mx < x + w) && (my >= y && my < y + h))
    {
        return TRUE;
    }

    return FALSE;
}

/* Copy a w x h area at (sx, sy) of src to (dx, dy), like gdk_draw_pixmap() */
void draw_pixmap(cairo_t* cr, GdkPixbuf* src, int sx, int sy,
                 int dx, int dy, int w, int h)
{
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    gdk_cairo_set_source_pixbuf(cr, src, dx - sx, dy - sy);
    cairo_rectangle(cr, dx, dy, w, h);
    cairo_fill(cr);
    cairo_restore(cr);
}

/*
 * All drawing is done from the "draw" handler; the draw_*() functions
 * just schedule a redraw of both windows.
 */
void redraw_window(void)
{
    gtk_widget_queue_draw(window);
    gtk_widget_queue_draw(icon_win);
}

void real_draw_button(cairo_t* cr, Button* button)
{
    if (button->pressed)
    {
        draw_pixmap(cr, pixmap,
                    button->pressed_x, button->pressed_y,
                    button->x, button->y,
                    button->width, button->height);
    }
    else
    {
        draw_pixmap(cr, pixmap,
                    button->normal_x, button->normal_y,
                    button->x, button->y,
                    button->width, button->height);
    }
}

void draw_button(Button* button)
{
    (void) button;
    redraw_window();
}

void real_draw_buttons(cairo_t* cr, GList* list)
{
    for (; list; list = g_list_next(list))
    {
        real_draw_button(cr, list->data);
    }
}

void real_draw_volslider(cairo_t* cr)
{
    draw_pixmap(cr, pixmap, 48, 65, VOLSLIDER_X, VOLSLIDER_Y,
                VOLSLIDER_WIDTH, VOLSLIDER_HEIGHT);
    draw_pixmap(cr, pixmap, 42,
                65 + VOLSLIDER_HEIGHT - volslider_pos,
                VOLSLIDER_X,
                VOLSLIDER_Y + VOLSLIDER_HEIGHT - volslider_pos,
                VOLSLIDER_WIDTH, volslider_pos);
}

void draw_volslider(void)
{
    redraw_window();
}

void real_draw_seekslider(cairo_t* cr)
{
    int slider_x;

    if (seekslider_visible)
    {
        draw_pixmap(cr, pixmap, 2, 114, 19, 12, 35, 14);

        if (seekslider_pos < SEEKSLIDER_MAX / 3)
        {
            slider_x = 44;
        }
        else if (seekslider_pos < (SEEKSLIDER_MAX * 2) / 3)
        {
            slider_x = 47;
        }
        else
        {
            slider_x = 50;
        }

        draw_pixmap(cr, pixmap, slider_x, 112,
                    SEEKSLIDER_X + seekslider_pos, SEEKSLIDER_Y, 3,
                    SEEKSLIDER_HEIGHT);
    }
    else
    {
        draw_pixmap(cr, pixmap, 2, 100, 19, 12, 35, 14);
    }
}

void draw_seekslider(void)
{
    redraw_window();
}

gboolean draw_cb(GtkWidget* w, cairo_t* cr, gpointer data)
{
    (void) w;
    (void) data;
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_paint(cr);

    if (xmms_running)
    {
        draw_pixmap(cr, pixmap, 0, 0, 0, 0, 64, 64);
        real_draw_buttons(cr, button_list);
        real_draw_volslider(cr);
        real_draw_seekslider(cr);
    }
    else
    {
        cairo_set_source_surface(cr, launch_pixmap, 0, 0);
        cairo_paint(cr);
    }

    return FALSE;
}

void change_volume(int delta)
{
    volslider_pos += delta;

    if (volslider_pos < 0)
    {
        volslider_pos = 0;
    }

    if (volslider_pos > VOLSLIDER_HEIGHT)
    {
        volslider_pos = VOLSLIDER_HEIGHT;
    }

    xmms_remote_set_main_volume(xmms_session, (volslider_pos * 100) / VOLSLIDER_HEIGHT);
    draw_volslider();
}

/* GTK+ 3 reports the mouse wheel (buttons 4 and 5) as scroll events */
gboolean scroll_cb(GtkWidget* w, GdkEventScroll* event, gpointer data)
{
    (void) w;
    (void) data;

    if (!xmms_running)
    {
        return FALSE;
    }

    if (event->direction == GDK_SCROLL_UP)
    {
        change_volume(3);
    }
    else if (event->direction == GDK_SCROLL_DOWN)
    {
        change_volume(-3);
    }

    return TRUE;
}

gboolean button_press_cb(GtkWidget* w, GdkEventButton* event, gpointer data)
{
    (void) w;
    (void) data;
    GList*  node;
    Button* btn;
    int     pos;
    char*   cmd;

    if (xmms_running)
    {
        if (event->button == 2)
        {
            if (xmms_remote_is_pl_win(xmms_session))
            {
                xmms_remote_pl_win_toggle(xmms_session, 0);
            }
            else
            {
                xmms_remote_pl_win_toggle(xmms_session, 1);
            }
        }
        else if (event->button == 3)
        {
            if (xmms_remote_is_main_win(xmms_session))
            {
                xmms_remote_main_win_toggle(xmms_session, 0);
            }
            else
            {
                xmms_remote_main_win_toggle(xmms_session, 1);
            }
        }
        else if (event->button == 4 || event->button == 5)
        {
            if (event->button == 4)
            {
                change_volume(3);
            }
            else
            {
                change_volume(-3);
            }
        }
    }

    if (event->button != 1)
    {
        return FALSE;
    }

    if (xmms_running)
    {
        for (node = button_list; node; node = g_list_next(node))
        {
            btn = node->data;

            if (inside_region(event->x, event->y, btn->x, btn->y, btn->width, btn->height))
            {
                btn->focus   = TRUE;
                btn->pressed = TRUE;
                draw_button(btn);
            }
        }

        if (inside_region(event->x, event->y, VOLSLIDER_X, VOLSLIDER_Y, VOLSLIDER_WIDTH, VOLSLIDER_HEIGHT))
        {
            volslider_pos = VOLSLIDER_HEIGHT - (event->y - VOLSLIDER_Y);
            xmms_remote_set_main_volume(xmms_session, (volslider_pos * 100) / VOLSLIDER_HEIGHT);
            draw_volslider();
            volslider_dragging = TRUE;
        }

        if (inside_region(event->x, event->y, SEEKSLIDER_X, SEEKSLIDER_Y, SEEKSLIDER_WIDTH,
                          SEEKSLIDER_HEIGHT) && seekslider_visible)
        {
            pos = event->x - SEEKSLIDER_X;

            if (pos >= seekslider_pos &&
                pos < seekslider_pos + SEEKSLIDER_KNOB_WIDTH)
            {
                seekslider_drag_offset = pos - seekslider_pos;
            }
            else
            {
                seekslider_drag_offset = 1;
                seekslider_pos         = pos - seekslider_drag_offset;

                if (seekslider_pos < 0)
                {
                    seekslider_pos = 0;
                }

                if (seekslider_pos > SEEKSLIDER_MAX)
                {
                    seekslider_pos = SEEKSLIDER_MAX;
                }
            }

            draw_seekslider();
            seekslider_dragging = TRUE;
        }
    }
    else if ((!single_click && event->type == GDK_2BUTTON_PRESS) ||
             (single_click && event->type == GDK_BUTTON_PRESS))
    {
        cmd = g_strconcat(xmms_cmd, " &", NULL);
        system(cmd);
        g_free(cmd);
    }

    return FALSE;
}

gboolean button_release_cb(GtkWidget* w, GdkEventButton* event, gpointer data)
{
    (void) w;
    (void) data;
    GList*  node;
    Button* btn;
    int     len;

    if (event->button != 1)
    {
        return FALSE;
    }

    for (node = button_list; node; node = g_list_next(node))
    {
        btn = node->data;

        if (btn->pressed)
        {
            btn->focus   = FALSE;
            btn->pressed = FALSE;
            draw_button(btn);

            if (btn->callback)
            {
                btn->callback();
            }
        }
    }

    volslider_dragging = FALSE;

    if (seekslider_dragging)
    {
        len                 = xmms_remote_get_playlist_time(xmms_session, xmms_remote_get_playlist_pos(xmms_session));
        xmms_remote_jump_to_time(xmms_session, (seekslider_pos * len) / SEEKSLIDER_MAX);
        seekslider_dragging = FALSE;
    }

    return FALSE;
}

gboolean motion_notify_cb(GtkWidget* w, GdkEventMotion* event, gpointer data)
{
    (void) w;
    (void) data;
    GList*   node;
    Button*  btn;
    gboolean inside;

    for (node = button_list; node; node = g_list_next(node))
    {
        btn = node->data;

        if (btn->focus)
        {
            inside = inside_region(event->x, event->y,
                                   btn->x, btn->y,
                                   btn->width, btn->height);

            if ((inside && !btn->pressed) ||
                (!inside && btn->pressed))
            {
                btn->pressed = inside;
                draw_button(btn);
            }
        }
    }

    if (volslider_dragging)
    {
        volslider_pos = VOLSLIDER_HEIGHT - (event->y - VOLSLIDER_Y);

        if (volslider_pos < 0)
        {
            volslider_pos = 0;
        }

        if (volslider_pos > VOLSLIDER_HEIGHT)
        {
            volslider_pos = VOLSLIDER_HEIGHT;
        }

        xmms_remote_set_main_volume(xmms_session, (volslider_pos * 100) / VOLSLIDER_HEIGHT);
        draw_volslider();
    }

    if (seekslider_dragging)
    {
        seekslider_pos =
            event->x - SEEKSLIDER_X - seekslider_drag_offset;

        if (seekslider_pos < 0)
        {
            seekslider_pos = 0;
        }

        if (seekslider_pos > SEEKSLIDER_MAX)
        {
            seekslider_pos = SEEKSLIDER_MAX;
        }

        draw_seekslider();
    }

    return FALSE;
}

void destroy_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    exit(0);
}

static void update_tooltip(void)
{
    static int   pl_pos = -1;
    static char* filename;
    int          new_pos;

    if (!song_title)
    {
        return;
    }

    new_pos = xmms_remote_get_playlist_pos(xmms_session);

    if (new_pos == 0)
    {
        /*
         * Need to do some extra checking, as we get 0 also on
         * a empty playlist
         */
        char* current = xmms_remote_get_playlist_file(xmms_session, 0);

        if (!filename && current)
        {
            filename = current;
            new_pos  = -1;
        }
        else if (filename && !current)
        {
            g_free(filename);
            filename = NULL;
            new_pos  = -1;
        }
        else if (filename && current && strcmp(filename, current))
        {
            g_free(filename);
            filename = current;
            new_pos  = -1;
        }
    }

    if (pl_pos != new_pos)
    {
        char* tip   = NULL;
        char* title =
            xmms_remote_get_playlist_title(xmms_session, new_pos);

        if (title)
        {
            tip = g_strdup_printf("%d. %s", new_pos + 1, title);
            g_free(title);
        }

        gtk_widget_set_tooltip_text(window, tip);
        g_free(tip);
        pl_pos = new_pos;
    }
}

void set_shape(cairo_region_t* region)
{
    gtk_widget_shape_combine_region(icon_win, region);
    gtk_widget_shape_combine_region(window, region);
    gdk_window_shape_combine_region(dock_win, region, 0, 0);
}

int timeout_func(gpointer data)
{
    (void) data;
    int      new_pos, pos;
    gboolean playing, running;

    running = xmms_remote_is_running(xmms_session);

    if (running)
    {
        if (!xmms_running)
        {
            set_shape(mask);
            xmms_running = running;
            redraw_window();
        }

        if (!volslider_dragging)
        {
            int vl, vr;
            xmms_remote_get_volume(xmms_session, &vl, &vr);

            new_pos = ((vl > vr ? vl : vr) * 40) / 100;

            if (new_pos < 0)
            {
                new_pos = 0;
            }

            if (new_pos > VOLSLIDER_HEIGHT)
            {
                new_pos = VOLSLIDER_HEIGHT;
            }

            if (volslider_pos != new_pos)
            {
                volslider_pos = new_pos;
                draw_volslider();
            }
        }

        update_tooltip();

        playing = xmms_remote_is_playing(xmms_session);

        if (!playing && seekslider_visible)
        {
            seekslider_visible  = FALSE;
            seekslider_dragging = FALSE;
            seekslider_pos      = -1;
            draw_seekslider();
        }
        else if (playing)
        {
            int len, p = xmms_remote_get_playlist_pos(xmms_session);
            len = xmms_remote_get_playlist_time(xmms_session, p);

            if (len == -1)
            {
                seekslider_visible  = FALSE;
                seekslider_dragging = FALSE;
                seekslider_pos      = -1;
                draw_seekslider();
            }
            else if (!seekslider_dragging)
            {
                seekslider_visible = TRUE;
                pos                = xmms_remote_get_output_time(xmms_session);

                if (len != 0)
                {
                    new_pos = (pos * SEEKSLIDER_MAX) / len;
                }
                else
                {
                    new_pos = 0;
                }

                if (new_pos < 0)
                {
                    new_pos = 0;
                }

                if (new_pos > SEEKSLIDER_MAX)
                {
                    new_pos = SEEKSLIDER_MAX;
                }

                if (seekslider_pos != new_pos)
                {
                    seekslider_pos = new_pos;
                    draw_seekslider();
                }
            }
        }
    }
    else
    {
        if (xmms_running)
        {
            if (song_title)
            {
                gtk_widget_set_tooltip_text(window, NULL);
            }

            set_shape(launch_mask);
            xmms_running = FALSE;
            redraw_window();
        }
    }

    return TRUE;
}

void drag_data_received(GtkWidget* widget, GdkDragContext* context,
                        int x, int y, GtkSelectionData* selection_data,
                        guint info, guint time)
{
    (void) widget;
    (void) context;
    (void) x;
    (void) y;
    (void) info;
    (void) time;

    if (gtk_selection_data_get_data(selection_data))
    {
        char* url = (char*) gtk_selection_data_get_data(selection_data);
        xmms_remote_playlist_clear(xmms_session);
        xmms_remote_playlist_add_url_string(xmms_session, url);
        xmms_remote_play(xmms_session);
    }
}

void setup_dock_window(GtkWidget* w)
{
    gtk_widget_set_size_request(w, 64, 64);
    gtk_widget_set_app_paintable(w, TRUE);
    gtk_widget_set_events(w,
                          GDK_BUTTON_MOTION_MASK | GDK_BUTTON_PRESS_MASK |
                          GDK_BUTTON_RELEASE_MASK | GDK_EXPOSURE_MASK |
                          GDK_SCROLL_MASK);
    g_signal_connect(G_OBJECT(w), "draw",
                     G_CALLBACK(draw_cb), NULL);
    g_signal_connect(G_OBJECT(w), "button_press_event",
                     G_CALLBACK(button_press_cb), NULL);
    g_signal_connect(G_OBJECT(w), "button_release_event",
                     G_CALLBACK(button_release_cb), NULL);
    g_signal_connect(G_OBJECT(w), "motion_notify_event",
                     G_CALLBACK(motion_notify_cb), NULL);
    g_signal_connect(G_OBJECT(w), "scroll_event",
                     G_CALLBACK(scroll_cb), NULL);
    g_signal_connect(G_OBJECT(w), "destroy",
                     G_CALLBACK(destroy_cb), NULL);
    gtk_drag_dest_set(w, GTK_DEST_DEFAULT_ALL, drop_types, 1,
                      GDK_ACTION_COPY);
    g_signal_connect(G_OBJECT(w), "drag_data_received",
                     G_CALLBACK(drag_data_received), NULL);
    gtk_widget_realize(w);
}

void init(int argc, char** argv)
{
    GdkDisplay*      display;
    Display*         dpy;
    Window           root, icon_parent;
    GdkWindow*       icon_parent_win;
    GdkPixbuf*       icon;
    cairo_surface_t* surface;
    cairo_t*         cr;
    XWMHints         hints;
    XSizeHints       size_hints;
    XClassHint       class_hint;
    int              i, w, h;

    for (i = 0; i < NUM_BUTTONS; i++)
    {
        button_list = g_list_append(button_list, &buttons[i]);
    }

    display = gdk_display_get_default();
    dpy     = GDK_DISPLAY_XDISPLAY(display);
    root    = DefaultRootWindow(dpy);

    window  = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    setup_dock_window(window);

    icon_win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    setup_dock_window(icon_win);

    /* The launcher image: the icon centered on a transparent 64x64 area */
    launch_pixmap = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64);

    if (!icon_name)
    {
        icon_name = g_strdup_printf("%s/wmxmms.xpm", DATA_DIR);
    }

    icon = gdk_pixbuf_new_from_file(icon_name, NULL);

    if (!icon)
    {
        printf(_("ERROR: Couldn't find %s\n"), icon_name);
        g_free(icon_name);
        exit(1);
    }

    g_free(icon_name);
    w = gdk_pixbuf_get_width(icon);
    h = gdk_pixbuf_get_height(icon);

    if (w > 64)
    {
        w = 64;
    }

    if (h > 64)
    {
        h = 64;
    }

    cr = cairo_create(launch_pixmap);
    gdk_cairo_set_source_pixbuf(cr, icon, 32 - (w / 2), 32 - (h / 2));
    cairo_rectangle(cr, 32 - (w / 2), 32 - (h / 2), w, h);
    cairo_fill(cr);
    cairo_destroy(cr);
    g_object_unref(icon);
    launch_mask = gdk_cairo_region_create_from_surface(launch_pixmap);

    pixmap      = gdk_pixbuf_new_from_xpm_data((const char**) xmms_dock_master_xpm);
    surface     = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64);
    cr          = cairo_create(surface);
    gdk_cairo_set_source_pixbuf(cr, pixmap, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    mask = gdk_cairo_region_create_from_surface(surface);
    cairo_surface_destroy(surface);

    /*
     * GDK overwrites the WM hints of a toplevel when it maps it, so
     * the window the window manager sees (with the WindowMaker dock
     * app hints) is a plain X window with the GTK+ window inside it.
     */
    dock_xwin = XCreateSimpleWindow(dpy, root, win_x, win_y, 64, 64,
                                    0, 0, BlackPixel(dpy, DefaultScreen(dpy)));
    dock_win  = gdk_x11_window_foreign_new_for_display(display, dock_xwin);
    gdk_window_reparent(gtk_widget_get_window(window), dock_win, 0, 0);
    gtk_window_move(GTK_WINDOW(window), 0, 0);

    /*
     * The icon window is mapped by the window manager; keep it inside
     * an unmapped parent until then.
     */
    icon_parent     = XCreateSimpleWindow(dpy, root, 0, 0, 64, 64, 0, 0, 0);
    icon_parent_win = gdk_x11_window_foreign_new_for_display(display, icon_parent);
    gdk_window_reparent(gtk_widget_get_window(icon_win), icon_parent_win, 0, 0);
    gtk_window_move(GTK_WINDOW(icon_win), 0, 0);

    set_shape(launch_mask);

    size_hints.flags = PSize | PMinSize | PMaxSize;

    if (has_geometry)
    {
        size_hints.flags |= USPosition;
    }

    size_hints.x         = win_x;
    size_hints.y         = win_y;
    size_hints.width     = size_hints.min_width = size_hints.max_width = 64;
    size_hints.height    = size_hints.min_height = size_hints.max_height = 64;

    hints.flags          = StateHint | IconWindowHint | IconPositionHint | WindowGroupHint;
    hints.initial_state  = WithdrawnState;
    hints.icon_window    = GDK_WINDOW_XID(gtk_widget_get_window(icon_win));
    hints.icon_x         = 0;
    hints.icon_y         = 0;
    hints.window_group   = dock_xwin;

    class_hint.res_name  = (char*) g_get_prgname();
    class_hint.res_class = (char*) gdk_get_program_class();

    XmbSetWMProperties(dpy, dock_xwin, "wmxmms", "wmxmms", argv, argc,
                       &size_hints, &hints, &class_hint);

    gtk_widget_show(icon_win);
    gtk_widget_show(window);
    XMapWindow(dpy, dock_xwin);
    timeout_tag = g_timeout_add(100, timeout_func, NULL);
}

void display_usage(char* cmd)
{
    printf(_(
               "Usage: %s [options]\n\n"
               "Options:\n"
               "--------\n\n"
               "-h, --help		Display this text and exit.\n"
               "-g, --geometry		Set the geometry (for example +20+20)\n"
               "-s, --session		Set the xmms session to use (Default: 0)\n"
               "-c, --command		Command to launch xmms (Default: xmms)\n"
               "-i, --icon		Set the icon to use when xmms is not running\n"
               "-n, --single		Only a single click is needed to start xmms\n"
               "-t, --title		Display song title when mouse is in window\n"
               "-v, --version		Display version information and exit\n\n"),
           cmd);
}

static struct option lopt[] =
{
    {"help",     0, NULL, 'h'},
    {"geometry", 1, NULL, 'g'},
    {"session",  1, NULL, 's'},
    {"command",  1, NULL, 'c'},
    {"icon",     1, NULL, 'i'},
    {"single",   0, NULL, 'n'},
    {"title",    0, NULL, 't'},
    {"version",  0, NULL, 'v'},
    {NULL,       0, NULL, 0  }
};

int main(int argc, char** argv)
{
    int c;
#ifdef ENABLE_NLS
    bindtextdomain(PACKAGE, LOCALEDIR);
    textdomain(PACKAGE);
#endif

    gtk_init(&argc, &argv);

    while ((c = getopt_long(argc, argv, "hg:s:c:i:ntv", lopt, NULL)) != -1)
    {
        switch (c)
        {
        case 'h':
            display_usage(argv[0]);
            exit(0);
            break;
        case 'g':
            XParseGeometry(optarg, &win_x, &win_y,
                           NULL, NULL);
            has_geometry = TRUE;
            break;
        case 's':
            xmms_session = atoi(optarg);
            break;
        case 'c':
            xmms_cmd = g_strdup(optarg);
            break;
        case 'i':
            icon_name = g_strdup(optarg);
            break;
        case 'n':
            single_click = TRUE;
            break;
        case 't':
            song_title = TRUE;
            break;
        case 'v':
            printf("wmxmms %s\n", VERSION);
            exit(0);
            break;
        }
    }

    init(argc, argv);
    gtk_main();
    return 0;
}
