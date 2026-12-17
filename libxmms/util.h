#ifndef XMMS_UTIL_H
#define XMMS_UTIL_H

#include <sys/types.h>
#include <gtk/gtk.h>

#ifdef __cplusplus
extern "C" {
#endif

GtkWidget* xmms_show_message(gchar*    title,
                             gchar*    text,
                             gchar*    button_text,
                             gboolean  modal,
                             GCallback button_action,
                             gpointer  action_data);
void     xmms_show_error_message(const gchar* error);
gboolean xmms_check_realtime_priority(void);
void     xmms_usleep(gint usec);
gboolean xmms_check_control_socket(const char* filename);
gboolean xmms_check_peer_uid(int fd);

gboolean xmms_check_for_data(int fd);
/* if going is non NULL it will be checked constantly and cancel the
 * read if the value it points to becomes FALSE
 */
ssize_t  xmms_read_line(int fd, char* buf, size_t count, const gboolean* going);
ssize_t  xmms_read_all(int fd, void* buf, size_t count);
ssize_t  xmms_write_all(int fd, const void* buf, size_t count);

#ifdef __cplusplus
}
#endif

#endif
