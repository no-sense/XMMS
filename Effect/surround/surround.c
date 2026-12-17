/*  XMMS - Surround effect plugin
 *
 *  Spreads 2-channel stereo over a surround layout:
 *    front left/right   the left and right channel, unchanged
 *    centre             (left + right) / 2
 *    surround left      the left channel
 *    surround right     the right channel
 *    back centre (6.1)  (left + right) / 2
 *    LFE                (left + right) / 2, optionally low-pass filtered
 *
 *  Features adjustable levels and an optional surround delay. Any sample
 *  format; the output has the format of the input. Audio that isn't
 *  stereo passes through unchanged.
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <gtk/gtk.h>

#include "xmms/plugin.h"
#include "xmms/i18n.h"
#include "libxmms/configfile.h"
#include "libxmms/util.h"
#include "libxmms/xconvert.h"

#define CFG_SECTION        "surround"

#define MAX_DELAY_MS       50
#define LFE_CUTOFF_MIN     20
#define LFE_CUTOFF_MAX     250
#define LFE_CUTOFF_DEFAULT 100

/* What a channel of a layout gets */
enum
{
    SRC_LEFT,           /* front left: left */
    SRC_RIGHT,          /* front right: right */
    SRC_CENTRE,         /* (L+R)/2 x centre level */
    SRC_LFE,            /* (L+R)/2, low-passed, x LFE level */
    SRC_SURR_LEFT,      /* delayed left x surround level */
    SRC_SURR_RIGHT,     /* delayed right x surround level */
    SRC_SURR_CENTRE     /* delayed (L+R)/2 x surround level */
};

typedef struct
{
    const gchar* name;
    gint         channels;
    gint         src[8];
    gboolean     has_lfe;
}
Layout;

/* In the default WAV/FLAC channel order for each count */
static const Layout layouts[] =
{
    /* FL FR FC */
    {"3.0", 3, {SRC_LEFT, SRC_RIGHT, SRC_CENTRE    }, FALSE},
    /* FL FR BL BR */
    {"4.0", 4, {SRC_LEFT, SRC_RIGHT, SRC_SURR_LEFT, SRC_SURR_RIGHT}, FALSE},
    /* FL FR FC BL BR */
    {"5.0", 5, {SRC_LEFT, SRC_RIGHT, SRC_CENTRE, SRC_SURR_LEFT, SRC_SURR_RIGHT}, FALSE},
    /* FL FR FC LFE BL BR */
    {"5.1", 6, {SRC_LEFT, SRC_RIGHT, SRC_CENTRE, SRC_LFE, SRC_SURR_LEFT, SRC_SURR_RIGHT}, TRUE },
    /* FL FR FC LFE BC SL SR */
    {
        "6.1", 7,{
            SRC_LEFT, SRC_RIGHT, SRC_CENTRE, SRC_LFE, SRC_SURR_CENTRE, SRC_SURR_LEFT,
            SRC_SURR_RIGHT
        }, TRUE
    },
    /* FL FR FC LFE BL BR SL SR */
    {
        "7.1", 8,{
            SRC_LEFT, SRC_RIGHT, SRC_CENTRE, SRC_LFE, SRC_SURR_LEFT, SRC_SURR_RIGHT,
            SRC_SURR_LEFT, SRC_SURR_RIGHT
        }, TRUE
    },
};

#define N_LAYOUTS      ((gint) G_N_ELEMENTS(layouts))
#define DEFAULT_LAYOUT 3        /* 5.1 */

/* Configuration */
static gint     cfg_layout     = DEFAULT_LAYOUT;
static gint     cfg_centre     = 70;                 /* % */
static gint     cfg_surround   = 70;                 /* % */
static gint     cfg_delay      = 0;                  /* ms */
static gint     cfg_lfe        = 100;                /* % */
static gboolean cfg_lfe_filter = FALSE;
static gint     cfg_lfe_cutoff = LFE_CUTOFF_DEFAULT; /* Hz */

/*
 * The layout used by mod_samples(): taken from the configuration in
 * query_format(), which the output plugin calls before mod_samples(),
 * so the channel count it was told and the data always agree.
 */
