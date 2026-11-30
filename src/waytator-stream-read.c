#include "waytator-stream-read.h"

//the bytes so far, and how many the head stops at, or 0 to go on to the end
typedef struct {
  GByteArray *buffer;
  gsize limit;
} WaytatorStreamRead;

static void
waytator_stream_read_free(WaytatorStreamRead *read)
{
  g_byte_array_unref(read->buffer);
  g_free(read);
}

static void waytator_stream_read_next(GTask *task);

static void
waytator_stream_read_chunk_ready(GObject      *source_object,
                                 GAsyncResult *result,
                                 gpointer      user_data)
{
  g_autoptr(GTask) task = user_data;
  WaytatorStreamRead *read = g_task_get_task_data(task);
  GError *error = NULL;
  g_autoptr(GBytes) chunk = g_input_stream_read_bytes_finish(G_INPUT_STREAM(source_object), result, &error);
  gsize chunk_size = 0;
  const guint8 *chunk_data;
  GByteArray *done;

  if (chunk == NULL) {
    g_task_return_error(task, error);
    return;
  }

  chunk_data = g_bytes_get_data(chunk, &chunk_size);
  g_byte_array_append(read->buffer, chunk_data, chunk_size);
  if (chunk_size == 0 || (read->limit > 0 && read->buffer->len >= read->limit)) {
    //only the whole stream has to hold something, a head can come up short of the limit or empty
    if (read->limit == 0 && read->buffer->len == 0) {
      g_task_return_new_error(task,
                              G_IO_ERROR,
                              G_IO_ERROR_INVALID_ARGUMENT,
                              "No image data was provided on stdin");
      return;
    }

    //handed over rather than shared, a shared array would be copied, and an image can be big
    done = g_steal_pointer(&read->buffer);
    read->buffer = g_byte_array_new();
    g_task_return_pointer(task, g_byte_array_free_to_bytes(done), (GDestroyNotify) g_bytes_unref);
    return;
  }

  waytator_stream_read_next(g_steal_pointer(&task));
}

static void
waytator_stream_read_next(GTask *task)
{
  WaytatorStreamRead *read = g_task_get_task_data(task);
  const gsize want = read->limit > 0 ? read->limit - read->buffer->len : 64 * 1024;

  g_input_stream_read_bytes_async(G_INPUT_STREAM(g_task_get_source_object(task)),
                                  want,
                                  G_PRIORITY_DEFAULT,
                                  NULL,
                                  waytator_stream_read_chunk_ready,
                                  task);
}

static void
waytator_stream_read_start(GInputStream       *stream,
                           GBytes             *head,
                           gsize               limit,
                           GAsyncReadyCallback callback,
                           gpointer            user_data)
{
  GTask *task = g_task_new(stream, NULL, callback, user_data);
  WaytatorStreamRead *read = g_new0(WaytatorStreamRead, 1);

  read->buffer = g_byte_array_new();
  read->limit = limit;
  if (head != NULL)
    g_byte_array_append(read->buffer, g_bytes_get_data(head, NULL), g_bytes_get_size(head));
  g_task_set_task_data(task, read, (GDestroyNotify) waytator_stream_read_free);
  waytator_stream_read_next(task);
}

void
waytator_stream_read_head_async(GInputStream       *stream,
                                GAsyncReadyCallback callback,
                                gpointer            user_data)
{
  waytator_stream_read_start(stream, NULL, WAYTATOR_STREAM_HEAD_SIZE, callback, user_data);
}

GBytes *
waytator_stream_read_head_finish(GAsyncResult *result,
                                 GError      **error)
{
  return g_task_propagate_pointer(G_TASK(result), error);
}

void
waytator_stream_read_rest_async(GInputStream       *stream,
                                GBytes             *head,
                                GAsyncReadyCallback callback,
                                gpointer            user_data)
{
  waytator_stream_read_start(stream, head, 0, callback, user_data);
}

GBytes *
waytator_stream_read_rest_finish(GAsyncResult *result,
                                 GError      **error)
{
  return g_task_propagate_pointer(G_TASK(result), error);
}
