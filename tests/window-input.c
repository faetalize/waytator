#include "window-input.h"

#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <string.h>

//what broadwayd asks at the end of each frame a window draws, for the browser to say it has shown it: this, a serial,
//the window's surface in two bytes and a tag in four, lowest byte first
#define TEST_WIRE_OP_ROUNDTRIP 16
#define TEST_WIRE_ROUNDTRIP_LENGTH 11

static GSocketConnection *test_wire;
//what came over it and isn't a whole message yet
static GByteArray *test_wire_rest;
//the serial of the last thing broadwayd sent, as far as it is known here
static guint32 test_wire_serial;

gint32 test_surface;
gint32 test_clock = 1000;

//one message, masked the way a browser has to and with the last serial it was sent, which GTK 4.18 needs to know that the
//grab of a popover that is gone is over. it takes the next press otherwise
void
test_wire_send(const gint32 *values,
               guint         n_values)
{
  static const guint8 mask[4] = { 1, 2, 3, 4 };
  guint8 frame[128] = { 0x82, (guint8) (0x80 | (n_values * 4)), 1, 2, 3, 4 };

  g_assert_cmpuint(n_values * 4, <, 120);
  for (guint i = 0; i < n_values; i++) {
    const guint32 value = GUINT32_TO_BE(i == 1 ? test_wire_serial : (guint32) values[i]);

    memcpy(frame + 6 + i * 4, &value, 4);
  }
  for (guint i = 0; i < n_values * 4; i++)
    frame[6 + i] ^= mask[i % 4];
  g_assert_true(g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(test_wire)),
                                          frame, 6 + n_values * 4, NULL, NULL, NULL));
}

//a whole message of broadwayd's. a window draws no other frame before the last one is answered, and gets no motion either
static void
test_wire_message(const guint8 *data,
                  gsize         length)
{
  const guint8 *op = data + length - TEST_WIRE_ROUNDTRIP_LENGTH;
  guint32 serial;
  guint32 tag;
  gint32 surface;

  if (length < TEST_WIRE_ROUNDTRIP_LENGTH || op[0] != TEST_WIRE_OP_ROUNDTRIP)
    return;

  //a message without the question can have the same byte there, like the number of a surface that is going. what would be
  //the serial is no small step on from the last one then, and 0 is the root's number and no window's
  memcpy(&serial, op + 1, 4);
  serial = GUINT32_FROM_LE(serial);
  surface = op[5] | op[6] << 8;
  if (surface == 0 || serial <= test_wire_serial || serial - test_wire_serial > 0xffff)
    return;

  test_wire_serial = serial;
  test_surface = surface;
  memcpy(&tag, op + 7, 4);
  test_wire_send((const gint32[]) { TEST_WIRE_ROUNDTRIP, 0, 0, test_surface, (gint32) GUINT32_FROM_LE(tag) }, 5);
}

//answers every message that is there whole
static void
test_wire_take(void)
{
  while (test_wire_rest->len >= 2) {
    const guint8 *data = test_wire_rest->data;
    gsize header = 2;
    guint64 length = data[1] & 0x7f;

    //a length that doesn't fit there follows in two or eight bytes
    if (length >= 126) {
      const guint n_length = length == 126 ? 2 : 8;

      header += n_length;
      if (test_wire_rest->len < header)
        break;
      length = 0;
      for (guint i = 0; i < n_length; i++)
        length = length << 8 | data[2 + i];
    }
    if (test_wire_rest->len < header + length)
      break;
    test_wire_message(data + header, length);
    g_byte_array_remove_range(test_wire_rest, 0, (guint) (header + length));
  }
}

static gboolean
test_wire_readable(GSocket     *socket,
                   GIOCondition condition,
                   gpointer     user_data)
{
  static guint8 bytes[65536];
  const gssize n_bytes = g_socket_receive_with_blocking(socket, (char *) bytes, sizeof bytes, FALSE, NULL, NULL);

  (void) condition;
  (void) user_data;

  if (n_bytes > 0)
    g_byte_array_append(test_wire_rest, bytes, (guint) n_bytes);
  test_wire_take();
  return G_SOURCE_CONTINUE;
}

