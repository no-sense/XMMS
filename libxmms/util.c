/* for struct ucred (SO_PEERCRED) in glibc */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#if defined(HAVE_CONFIG_H)
#include "config.h"
#endif

#include <gtk/gtk.h>

#ifdef HAVE_SCHED_H
#include <sched.h>
#elif defined HAVE_SYS_SCHED_H
#include <sys/sched.h>
#endif

#include <sys/types.h>

#ifdef __FreeBSD__
#include <sys/sysctl.h>
#endif

#ifdef HAVE_SYS_STAT_H
#include <sys/stat.h>
#endif

#ifdef HAVE_SYS_SELECT_H
#include <sys/select.h>
#endif

#include <time.h>
#include <errno.h>
#include <sys/socket.h>

#ifdef HAVE_UNISTD_H
#include <unistd.h>
#endif

#include "xmms/i18n.h"

#include "libxmms/util.h"

static GtkWidget* error_dialog = NULL;

GtkWidget* xmms_show_message(gchar*    title,
                             gchar*    text,
                             gchar*    button_text,
                             gboolean  modal,
                             GCallback button_action,
                             gpointer  action_data)
{
    GtkWidget* dialog, * vbox, * label, * bbox, * button;

    dialog = gtk_dialog_new();
    gtk_window_set_title(GTK_WINDOW(dialog), title);
    gtk_window_set_modal(GTK_WINDOW(dialog), modal);

    vbox = gtk_vbox_new(FALSE, 0);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 15);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), vbox, TRUE, TRUE, 0);

    label = gtk_label_new(text);
    gtk_box_pack_start(GTK_BOX(vbox), label, TRUE, TRUE, 0);
    gtk_widget_show(label);
    gtk_widget_show(vbox);

    bbox = gtk_dialog_get_action_area(GTK_DIALOG(dialog));
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_SPREAD);

    button = gtk_button_new_with_label(button_text);

    if (button_action)
    {
        g_signal_connect(G_OBJECT(button), "clicked", G_CALLBACK(button_action), action_data);
    }

    g_signal_connect_swapped(G_OBJECT(button), "clicked", G_CALLBACK(gtk_widget_destroy), G_OBJECT(dialog));
    gtk_box_pack_start(GTK_BOX(bbox), button, FALSE, FALSE, 0);
    gtk_widget_set_can_default(button, TRUE);
    gtk_widget_grab_default(button);
    gtk_widget_show(button);

    gtk_widget_show(dialog);

    return dialog;
}

static gboolean show_error(gpointer data)    /* main thread, GDK lock held */
{
    gchar* error = data;

    if (!error_dialog)
    {
        error_dialog = xmms_show_message(_("Error"), error, _("Ok"), FALSE, NULL, NULL);
        g_signal_connect(G_OBJECT(error_dialog), "destroy",
                         G_CALLBACK(gtk_widget_destroyed), &error_dialog);
    }

    g_free(error);
    return FALSE;
}

/* show error dialog in main thread */
void xmms_show_error_message(const gchar* error)
{
    gdk_threads_add_idle(show_error, g_strdup(error));
}

gboolean xmms_check_realtime_priority(void)
{
#ifdef HAVE_SCHED_SETSCHEDULER
#ifdef __FreeBSD__
    /*
     * Check if priority scheduling is enabled in the kernel
     * before sched_getschedule() (so that we don't get
     * non-present syscall warnings in kernel log).
     */
    size_t val = 0, len;

    len = sizeof(val);
    sysctlbyname("p1003_1b.priority_scheduling", &val, &len, NULL, 0);

    if (!val)
    {
        return FALSE;
    }

#endif

    if (sched_getscheduler(0) == SCHED_RR)
    {
        return TRUE;
    }
    else
#endif
    return FALSE;
}

void xmms_usleep(gint usec)
{
#ifdef HAVE_NANOSLEEP
    struct timespec req;

    req.tv_sec  = usec / 1000000;
    usec       -= req.tv_sec * 1000000;
    req.tv_nsec = usec * 1000;

    nanosleep(&req, NULL);
#elif defined(HAVE_SYS_SELECT_H)
    struct timeval tv;

    tv.tv_sec  = usec / 1000000;
    usec      -= tv.tv_sec * 1000000;
    tv.tv_usec = usec;
    select(0, NULL, NULL, NULL, &tv);
#elif defined(HAVE_UNISTD_H)
    usleep(usec);
#else
#error "No nanosleep, usleep or select found to implement a sleep"
#endif
}

