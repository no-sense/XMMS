pulsesources = pulse.c pulse.h \
audio.c

if HAVE_PULSE

pulseltlibs = libpulseaudio.la
pulsebuildsources = $(pulsesources)

else

pulseltlibs =
pulsebuildsources =

endif

EXTRA_DIST = $(pulsesources)

lib_LTLIBRARIES = $(pulseltlibs)

libdir = $(plugindir)/$(OUTPUT_PLUGIN_DIR)

libpulseaudio_la_LDFLAGS = @PLUGIN_LDFLAGS@
libpulseaudio_la_LIBADD = @GTK_LIBS@ @PULSE_LIBS@ $(top_builddir)/libxmms/libxmms.la
libpulseaudio_la_SOURCES = $(pulsebuildsources)
AM_CPPFLAGS = @GTK_CFLAGS@ @PULSE_CFLAGS@ -I$(top_srcdir)