void
test_wire_open(void)
{
  static const char request[] = "GET /socket HTTP/1.1\r\nHost: localhost\r\nUpgrade: websocket\r\n"
                                "Connection: Upgrade\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                                "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: broadway\r\n"
                                "Origin: http://localhost\r\n\r\n";
  g_autoptr(GSocketClient) client = g_socket_client_new();
  g_autofree char *path = g_build_filename(g_getenv("XDG_RUNTIME_DIR"), "http", NULL);
  g_autoptr(GSocketAddress) address = g_unix_socket_address_new(path);
  g_autoptr(GError) error = NULL;
  g_autoptr(GSource) source = NULL;
  char reply[4096] = "";
  gsize n_read = 0;
  char *end = NULL;

  if (test_wire != NULL)
    return;

  test_wire = g_socket_client_connect(client, G_SOCKET_CONNECTABLE(address), NULL, &error);
  g_assert_no_error(error);
  g_assert_true(g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(test_wire)),
                                          request, strlen(request), NULL, NULL, &error));
  while ((end = g_strstr_len(reply, (gssize) n_read, "\r\n\r\n")) == NULL) {
    const gssize n = g_input_stream_read(g_io_stream_get_input_stream(G_IO_STREAM(test_wire)),
                                         reply + n_read, sizeof reply - n_read, NULL, &error);

    g_assert_no_error(error);
    g_assert_cmpint(n, >, 0);
    n_read += (gsize) n;
  }
  g_assert_true(g_str_has_prefix(reply, "HTTP/1.1 101"));

  //the first frame can come right behind it. lost, its question would never be answered, and the window never draw another
  test_wire_rest = g_byte_array_new();
  end += 4;
  g_byte_array_append(test_wire_rest, (const guint8 *) end, (guint) (n_read - (gsize) (end - reply)));
  source = g_socket_create_source(g_socket_connection_get_socket(test_wire), G_IO_IN, NULL);
  g_source_set_callback(source, G_SOURCE_FUNC(test_wire_readable), NULL, NULL);
  g_source_attach(source, NULL);
  test_wire_take();
}

//the time of the event a window is yet to hear, 0 once it has, which is what tells them apart
static guint32 test_awaited;
//how far the times of the events are from the ones they are sent with
static gboolean test_clock_known;
static guint32 test_clock_off;

static gboolean
test_wire_heard(GtkEventControllerLegacy *controller,
                GdkEvent                 *event,
                gpointer                  user_data)
{
  (void) controller;
  (void) user_data;

  //broadwayd sets the browser's clock right by the first event it gets, which here is always the pointer moving
  if (!test_clock_known && test_awaited != 0 && gdk_event_get_event_type(event) == GDK_MOTION_NOTIFY) {
    test_clock_known = TRUE;
    test_clock_off = gdk_event_get_time(event) - test_awaited;
  }
  if (test_clock_known && gdk_event_get_time(event) == test_awaited + test_clock_off) {
    test_awaited = 0;
    return FALSE;
  }

  //GTK makes up a motion where the pointer rests when something moved under it. on Broadway it says that no button is
  //down, which looks like a release that got lost and ends a drag
  return gdk_event_get_event_type(event) == GDK_MOTION_NOTIFY;
}

void
test_wire_watch(GtkWidget *window)
{
  GtkEventController *controller = gtk_event_controller_legacy_new();

  gtk_event_controller_set_propagation_phase(controller, GTK_PHASE_CAPTURE);
  g_signal_connect(controller, "event", G_CALLBACK(test_wire_heard), NULL);
  gtk_widget_add_controller(window, controller);
}

static gboolean
test_wire_give_up(gpointer user_data)
{
  *(gboolean *) user_data = TRUE;
  return G_SOURCE_REMOVE;
}

void
test_wire_send_and_wait(const gint32 *values,
                        guint         n_values)
{
  gboolean late = FALSE;
  const guint id = g_timeout_add_seconds(10, test_wire_give_up, &late);

  test_awaited = (guint32) values[2];
  test_wire_send(values, n_values);
  while (test_awaited != 0 && !late)
    g_main_context_iteration(NULL, TRUE);
  if (late)
    g_error("the window never heard event %d of %d ms", values[0], values[2]);
  g_source_remove(id);
  //whatever it led to that comes later
  while (g_main_context_iteration(NULL, FALSE))
    continue;
}
