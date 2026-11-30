#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

//how wide the dot is, in application pixels
#define WAYTATOR_DOT_CURSOR_SIZE 11

//the small gray dot a pen shows for a tool that starts at an exact point, ringed in white so it shows on light
//and dark pictures alike. drawn for the screen's scale, so it stays sharp
GdkTexture *waytator_dot_cursor_texture(double scale);
GdkCursor *waytator_dot_cursor_new(void);

G_END_DECLS
