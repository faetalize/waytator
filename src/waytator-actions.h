#pragma once

#include <gio/gio.h>

G_BEGIN_DECLS

//custom actions are read from $XDG_CONFIG_HOME/waytator/actions.ini, one group per button. icons are 16x16 svgs under $XDG_CONFIG_HOME/waytator/icons/
#define WAYTATOR_ACTIONS_FILE "waytator/actions.ini"
#define WAYTATOR_ACTIONS_MAX 20
//more buttons than this are split over two rows
#define WAYTATOR_ACTIONS_ROW_MAX 10
#define WAYTATOR_ACTION_DEFAULT_TIMEOUT 10
#define WAYTATOR_ACTION_MAX_TIMEOUT 600

typedef enum {
  WAYTATOR_ACTION_SINK_NULL,
  WAYTATOR_ACTION_SINK_CLIPBOARD,
  WAYTATOR_ACTION_SINK_FILE,
  WAYTATOR_ACTION_SINK_COMMAND,
} WaytatorActionSinkKind;

//where the stdout or stderr of an action goes
typedef struct {
  WaytatorActionSinkKind kind;
  char *path;  //file
  char **argv; //command, its stdin is the output
} WaytatorActionSink;

typedef struct {
  char *name;      //the group name
  char *label;     //tooltip and the body of the notification
  char **argv;     //run with the png on its stdin
  char *icon_path; //relative path of the icon
  char *keybind;   //keybinding
  guint timeout;   //seconds
  gboolean close;  //close the annotator after running the command
  WaytatorActionSink out;
  WaytatorActionSink err;
} WaytatorAction;

typedef void (*WaytatorActionDone)(gboolean success, gpointer user_data);

char *waytator_actions_file_path(void);
//WaytatorAction pointers array, with length upto WAYTATOR_ACTIONS_MAX. a missing file is an empty list, problems are warned about
GPtrArray *waytator_actions_load(void);
WaytatorAction *waytator_action_copy(const WaytatorAction *action);
void waytator_action_free(WaytatorAction *action);
//how many buttons go in the first row, the second row has the rest
guint waytator_actions_first_row_size(guint n);
//runs the action on bytes without blocking, then notify with the label (or the failure)
//the size of the image is given to the command as WAYTATOR_IMAGE_WIDTH and WAYTATOR_IMAGE_HEIGHT
void waytator_actions_run(const WaytatorAction *action,
                          GBytes               *png,
                          int                   width,
                          int                   height,
                          GApplication         *app,
                          WaytatorActionDone    done,
                          gpointer              user_data);

G_END_DECLS
