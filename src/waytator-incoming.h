#pragma once

#include <gtk/gtk.h>

G_BEGIN_DECLS

//what a drop or the clipboard brings in to open: the files on this machine, or the picture itself when some of
//them aren't, such as an image dragged out of a browser, whose file is its web address
typedef struct {
  //of GFile, in the order they came
  GSList     *files;
  GdkTexture *texture;
} WaytatorIncoming;

void waytator_incoming_free(WaytatorIncoming *incoming);
G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorIncoming, waytator_incoming_free)

//what a drop target takes: files, and pictures in any format GTK reads
GdkContentFormats *waytator_incoming_formats(void);

//G_IO_ERROR_NOT_SUPPORTED when there is neither a file on this machine nor a picture to read
void waytator_incoming_read_drop_async(GdkDrop            *drop,
                                       GAsyncReadyCallback callback,
                                       gpointer            user_data);
void waytator_incoming_read_clipboard_async(GdkClipboard       *clipboard,
                                            GAsyncReadyCallback callback,
                                            gpointer            user_data);
WaytatorIncoming *waytator_incoming_read_finish(GAsyncResult *result,
                                                GError      **error);

G_END_DECLS