static gint active_layout = DEFAULT_LAYOUT;

/* Processing state */
static gint32* in32, * out32;
static gint    in32_size, out32_size;
static guint8* out_buf;
static gsize   out_buf_size;

static gint    state_rate;                  /* rate the state below is for */

/* LFE low-pass: two cascaded 2nd-order Butterworth sections (LR4) */
typedef struct
{
    double b0, b1, b2, a1, a2;
    double z1[2], z2[2];
}
Biquad;
static Biquad lfe_lp;
static gint   lfe_lp_rate, lfe_lp_cutoff;

/* Surround delay line: left/right frames, gint32 */
static gint32* delay_buf;
static gint    delay_frames;                /* allocated frames */
static gint    delay_pos;

static void init(void);
static void cleanup(void);
static void about(void);
static void configure(void);
static int  mod_samples(gpointer* d, gint length, AFormat afmt, gint srate, gint nch);
static void query_format(AFormat* fmt, gint* rate, gint* nch);

EffectPlugin surround_ep =
{
    NULL,
    NULL,
    NULL,       /* Description */
    init,
    cleanup,
    about,
    configure,
    mod_samples,
    query_format
};

EffectPlugin* get_eplugin_info(void)
{
    surround_ep.description = g_strdup_printf(_("Surround Plugin %s"), VERSION);
    return &surround_ep;
}

/* ---------------------------------------------------------------- */
/* Configuration                                                      */

static void clamp_config(void)
{
    cfg_layout     = CLAMP(cfg_layout, 0, N_LAYOUTS - 1);
    cfg_centre     = CLAMP(cfg_centre, 0, 100);
    cfg_surround   = CLAMP(cfg_surround, 0, 100);
    cfg_delay      = CLAMP(cfg_delay, 0, MAX_DELAY_MS);
    cfg_lfe        = CLAMP(cfg_lfe, 0, 100);
    cfg_lfe_cutoff = CLAMP(cfg_lfe_cutoff, LFE_CUTOFF_MIN, LFE_CUTOFF_MAX);
}

static void init(void)
{
    ConfigFile* cfg;
    gchar*      layout = NULL;
    gint        i;

    if ((cfg = xmms_cfg_open_default_file()) != NULL)
    {
        if (xmms_cfg_read_string(cfg, CFG_SECTION, "layout", &layout))
        {
            for (i = 0; i < N_LAYOUTS; i++)
            {
                if (!strcmp(layout, layouts[i].name))
                {
                    cfg_layout = i;
                }
            }

            g_free(layout);
        }

        xmms_cfg_read_int(cfg, CFG_SECTION, "centre_level", &cfg_centre);
        xmms_cfg_read_int(cfg, CFG_SECTION, "surround_level", &cfg_surround);
        xmms_cfg_read_int(cfg, CFG_SECTION, "surround_delay", &cfg_delay);
        xmms_cfg_read_int(cfg, CFG_SECTION, "lfe_level", &cfg_lfe);
        xmms_cfg_read_boolean(cfg, CFG_SECTION, "lfe_lowpass", &cfg_lfe_filter);
        xmms_cfg_read_int(cfg, CFG_SECTION, "lfe_cutoff", &cfg_lfe_cutoff);
        xmms_cfg_free(cfg);
    }

    clamp_config();
    active_layout = cfg_layout;
}

static void save_config(void)
{
    ConfigFile* cfg;

    if ((cfg = xmms_cfg_open_default_file()) == NULL)
    {
        cfg = xmms_cfg_new();
    }

    xmms_cfg_write_string(cfg, CFG_SECTION, "layout", (gchar*) layouts[cfg_layout].name);
    xmms_cfg_write_int(cfg, CFG_SECTION, "centre_level", cfg_centre);
    xmms_cfg_write_int(cfg, CFG_SECTION, "surround_level", cfg_surround);
    xmms_cfg_write_int(cfg, CFG_SECTION, "surround_delay", cfg_delay);
    xmms_cfg_write_int(cfg, CFG_SECTION, "lfe_level", cfg_lfe);
    xmms_cfg_write_boolean(cfg, CFG_SECTION, "lfe_lowpass", cfg_lfe_filter);
    xmms_cfg_write_int(cfg, CFG_SECTION, "lfe_cutoff", cfg_lfe_cutoff);
    xmms_cfg_write_default_file(cfg);
    xmms_cfg_free(cfg);
}

