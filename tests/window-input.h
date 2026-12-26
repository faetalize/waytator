//real events for a window on the tests' own Broadway display: the test speaks to broadwayd the way a browser showing the
//window would, so they go through GTK's own gestures and key controllers. needs what window-test.h brings up
#pragma once

#include <gtk/gtk.h>

//the first bytes of a message from a browser, as gdk/broadway/broadway-protocol.h has them
enum {
  TEST_WIRE_ENTER = 0,
  TEST_WIRE_LEAVE = 1,
  TEST_WIRE_MOVE = 2,
  TEST_WIRE_PRESS = 3,
  TEST_WIRE_RELEASE = 4,
  TEST_WIRE_TOUCH = 5,
  TEST_WIRE_SCROLL = 6,
  TEST_WIRE_KEY_PRESS = 7,
  TEST_WIRE_KEY_RELEASE = 8,
  TEST_WIRE_ROUNDTRIP = 14,
};

//the surface that drew last. broadwayd counts them up, and a window isn't told its own
extern gint32 test_surface;
//the clock of the browser, in milliseconds
extern gint32 test_clock;

//connects to broadwayd, once however often it is called
void test_wire_open(void);
//one message: its first byte from above, a serial that is filled in, the time, and what that message has after those
void test_wire_send(const gint32 *values,
                    guint         n_values);
//listens for what window hears, for the one below. for as long as the window lasts
void test_wire_watch(GtkWidget *window);
//the same as test_wire_send, and goes round the main loop until a window that is watched has heard that very event. a window
//gets others too, like becoming the active one, whenever broadwayd has them, and those don't count. fails when it doesn't come
void test_wire_send_and_wait(const gint32 *values,
                             guint         n_values);
