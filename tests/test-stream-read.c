//a piped image is read without holding up the main loop, which a running waytator's windows all share
#include <gio/gio.h>
#include <gio/gunixinputstream.h>
#include <unistd.h>

#include "waytator-stream-read.h"

typedef struct {
  GMainLoop *loop;
  GBytes *bytes;
  GError *error;
  gboolean ticked_before_written;
  gboolean done;
} Reading;

typedef struct {
  int fd;
  const char *data;
  gint written;
} Writer;

static Writer *waytator_test_writer;

static gpointer
waytator_test_write_late(gpointer user_data)
{
  Writer *writer = user_data;

  g_usleep(300 * G_TIME_SPAN_MILLISECOND);
  g_atomic_int_set(&writer->written, TRUE);
  g_assert_cmpint(write(writer->fd, writer->data, strlen(writer->data)), ==, (gssize) strlen(writer->data));
  close(writer->fd);
  return NULL;
}

static gboolean
waytator_test_tick(gpointer user_data)
{
  Reading *reading = user_data;

  //the loop got round to this while the pipe still had nothing in it
  if (!g_atomic_int_get(&waytator_test_writer->written))
    reading->ticked_before_written = TRUE;
  return G_SOURCE_REMOVE;
}

static void
waytator_test_rest_ready(GObject      *source_object,
                         GAsyncResult *result,
                         gpointer      user_data)
{
  Reading *reading = user_data;

  (void) source_object;

  reading->bytes = waytator_stream_read_rest_finish(result, &reading->error);
  reading->done = TRUE;
  g_main_loop_quit(reading->loop);
}

static void
waytator_test_head_ready(GObject      *source_object,
                         GAsyncResult *result,
                         gpointer      user_data)
{
  Reading *reading = user_data;
  g_autoptr(GBytes) head = waytator_stream_read_head_finish(result, &reading->error);

  if (head == NULL) {
    reading->done = TRUE;
    g_main_loop_quit(reading->loop);
    return;
  }

  waytator_stream_read_rest_async(G_INPUT_STREAM(source_object), head, waytator_test_rest_ready, reading);
}

static void
waytator_test_read(const char *data,
                   Reading    *reading)
{
  int fds[2];
  Writer writer;
  g_autoptr(GThread) thread = NULL;
  g_autoptr(GInputStream) stream = NULL;

  g_assert_cmpint(pipe(fds), ==, 0);
  stream = g_unix_input_stream_new(fds[0], TRUE);
  writer = (Writer) { fds[1], data, FALSE };
  waytator_test_writer = &writer;
  reading->loop = g_main_loop_new(NULL, FALSE);
  thread = g_thread_new("writer", waytator_test_write_late, &writer);
  g_timeout_add(50, waytator_test_tick, reading);
  waytator_stream_read_head_async(stream, waytator_test_head_ready, reading);
  if (!reading->done)
    g_main_loop_run(reading->loop);
  g_thread_join(g_steal_pointer(&thread));
  g_main_loop_unref(reading->loop);
}

//grim waits on slurp before it writes anything, the main loop keeps running meanwhile
static void
test_slow_pipe_leaves_main_loop_running(void)
{
  Reading reading = { 0 };

  waytator_test_read("a picture", &reading);
  g_assert_no_error(reading.error);
  g_assert_true(reading.ticked_before_written);
  g_assert_cmpmem(g_bytes_get_data(reading.bytes, NULL), g_bytes_get_size(reading.bytes), "a picture", 9);
  g_bytes_unref(reading.bytes);
}

static void
test_empty_pipe_is_an_error(void)
{
  Reading reading = { 0 };

  waytator_test_read("", &reading);
  g_assert_null(reading.bytes);
  g_assert_error(reading.error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
  g_clear_error(&reading.error);
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);

  g_test_add_func("/stream-read/slow-pipe-leaves-main-loop-running", test_slow_pipe_leaves_main_loop_running);
  g_test_add_func("/stream-read/empty-pipe-is-an-error", test_empty_pipe_is_an_error);

  return g_test_run();
}
