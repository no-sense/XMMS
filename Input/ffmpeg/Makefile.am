ffmpegsources = ffmpeg.c ffmpeg.h stream.c eq.c \
configure.c

if HAVE_FFMPEG

ffmpegltlibs = libffmpeg.la
ffmpegbuildsources = $(ffmpegsources)

else

ffmpegltlibs =
ffmpegbuildsources =

endif

EXTRA_DIST = $(ffmpegsources)

lib_LTLIBRARIES = $(ffmpegltlibs)

libdir = $(plugindir)/$(INPUT_PLUGIN_DIR)

libffmpeg_la_LDFLAGS = @PLUGIN_LDFLAGS@
libffmpeg_la_LIBADD = @GTK_LIBS@ @PTHREAD_LIBS@ @FFMPEG_LIBS@ -lm $(top_builddir)/libxmms/libxmms.la
libffmpeg_la_SOURCES = $(ffmpegbuildsources)
AM_CPPFLAGS = @GTK_CFLAGS@ @FFMPEG_CFLAGS@ -I$(top_srcdir)