static void cleanup(void)
{
    g_free(in32);
    g_free(out32);
    g_free(out_buf);
    g_free(delay_buf);
    in32         = out32 = NULL;
    out_buf      = NULL;
    delay_buf    = NULL;
    in32_size    = out32_size = 0;
    out_buf_size = 0;
    delay_frames = 0;
    state_rate   = 0;
    lfe_lp_rate  = 0;
}

/* ---------------------------------------------------------------- */
/* Processing                                                         */

/* RBJ cookbook low-pass, Q = 1/sqrt(2) (Butterworth) */
static void lfe_lp_setup(gint rate, gint cutoff)
{
    double w0    = 2.0 * G_PI * cutoff / rate;
    double alpha = sin(w0) / (2.0 / G_SQRT2);       /* sin(w0) / (2 Q) */
    double cw    = cos(w0);
    double a0    = 1.0 + alpha;

    lfe_lp.b0 = (1.0 - cw) / 2.0 / a0;
    lfe_lp.b1 = (1.0 - cw) / a0;
    lfe_lp.b2 = (1.0 - cw) / 2.0 / a0;
    lfe_lp.a1 = -2.0 * cw / a0;
    lfe_lp.a2 = (1.0 - alpha) / a0;
    memset(lfe_lp.z1, 0, sizeof(lfe_lp.z1));
    memset(lfe_lp.z2, 0, sizeof(lfe_lp.z2));
    lfe_lp_rate   = rate;
    lfe_lp_cutoff = cutoff;
}

/* Two identical sections in series: 4th order, -6 dB at the cutoff */
static double lfe_lp_run(double x)
{
    int s;

    for (s = 0; s < 2; s++)
    {
        double y = lfe_lp.b0 * x + lfe_lp.z1[s];

        lfe_lp.z1[s] = lfe_lp.b1 * x - lfe_lp.a1 * y + lfe_lp.z2[s];
        lfe_lp.z2[s] = lfe_lp.b2 * x - lfe_lp.a2 * y;
        x            = y;
    }

    return x;
}

static void reset_state(gint rate)
{
    gint frames = rate * MAX_DELAY_MS / 1000 + 1;

    if (frames > delay_frames)
    {
        delay_buf    = g_renew(gint32, delay_buf, (gsize) frames * 2);
        delay_frames = frames;
    }

    memset(delay_buf, 0, (gsize) delay_frames * 2 * sizeof(gint32));
    delay_pos   = 0;
    lfe_lp_rate = 0;
    state_rate  = rate;
}

static inline gint32 clip32(double v)
{
    v = v < 0 ? v - 0.5 : v + 0.5;

    if (v >= 2147483647.0)
    {
        return G_MAXINT32;
    }

    if (v <= -2147483648.0)
    {
        return G_MININT32;
    }

    return (gint32) v;
}