gboolean xmms_check_control_socket(const char* filename)
{
#ifdef HAVE_SYS_STAT_H
    struct stat buf;

    if (lstat(filename, &buf) < 0)
    {
        /* All OK if file not found.
         * All other errors fail the check
         */
        return errno == ENOENT;
    }

    if (buf.st_uid != geteuid() ||
        !S_ISSOCK(buf.st_mode))
    {
        return FALSE;
    }

#endif

    return TRUE;
}

/*
 * Check that the process on the other end of the connected Unix socket
 * fd runs as our effective uid.
 * Skip check if not possible
 */
gboolean xmms_check_peer_uid(int fd)
{
#if defined(HAVE_GETPEEREID)
    uid_t uid;
    gid_t gid;

    if (getpeereid(fd, &uid, &gid) < 0)
    {
        return FALSE;
    }

    return uid == geteuid();
#elif defined(SO_PEERCRED) && defined(__linux__)
    struct ucred cr;
    socklen_t    len = sizeof(cr);

    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cr, &len) < 0)
    {
        return FALSE;
    }

    return cr.uid == geteuid();
#else
    // No check possible
    (void) fd;
    return TRUE;
#endif
}

gboolean xmms_check_for_data(int fd)
{
    fd_set         set;
    struct timeval tv;
    gint           ret;

    tv.tv_sec  = 0;
    tv.tv_usec = 50000;

    FD_ZERO(&set);
    FD_SET(fd, &set);
    ret = select(fd + 1, &set, NULL, NULL, &tv);

    if (ret > 0)
    {
        return TRUE;
    }

    return FALSE;
}

ssize_t xmms_read_line(int fd, char* buf, size_t count, const gboolean* going)
{
    size_t i = 0;

    if (count == 0)
    {
        return 0;
    }

    while (i < count - 1)
    {
        int            s;
        ssize_t        r;
        fd_set         rd;
        struct timeval tv;

        FD_ZERO(&rd);
        FD_SET(fd, &rd);

        if (going)
        {
            tv.tv_sec  = 0;
            tv.tv_usec = 50000;

            s          = select(fd + 1, &rd, NULL, NULL, &tv);

            if (s < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }

                return -1;
            }
            else if (s == 0)
            {
                if (!*going)
                {
                    return -1;
                }

                continue;
            }
        }
        else
        {
            tv.tv_sec  = 60;
            tv.tv_usec = 0;

            s          = select(fd + 1, &rd, NULL, NULL, &tv);

            if (s < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }

                return -1;
            }
            else if (s == 0)
            {
                return -1;
            }
        }

        r = read(fd, buf + i, 1);

        if (r == 0)
        {
            if (i == 0)
            {
                return -1;
            }

            break;
        }

        if (r < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            if (i == 0)
            {
                return -1;
            }
            else
            {
                break;
            }
        }

        if (buf[i] == '\n')
        {
            break;
        }

        if (buf[i] != '\r')
        {
            i++;
        }
    }

    buf[i] = '\0';
    return (ssize_t) i;
}

ssize_t xmms_read_all(int fd, void* buf, size_t count)
{
    size_t left = count;
    int    r    = 1;

    while (left > 0 && r > 0)
    {
        r = read(fd, buf, left);

        if (r < 0)
        {
            if (errno == EINTR)
            {
                r = 1; /* make sure it loops */
                continue;
            }

            return -1;
        }

        left -= r;
        buf   = (char*)buf + r;
    }

    return count - left;
}

ssize_t xmms_write_all(int fd, const void* buf, size_t count)
{
    ssize_t       done = 0;
    const guint8* data = buf;

    do
    {
        ssize_t n = write(fd, data + done, count - done);

        if (n < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            done = -1;
            break;
        }
        else if (n == 0)
        {
            break;
        }

        done += n;
    } while (count > (size_t)done);

    return done;
}
