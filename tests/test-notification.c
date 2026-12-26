//what a notification looks like on the bus, with a server for them on a bus of the test's own
#include <gio/gio.h>

#include "waytator-notification.h"

//a server that reads markup would take a file name's & or < for markup and garble or drop the text
static void
test_body_escaped_for_markup(void)
{
  g_autofree char *body = waytator_notification_body_text("Error loading image 'R&D <draft>.png'", TRUE);

  g_assert_cmpstr(body, ==, "Error loading image 'R&amp;D &lt;draft&gt;.png'");
}

//a server that shows the text as it is gets it as it is
static void
test_body_plain_without_markup(void)
{
  g_autofree char *body = waytator_notification_body_text("R&D <draft>.png", FALSE);

  g_assert_cmpstr(body, ==, "R&D <draft>.png");
}

static const char server_interface[] =
  "<node><interface name='org.freedesktop.Notifications'>"
  "<method name='GetCapabilities'><arg type='as' direction='out'/></method>"
  "<method name='Notify'><arg type='s' direction='in'/><arg type='u' direction='in'/><arg type='s' direction='in'/>"
  "<arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='as' direction='in'/>"
  "<arg type='a{sv}' direction='in'/><arg type='i' direction='in'/><arg type='u' direction='out'/></method>"
  "</interface></node>";

//on a thread of its own, since waytator waits for one of its answers
typedef struct {
  GMainContext *context;
  GMainLoop *loop;
  GThread *thread;
  //the parameters of every Notify
  GAsyncQueue *shown;
  gint ready;
} Server;

static void
server_called(GDBusConnection       *connection,
              const char            *sender,
              const char            *path,
              const char            *interface,
              const char            *method,
              GVariant              *parameters,
              GDBusMethodInvocation *invocation,
              gpointer               user_data)
{
  Server *server = user_data;

  (void) connection;
  (void) sender;
  (void) path;
  (void) interface;

  if (g_str_equal(method, "GetCapabilities")) {
    const char *const capabilities[] = { "body", "body-markup", NULL };

    g_dbus_method_invocation_return_value(invocation, g_variant_new("(^as)", capabilities));
    return;
  }

  g_async_queue_push(server->shown, g_variant_ref(parameters));
  g_dbus_method_invocation_return_value(invocation, g_variant_new("(u)", 1));
}

static void
server_named(GDBusConnection *connection,
             const char      *name,
             gpointer         user_data)
{
  Server *server = user_data;

  (void) connection;
  (void) name;

  g_atomic_int_set(&server->ready, 1);
}

static gpointer
server_run(gpointer user_data)
{
  static const GDBusInterfaceVTable functions = { .method_call = server_called };
  Server *server = user_data;
  g_autoptr(GError) error = NULL;
  g_autoptr(GDBusNodeInfo) node = g_dbus_node_info_new_for_xml(server_interface, &error);
  g_autoptr(GDBusConnection) connection = NULL;
  guint name;

  g_assert_no_error(error);
  g_main_context_push_thread_default(server->context);
  connection = g_dbus_connection_new_for_address_sync(g_getenv("DBUS_SESSION_BUS_ADDRESS"),
                                                      G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT
                                                      | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
                                                      NULL, NULL, &error);
  g_assert_no_error(error);
  g_dbus_connection_register_object(connection, "/org/freedesktop/Notifications", node->interfaces[0], &functions, server,
                                    NULL, &error);
  g_assert_no_error(error);
  name = g_bus_own_name_on_connection(connection, "org.freedesktop.Notifications", G_BUS_NAME_OWNER_FLAGS_NONE,
                                      server_named, NULL, server, NULL);
  g_main_loop_run(server->loop);
  g_bus_unown_name(name);
  g_dbus_connection_close_sync(connection, NULL, NULL);
  g_main_context_pop_thread_default(server->context);
  return NULL;
}

//the next notification that is shown, and whether the desktop is told not to keep it
static void
assert_posted(Server     *server,
              const char *summary,
              const char *body,
              gboolean    passing)
{
  const char *shown_summary;
  const char *shown_body;
  g_autoptr(GVariant) hints = NULL;
  g_autoptr(GVariant) shown = NULL;
  gboolean transient = FALSE;

  while ((shown = g_async_queue_try_pop(server->shown)) == NULL)
    g_main_context_iteration(NULL, FALSE);
  g_variant_get(shown, "(&su&s&s&s@as@a{sv}i)", NULL, NULL, NULL, &shown_summary, &shown_body, NULL, &hints, NULL);
  g_assert_cmpstr(shown_summary, ==, summary);
  g_assert_cmpstr(shown_body, ==, body);
  g_assert_cmpint(g_variant_lookup(hints, "transient", "b", &transient), ==, passing);
  g_assert_cmpint(transient, ==, passing);
}

//one for something under way isn't kept to be read later, when it is long done. one for a failure is
static void
test_passing(void)
{
  g_autoptr(GTestDBus) bus = g_test_dbus_new(G_TEST_DBUS_NONE);
  g_autoptr(GApplication) app = g_application_new("dev.faetalize.waytator.test", G_APPLICATION_DEFAULT_FLAGS);
  g_autoptr(GError) error = NULL;
  Server server = { 0 };
  WaytatorNotification *notification;

  g_test_dbus_up(bus);
  server.context = g_main_context_new();
  server.loop = g_main_loop_new(server.context, FALSE);
  server.shown = g_async_queue_new_full((GDestroyNotify) g_variant_unref);
  server.thread = g_thread_new("notifications", server_run, &server);
  while (g_atomic_int_get(&server.ready) == 0)
    g_usleep(1000);

  g_application_register(app, NULL, &error);
  g_assert_no_error(error);
  //or the bus going away at the end would end the test with it
  g_dbus_connection_set_exit_on_close(g_application_get_dbus_connection(app), FALSE);
  notification = waytator_notification_new(app, NULL, NULL, NULL);
  g_assert_nonnull(notification);
  waytator_notification_post(notification, "Saving", "R&D", TRUE);
  assert_posted(&server, "Saving", "R&amp;D", TRUE);
  waytator_notification_post(notification, "Failed", "No room", FALSE);
  assert_posted(&server, "Failed", "No room", FALSE);
  waytator_notification_free(notification);

  g_main_loop_quit(server.loop);
  g_thread_join(server.thread);
  g_main_loop_unref(server.loop);
  g_main_context_unref(server.context);
  g_async_queue_unref(server.shown);
  g_test_dbus_stop(bus);
}

int
main(int   argc,
     char *argv[])
{
  g_test_init(&argc, &argv, NULL);
  //the private bus is the only one there is
  g_setenv("DBUS_SESSION_BUS_ADDRESS", "disabled:", TRUE);
  g_test_add_func("/notification/body-escaped-for-markup", test_body_escaped_for_markup);
  g_test_add_func("/notification/body-plain-without-markup", test_body_plain_without_markup);
  g_test_add_func("/notification/passing", test_passing);
  return g_test_run();
}
