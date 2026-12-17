wavsources = wav.c wav.h

if HAVE_WAV

wavltlibs = libwav.la
wavbuildsources = $(wavsources)

else

wavltlibs =
wavbuildsources =

endif

EXTRA_DIST = $(wavsources)

lib_LTLIBRARIES = $(wavltlibs)

libdir = $(plugindir)/$(INPUT_PLUGIN_DIR)

libwav_la_LDFLAGS = @PLUGIN_LDFLAGS@

libwav_la_SOURCES = $(wavbuildsources)

AM_CPPFLAGS = @GTK_CFLAGS@ -I$(top_srcdir)