static int mod_samples(gpointer* d, gint length, AFormat afmt, gint srate, gint nch)
{
    const Layout* lay = &layouts[CLAMP(active_layout, 0, N_LAYOUTS - 1)];
    gint          bps = xmms_format_bytes(afmt);
    gint          frames, f, c, delay;
    double        centre, surround, lfe;
    gboolean      filter;
    gsize         out_len;

    if (bps == 0 || nch != 2 || srate <= 0 || length <= 0)
    {
        return length;
    }

    frames = length / (bps * 2);

    if (frames == 0)
    {
        return length;
    }

    if (srate != state_rate)
    {
        reset_state(srate);
    }

    filter = lay->has_lfe && cfg_lfe_filter;

    if (filter && (lfe_lp_rate != srate || lfe_lp_cutoff != cfg_lfe_cutoff))
    {
        lfe_lp_setup(srate, MIN(cfg_lfe_cutoff, srate / 2 - 1));
    }

    if (frames * 2 > in32_size)
    {
        in32      = g_renew(gint32, in32, frames * 2);
        in32_size = frames * 2;
    }

    if (frames * lay->channels > out32_size)
    {
        out32      = g_renew(gint32, out32, frames * lay->channels);
        out32_size = frames * lay->channels;
    }

    out_len = (gsize) frames * lay->channels * bps;

    if (out_len > out_buf_size)
    {
        out_buf      = g_realloc(out_buf, out_len);
        out_buf_size = out_len;
    }

    centre   = cfg_centre / 100.0;
    surround = cfg_surround / 100.0;
    lfe      = cfg_lfe / 100.0;
    delay    = MIN(srate * cfg_delay / 1000, delay_frames - 1);

    xmms_convert_to_s32(afmt, *d, in32, frames * 2);

    for (f = 0; f < frames; f++)
    {
        gint32  l   = in32[2 * f], r = in32[2 * f + 1];
        double  mid = ((double) l + r) / 2.0;
        gint32  dl, dr;
        gint    rd;
        gint32* o   = out32 + f * lay->channels;
        double  low = 0;

        /* Delay line: write now, read delay frames back */
        delay_buf[2 * delay_pos]     = l;
        delay_buf[2 * delay_pos + 1] = r;
        rd                           = delay_pos - delay;

        if (rd < 0)
        {
            rd += delay_frames;
        }

        dl = delay_buf[2 * rd];
        dr = delay_buf[2 * rd + 1];

        if (++delay_pos >= delay_frames)
        {
            delay_pos = 0;
        }

        if (lay->has_lfe)
        {
            low = filter ? lfe_lp_run(mid) : mid;
        }

        for (c = 0; c < lay->channels; c++)
        {
            switch (lay->src[c])
            {
            case SRC_LEFT:
                o[c] = l;
                break;
            case SRC_RIGHT:
                o[c] = r;
                break;
            case SRC_CENTRE:
                o[c] = clip32(mid * centre);
                break;
            case SRC_LFE:
                o[c] = clip32(low * lfe);
                break;
            case SRC_SURR_LEFT:
                o[c] = clip32(dl * surround);
                break;
            case SRC_SURR_RIGHT:
                o[c] = clip32(dr * surround);
                break;
            case SRC_SURR_CENTRE:
                o[c] = clip32(((double) dl + dr) / 2.0 * surround);
                break;
            }
        }
    }

    xmms_convert_from_s32(afmt, out32, out_buf, frames * lay->channels);
    *d = out_buf;
    return (int) out_len;
}

static void query_format(AFormat* fmt, gint* rate, gint* nch)
{
    (void) fmt;
    (void) rate;

    active_layout = cfg_layout;

    if (*nch == 2)
    {
        *nch = layouts[active_layout].channels;
    }
}

/* ---------------------------------------------------------------- */
/* About box                                                          */

static void about(void)
{
    static GtkWidget* dialog;

    if (dialog != NULL)
    {
        gtk_window_present(GTK_WINDOW(dialog));
        return;
    }

    dialog = xmms_show_message(
        _("About Surround Plugin"),
        _("Surround plugin\n"
          "By Eric Koldeweij 2026\n\n"
          "Spreads stereo over 3.0, 4.0, 5.0, 5.1, 6.1 or 7.1\n"
          "speakers: the front speakers play the stereo\n"
          "channels, the centre both, the left surround\n"
          "speakers the left and the right surround speakers\n"
          "the right channel; the LFE channel gets both,\n"
          "optionally low-pass filtered.\n"
          "Works on stereo audio only, mono and surround input are\n"
          "passed unchanged."),
        _("Ok"), FALSE, NULL, NULL);
    g_signal_connect(G_OBJECT(dialog), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), &dialog);
}

/* ---------------------------------------------------------------- */
/* Configuration dialog                                               */

