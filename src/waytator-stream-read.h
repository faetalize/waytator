#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

//enough of a stream to tell what it holds, every format waytator opens says so in its first few bytes
#define WAYTATOR_STREAM_HEAD_SIZE 4096

//the start of a stream, which can come in smaller pieces than asked for through a pipe. read without holding up
//the main loop, a pipe can take as long as its other end likes, like grim waiting on slurp
void waytator_stream_read_head_async(GInputStream       *stream,
                                     GAsyncReadyCallback callback,
                                     gpointer            user_data);
GBytes *waytator_stream_read_head_finish(GAsyncResult *result,
                                         GError      **error);

//head and the rest of the stream after it, as one block. an empty stream is an error
void waytator_stream_read_rest_async(GInputStream       *stream,
                                     GBytes             *head,
                                     GAsyncReadyCallback callback,
                                     gpointer            user_data);
GBytes *waytator_stream_read_rest_finish(GAsyncResult *result,
                                         GError      **error);

G_END_DECLS
