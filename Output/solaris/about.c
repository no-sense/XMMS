/*
 * about.c
 *
 * Dialog box for when user clicks on 'about' button
 *
 */

#include "Sun.h"
#include "xmms/i18n.h"
#include "libxmms/util.h"

void aboutSunAudio(void)
{
    static GtkWidget* about_dialog;

    if (about_dialog != NULL)
    {
        return;
    }

    about_dialog = xmms_show_message(
        _("About Solaris Audio Driver"),
        _("XMMS Solaris Audio Driver\n\n"
          "Written by John Riddoch (jr@scms.rgu.ac.uk)\n"
          "with help from many contributors."),
        _("Ok"), FALSE, NULL, NULL);

    g_signal_connect(G_OBJECT(about_dialog), "destroy",
                     G_CALLBACK(gtk_widget_destroyed),
                     &about_dialog);
}
