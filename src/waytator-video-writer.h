#pragma once

#include <gtk/gtk.h>

#include "waytator-video-annotate.h"

G_BEGIN_DECLS

//the popover a text or a shortcut on a video is typed in. it opens and closes with what annotate has being written, see
//waytator_video_annotate_get_writing, points at it on the view, and shows it there as it is typed. closing it keeps
//what was typed and Escape doesn't.
//a shortcut has an entry for its keys and one for its label. a new one is pressed rather than typed: the popover listens
//until one was pressed and let go of, and goes on to the label then. Enter keeps it, with or without one, and it can be
//changed by hand or pressed again
typedef struct _WaytatorVideoWriter WaytatorVideoWriter;

WaytatorVideoWriter *waytator_video_writer_new(WaytatorVideoAnnotate *annotate,
                                               GtkWidget             *view);
void waytator_video_writer_free(WaytatorVideoWriter *self);

G_END_DECLS