static GtkWidget* conf_dialog;
static GtkWidget* layout_combo, * centre_scale, * surround_scale, * delay_spin;
static GtkWidget* lfe_frame, * lfe_scale, * lfe_filter_check, * lfe_cutoff_spin;

/* LFE settings only for x.1 layouts; the cutoff only with the filter on */
static void update_sensitivity(void)
{
    gint     layout  = gtk_combo_box_get_active(GTK_COMBO_BOX(layout_combo));
    gboolean has_lfe = layout >= 0 && layout < N_LAYOUTS && layouts[layout].has_lfe;
    gboolean filter  = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(lfe_filter_check));

    gtk_widget_set_sensitive(lfe_frame, has_lfe);
    gtk_widget_set_sensitive(lfe_cutoff_spin, has_lfe && filter);
}

static void changed_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    update_sensitivity();
}

static void apply_changes(void)
{
    cfg_layout     = gtk_combo_box_get_active(GTK_COMBO_BOX(layout_combo));
    cfg_centre     = (gint) gtk_range_get_value(GTK_RANGE(centre_scale));
    cfg_surround   = (gint) gtk_range_get_value(GTK_RANGE(surround_scale));
    cfg_delay      = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(delay_spin));
    cfg_lfe        = (gint) gtk_range_get_value(GTK_RANGE(lfe_scale));
    cfg_lfe_filter = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(lfe_filter_check));
    cfg_lfe_cutoff = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(lfe_cutoff_spin));
    clamp_config();
    save_config();
}

static void ok_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    apply_changes();
    gtk_widget_destroy(conf_dialog);
}

static void apply_cb(GtkWidget* w, gpointer data)
{
    (void) w;
    (void) data;
    apply_changes();
}

static GtkWidget* percent_scale(gint value)
{
    GtkWidget* scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 100, 1);

    gtk_range_set_value(GTK_RANGE(scale), value);
    gtk_scale_set_digits(GTK_SCALE(scale), 0);
    gtk_scale_set_value_pos(GTK_SCALE(scale), GTK_POS_RIGHT);
    gtk_widget_set_hexpand(scale, TRUE);
    gtk_widget_set_size_request(scale, 250, -1);
    return scale;
}

static void grid_label(GtkWidget* grid, const gchar* text, gint row)
{
    GtkWidget* label = gtk_label_new(text);

    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
}

static GtkWidget* framed_grid(GtkWidget* vbox, const gchar* title, GtkWidget** frame_out)
{
    GtkWidget* frame = gtk_frame_new(title);
    GtkWidget* grid  = gtk_grid_new();

    gtk_grid_set_row_spacing(GTK_GRID(grid), 5);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 5);
    gtk_container_add(GTK_CONTAINER(frame), grid);
    gtk_box_pack_start(GTK_BOX(vbox), frame, FALSE, FALSE, 0);

    if (frame_out)
    {
        *frame_out = frame;
    }

    return grid;
}

