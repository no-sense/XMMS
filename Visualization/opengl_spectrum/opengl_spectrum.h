#ifndef OPENGL_SPECTRUM_H

extern void oglspectrum_configure(void);
extern void oglspectrum_read_config(void);
extern void oglspectrum_set_fullscreen(gboolean on);

typedef struct
{
    gboolean fullscreen;
} OGLSpectrumConfig;

extern OGLSpectrumConfig oglspectrum_cfg;

#endif
