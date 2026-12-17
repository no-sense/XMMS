#ifndef HINTS_H
#define HINTS_H

void     hint_set_always(gboolean always);
void     hint_set_skip_winlist(GtkWidget* window);
void     hint_set_sticky(gboolean sticky);
gboolean hint_always_on_top_available(void);

#endif