static void configure(void)
{
    GtkWidget* vbox, * grid, * bbox, * button;
    gint       i;

    if (conf_dialog)
    {
        gtk_window_present(GTK_WINDOW(conf_dialog));
        return;
    }

    conf_dialog = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(conf_dialog), _("Surround Configuration"));
    gtk_window_set_resizable(GTK_WINDOW(conf_dialog), FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(conf_dialog), 10);
    g_signal_connect(G_OBJECT(conf_dialog), "destroy",
                     G_CALLBACK(gtk_widget_destroyed), &conf_dialog);

    vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_add(GTK_CONTAINER(conf_dialog), vbox);

    /* Speakers */
    grid         = framed_grid(vbox, _("Speakers:"), NULL);
    grid_label(grid, _("Layout:"), 0);
    layout_combo = gtk_combo_box_text_new();

    for (i = 0; i < N_LAYOUTS; i++)
    {
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(layout_combo), layouts[i].name);
    }

    gtk_combo_box_set_active(GTK_COMBO_BOX(layout_combo), cfg_layout);
    gtk_widget_set_tooltip_text(layout_combo,
                                _("The surround setup to emulate."));
    gtk_widget_set_halign(layout_combo, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), layout_combo, 1, 0, 1, 1);

    grid_label(grid, _("Centre level (%):"), 1);
    centre_scale = percent_scale(cfg_centre);
    gtk_widget_set_tooltip_text(centre_scale,
                                _("Level of the centre channel,"
                                  "No effect on the 4.0 layout."));
    gtk_grid_attach(GTK_GRID(grid), centre_scale, 1, 1, 1, 1);

    grid_label(grid, _("Surround level (%):"), 2);
    surround_scale = percent_scale(cfg_surround);
    gtk_widget_set_tooltip_text(surround_scale,
                                _("Level of the surround channels"));
    gtk_grid_attach(GTK_GRID(grid), surround_scale, 1, 2, 1, 1);

    grid_label(grid, _("Surround delay (ms):"), 3);
    delay_spin = gtk_spin_button_new_with_range(0, MAX_DELAY_MS, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(delay_spin), cfg_delay);
    gtk_widget_set_tooltip_text(delay_spin,
                                _("Delays the surround channels to make the sound "
                                  "seem to come from the front. 50ms maximum.\n"
                                  "0 = off, 10-20 ms is typical."));
    gtk_widget_set_halign(delay_spin, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), delay_spin, 1, 3, 1, 1);

    /* LFE */
    grid      = framed_grid(vbox, _("LFE (subwoofer):"), &lfe_frame);
    grid_label(grid, _("LFE level (%):"), 0);
    lfe_scale = percent_scale(cfg_lfe);
    gtk_widget_set_tooltip_text(lfe_scale,
                                _("Level of the LFE channel."));
    gtk_grid_attach(GTK_GRID(grid), lfe_scale, 1, 0, 1, 1);

    lfe_filter_check = gtk_check_button_new_with_label(_("Low-pass filter"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(lfe_filter_check), cfg_lfe_filter);
    gtk_widget_set_tooltip_text(lfe_filter_check,
                                _("Only send low frequencies to the LFE channel."));
    gtk_grid_attach(GTK_GRID(grid), lfe_filter_check, 0, 1, 2, 1);

    grid_label(grid, _("Cutoff frequency (Hz):"), 2);
    lfe_cutoff_spin = gtk_spin_button_new_with_range(LFE_CUTOFF_MIN, LFE_CUTOFF_MAX, 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(lfe_cutoff_spin), cfg_lfe_cutoff);
    gtk_widget_set_tooltip_text(lfe_cutoff_spin,
                                _("Cutoff frequency of the low-pass filter in Hz "));
    gtk_widget_set_halign(lfe_cutoff_spin, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), lfe_cutoff_spin, 1, 2, 1, 1);

    g_signal_connect(G_OBJECT(layout_combo), "changed", G_CALLBACK(changed_cb), NULL);
    g_signal_connect(G_OBJECT(lfe_filter_check), "toggled", G_CALLBACK(changed_cb), NULL);

    /* Buttons */
    bbox = gtk_button_box_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bbox), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bbox), 5);
    gtk_box_pack_start(GTK_BOX(vbox), bbox, FALSE, FALSE, 0);

    button = gtk_button_new_with_label(_("Ok"));
    g_signal_connect(G_OBJECT(button), "clicked", G_CALLBACK(ok_cb), NULL);
    gtk_widget_set_can_default(button, TRUE);
    gtk_box_pack_start(GTK_BOX(bbox), button, TRUE, TRUE, 0);
    gtk_widget_grab_default(button);

    button = gtk_button_new_with_label(_("Cancel"));
    g_signal_connect_swapped(G_OBJECT(button), "clicked",
                             G_CALLBACK(gtk_widget_destroy), conf_dialog);
    gtk_box_pack_start(GTK_BOX(bbox), button, TRUE, TRUE, 0);

    button = gtk_button_new_with_label(_("Apply"));
    g_signal_connect(G_OBJECT(button), "clicked", G_CALLBACK(apply_cb), NULL);
    gtk_box_pack_start(GTK_BOX(bbox), button, TRUE, TRUE, 0);

    update_sensitivity();
    gtk_widget_show_all(conf_dialog);
}
