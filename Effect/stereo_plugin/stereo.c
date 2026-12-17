#include "config.h"

#include "xmms/i18n.h"
#include <xmms/plugin.h>
#include <gtk/gtk.h>
#include "libxmms/util.h"
#include "libxmms/configfile.h"
#include "libxmms/xconvert.h"

static void init(void);
static void cleanup(void);
static void about(void);
static void configure(void);
static int  mod_samples(gpointer* d, gint length, AFormat afmt, gint srate, gint nch);
static void query_format(AFormat* fmt, gint* rate, gint* nch);

EffectPlugin stereo_ep =
{
    NULL,
    NULL,
    NULL,     /* Description */
    init,
    cleanup,
    about,
    configure,
    mod_samples,
    query_format
};

static const char* about_text = N_("Extra Stereo Plugin\n\n"
                                   "By Johan Levin 1999.");

static GtkWidget* conf_dialog = NULL;
static gfloat     value;
/* The block being processed, as gint32 */
static gint32*    work;
static gint       work_size;

EffectPlugin* get_eplugin_info(void)
{
    stereo_ep.description =
        g_strdup_printf(_("Extra Stereo Plugin %s"), VERSION);
    return &stereo_ep;
}

static void init(void)
{
    ConfigFile* cfg;
    cfg = xmms_cfg_open_default_file();

    if (!xmms_cfg_read_float(cfg, "extra_stereo", "intensity", &value))
    {
        value = 2.5;
    }

    xmms_cfg_free(cfg);
}

static void about(void)
{
    static GtkWidget* about_dialog = NULL;

    if (about_dialog != NULL)
    {
        return;
    }

    about_dialog = xmms_show_message(_("About Extra Stereo Plugin"),
                                     _(about_text), _("Ok"), FALSE,
                                     NULL, NULL);
    g_signal_connect(G_OBJECT(about_dialog), "destroy",
                     G_CALLBACK(gtk_widget_destroyed),
                     &about_dialog);
}

/* Used by OK and Apply: take the new intensity and save it */
static void apply_changes(GtkAdjustment* adjustment)
{
    ConfigFile* cfg;

    value = gtk_adjustment_get_value(adjustment);

    cfg   = xmms_cfg_open_default_file();
    xmms_cfg_write_float(cfg, "extra_stereo", "intensity", value);
    xmms_cfg_write_default_file(cfg);
    xmms_cfg_free(cfg);
}

static void conf_ok_cb(GtkButton* button, gpointer data)
{
    (void) button;
    apply_changes(GTK_ADJUSTMENT(data));
    gtk_widget_destroy(conf_dialog);
}

static void conf_cancel_cb(GtkButton* button, gpointer data)
{
    (void) button;
    (void) data;
    gtk_widget_destroy(conf_dialog);
}

static void conf_apply_cb(GtkButton* button, gpointer data)
{
    (void) button;
    apply_changes(GTK_ADJUSTMENT(data));
}

static void configure(void)
{
    GtkWidget*     hbox, * label, * scale, * button, * bbox;
    GtkAdjustment* adjustment;

    if (conf_dialog != NULL)
    {
        return;
    }

    conf_dialog = gtk_dialog_new();
    g_signal_connect(G_OBJECT(conf_dialog), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), &conf_dialog);
    gtk_window_set_title(GTK_WINDOW(conf_dialog), _("Configure Extra Stereo"));

    label = gtk_label_new(_("Effect intensity:"));
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(conf_dialog))), label,
                       TRUE, TRUE, 0);
    gtk_widget_show(label);

    hbox = gtk_hbox_new(FALSE, 10);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(conf_dialog))), hbox,
                       TRUE, TRUE, 10);
    gtk_widget_show(hbox);

    adjustment = gtk_adjustment_new(value, 0.0, 15.0 + 1.0, 0.1, 1.0, 1.0);
    scale      = gtk_hscale_new(GTK_ADJUSTMENT(adjustment));
    gtk_box_pack_start(GTK_BOX(hbox), scale, TRUE, TRUE, 10);
    gtk_widget_show(scale);

    bbox = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bbox), 5);
    gtk_box_pack_start(GTK_BOX((gtk_dialog_get_action_area(GTK_DIALOG(conf_dialog)))),
                       bbox, TRUE, TRUE, 0);

    button = gtk_button_new_with_label(_("Ok"));
    gtk_widget_set_can_default(button, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), button, TRUE, TRUE, 0);
    g_signal_connect(G_OBJECT(button), "clicked",
                     G_CALLBACK(conf_ok_cb),
                     adjustment);
    gtk_widget_grab_default(button);
    gtk_widget_show(button);

    button = gtk_button_new_with_label(_("Cancel"));
    gtk_widget_set_can_default(button, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), button, TRUE, TRUE, 0);
    g_signal_connect(G_OBJECT(button), "clicked",
                     G_CALLBACK(conf_cancel_cb), NULL);
    gtk_widget_show(button);

    button = gtk_button_new_with_label(_("Apply"));
    gtk_widget_set_can_default(button, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), button, TRUE, TRUE, 0);
    g_signal_connect(G_OBJECT(button), "clicked",
                     G_CALLBACK(conf_apply_cb),
                     adjustment);
    gtk_widget_show(button);

    gtk_widget_show(bbox);

    gtk_widget_show(conf_dialog);
}

/*
 * Works on every sample format: the samples are converted to full-scale
 * gint32, processed, and converted back to the same format.
 */
static int mod_samples(gpointer* d, gint length, AFormat afmt, gint srate, gint nch)
{
    gint    i, samples, bps;
    gdouble avg, ldiff, rdiff, tmp, mul;

    (void) srate;

    bps = xmms_format_bytes(afmt);

    if (bps == 0 || nch != 2)
    {
        return length;
    }

    /* Whole frames only */
    samples = length / (bps * 2) * 2;

    if (samples <= 0)
    {
        return length;
    }

    if (samples > work_size)
    {
        work      = g_renew(gint32, work, samples);
        work_size = samples;
    }

    xmms_convert_to_s32(afmt, *d, work, samples);

    mul = value;

    for (i = 0; i < samples; i += 2)
    {
        avg         = ((gdouble) work[i] + work[i + 1]) / 2;
        ldiff       = work[i] - avg;
        rdiff       = work[i + 1] - avg;

        tmp         = avg + ldiff * mul;
        work[i]     = (gint32) CLAMP(tmp, G_MININT32, G_MAXINT32);

        tmp         = avg + rdiff * mul;
        work[i + 1] = (gint32) CLAMP(tmp, G_MININT32, G_MAXINT32);
    }

    xmms_convert_from_s32(afmt, work, *d, samples);

    return length;
}

/* This plugin does not change the format, pass data unchanged */
static void query_format(AFormat* fmt, gint* rate, gint* nch)
{
    (void) fmt;
    (void) rate;
    (void) nch;
}

static void cleanup(void)
{
    g_free(work);
    work      = NULL;
    work_size = 0;
}
