pipewiresources = pipewire.c pipewire.h \
audio.c

if HAVE_PIPEWIRE

pipewireltlibs = libPipeWire.la
pipewirebuildsources = $(pipewiresources)

else

pipewireltlibs =
pipewirebuildsources =

endif

EXTRA_DIST = $(pipewiresources)

lib_LTLIBRARIES = $(pipewireltlibs)

libdir = $(plugindir)/$(OUTPUT_PLUGIN_DIR)

libPipeWire_la_LDFLAGS = @PLUGIN_LDFLAGS@
libPipeWire_la_LIBADD = @GTK_LIBS@ @PIPEWIRE_LIBS@ -lm $(top_builddir)/libxmms/libxmms.la
libPipeWire_la_SOURCES = $(pipewirebuildsources)
AM_CPPFLAGS = @GTK_CFLAGS@ @PIPEWIRE_CFLAGS@ -I$(top_srcdir)
