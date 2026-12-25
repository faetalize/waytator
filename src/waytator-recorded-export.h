#pragma once

#include <gio/gio.h>

#include "waytator-video-export.h"

G_BEGIN_DECLS

//puts the shortcuts a recording has in it on its picture and saves it in its own place, for a recording that doesn't open in
//the editor. they look the way the editor would have them, see waytator-recorded-objects.h, and the file has no list of them
//any more. it is as big and as good as a recording, with at most the rate it was made with, in pictures a second. a file without any stays as it is, and so does one it fails for: what
//takes its place is only there once it is whole. progress can be NULL, and its data has to last until callback. main thread
void waytator_recorded_export_async(GFile                      *file,
                                    int                         rate,
                                    GCancellable               *cancellable,
                                    WaytatorVideoExportProgress progress,
                                    gpointer                    progress_data,
                                    GAsyncReadyCallback         callback,
                                    gpointer                    user_data);
gboolean waytator_recorded_export_finish(GAsyncResult *result,
                                         GError      **error);

G_END_DECLS
