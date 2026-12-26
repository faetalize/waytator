#pragma once

//hears the user's own shortcuts while a recording runs, whichever window has the keyboard, through waytator-shortcut-helper.
//here they are the text the preferences keep, "Super+T: Open terminal", see waytator_keys_parse_with_label. main thread only

#include <gio/gio.h>

G_BEGIN_DECLS

#define WAYTATOR_SHORTCUT_LISTENER_ERROR (waytator_shortcut_listener_error_quark())
GQuark waytator_shortcut_listener_error_quark(void);

//every message is a sentence to show, without a full stop
typedef enum {
  //one shortcut, or all of them, can't be listened for. the message says what to change about it
  WAYTATOR_SHORTCUT_LISTENER_ERROR_UNUSABLE,
  //the password was wrong, the user is no administrator, or nothing on this desktop asks for passwords
  WAYTATOR_SHORTCUT_LISTENER_ERROR_NOT_ALLOWED,
  WAYTATOR_SHORTCUT_LISTENER_ERROR_NO_PKEXEC,
  WAYTATOR_SHORTCUT_LISTENER_ERROR_NO_KEYBOARD,
  //the helper isn't where it was installed
  WAYTATOR_SHORTCUT_LISTENER_ERROR_NO_HELPER,
  //the helper refused what it was asked, or failed
  WAYTATOR_SHORTCUT_LISTENER_ERROR_FAILED,
} WaytatorShortcutListenerError;

typedef struct _WaytatorShortcutListener WaytatorShortcutListener;

//whether a shortcut can be listened for on the keyboard as it is now, for the preferences to tell while it is typed. FALSE
//with WAYTATOR_SHORTCUT_LISTENER_ERROR_UNUSABLE and why: there are no keys in it, it is only modifiers, it is several pressed
//one after the other, the mouse is in it, no key has what it says, it is longer than WAYTATOR_RECORDED_KEYS_MAX_TEXT, or it
//is plain typing, see waytator-shortcut-rules.h. needs a display, and starts and opens nothing
gboolean waytator_shortcut_listener_check(const char *shortcut,
                                          GError    **error);

//whether two shortcuts are the same keys, whatever their labels, for the preferences to refuse the second. FALSE for one that
//isn't a single key with any of Ctrl, Alt, Shift and Super
gboolean waytator_shortcut_listener_is_same(const char *first,
                                            const char *second);

//starts listening for the shortcuts, a list ended by NULL, copied. the ones waytator_shortcut_listener_check wouldn't take
//are left out with a warning, since a layout can have lost a key since they were written, and it fails when none is left.
//asks for the password unless the user may read the keyboards already, and is ready once that is done and the keyboards are
//open. fails with G_IO_ERROR_CANCELLED when the password prompt was dismissed or cancellable was cancelled, which takes the
//prompt off the screen, and with the errors above
void waytator_shortcut_listener_start_async(const char *const  *shortcuts,
                                            GCancellable       *cancellable,
                                            GAsyncReadyCallback callback,
                                            gpointer            user_data);
WaytatorShortcutListener *waytator_shortcut_listener_start_finish(GAsyncResult *result,
                                                                  GError      **error);

//whether the password was asked for. the prompt is told that it is over at the same moment as the helper is started, so it
//can still be on its way off the screen when this one is ready
gboolean waytator_shortcut_listener_was_prompted(const WaytatorShortcutListener *listener);

//stops listening and gives what was pressed since it began, as a list of waytator-recorded-keys.h of the caller's own, never
//NULL: each with the time of its press in g_get_monotonic_time()'s microseconds and the text of its shortcut. it doesn't wait
//for anything, and what was pressed up to this moment is in it. so is what came before the helper ended by itself, if it did:
//the recording is worth more than the rest of them. empty when called again
GArray *waytator_shortcut_listener_stop(WaytatorShortcutListener *listener);
//whether the helper ended by itself before it was stopped, so there may have been more
gboolean waytator_shortcut_listener_broke_off(const WaytatorShortcutListener *listener);
//lets go of it, stopping it first. takes NULL too
void waytator_shortcut_listener_free(WaytatorShortcutListener *listener);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorShortcutListener, waytator_shortcut_listener_free)

G_END_DECLS
