//a real window on a Broadway display of the test's own, for the tests that need all of one. nothing reaches the
//desktop of whoever runs them: the display, the settings, the trash and the rest of the home folder are in a folder
//that goes away again
#pragma once

#include "broadway-test.h"
#include "waytator-window-private.h"

extern AdwApplication *test_app;

//brings all of that up, runs what add_tests adds, and gives main's result. skips where gtk4-broadwayd isn't installed
int window_test_main(int    argc,
                     char **argv,
                     void (*add_tests)(void));

WaytatorWindow *test_window_open(guint32 pixel);
GdkTexture *test_big_texture(void);
void test_show(WaytatorWindow *window);
WaytatorStroke *test_begin_stroke(WaytatorWindow *window);
void test_click(GtkWidget *button);
void test_turn_dial(WaytatorWindow *window,
                    int             dial,
                    int             steps);
//the window of its own that GTK shows an alert in, NULL without one
GtkWindow *test_find_alert(WaytatorWindow *window);
//goes round the main loop for as long
void test_run_for(guint milliseconds);
