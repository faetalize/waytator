#pragma once

#include "waytator-canvas-view.h"
#include "waytator-color.h"
#include "waytator-countdown.h"
#include "waytator-document.h"
#include "waytator-last-tool.h"
#include "waytator-palm-rejection.h"
#include "waytator-paste-key.h"
#include "waytator-pen-eraser.h"
#include "waytator-select.h"
#include "waytator-settings.h"
#include "waytator-types.h"
#include "waytator-video-annotate.h"
#include "waytator-video-copy.h"
#include "waytator-window.h"

//a shortcut on the right mouse button, as the settings file keeps it
#define WAYTATOR_SHORTCUT_RIGHT_CLICK "right-click"

static inline void
waytator_widget_set_class(GtkWidget  *widget,
                          const char *name,
                          gboolean    set)
{
  if (set)
    gtk_widget_add_css_class(widget, name);
  else
    gtk_widget_remove_css_class(widget, name);
}

//how far the floating controls have folded to fit the window, see waytator-chrome-layout.c
typedef enum {
  WAYTATOR_ZOOM_FULL,
  WAYTATOR_ZOOM_CHIP,
  //in the main menu, with a readout over the image while zooming
  WAYTATOR_ZOOM_MENU,
} WaytatorZoomFold;

typedef struct {
  //Open, capture and the delay as one menu button
  gboolean open_menu;
  gboolean title;
  WaytatorZoomFold zoom;
  gboolean save;
  gboolean keep_open;
  gboolean trash;
  //the Actions button beside Copy
  gboolean actions;
  gboolean tight;
} WaytatorChromeFolds;

//natural widths of the bars for each way of folding them, -1 until measured
typedef struct {
  //indexed by tight, open_menu, save, keep_open, trash and actions as bits
  int start[64];
  int end[64];
  int zoom[3];
  //the tools and the options above them, at the normal spacing
  int dock;
  //the title pill without the gaps either side of it
  int title;
} WaytatorChromeWidths;

struct _WaytatorWindow {
  AdwApplicationWindow parent_instance;

  GtkStack *canvas_stack;
  WaytatorCanvasView *canvas_view;
  GtkWidget *empty_page;
  GtkWidget *canvas_surface;
  GtkPicture *picture;
  GtkDrawingArea *drawing_area;
  GtkGesture *touch_pan_gesture;
  //the pan drag over the whole canvas view, around the image too
  GtkGesture *view_pan_gesture;
  GtkGesture *crop_gesture;
  GtkGesture *draw_gesture;
  GtkGesture *select_gesture;
  //over the viewport, see waytator-canvas-select.c: the selected stroke's box and handles, and its buttons
  GtkWidget *selection_area;
  GtkWidget *selection_actions;
  GtkWidget *selection_edit_button;
  GtkWidget *selection_delete_button;
  GtkGesture *zoom_gesture;
  GtkEventController *touch_legacy_controller;
  GtkFixed *ocr_overlay;
  AdwBottomSheet *ocr_panel_bottom_sheet;
  //wraps the template's content, for captures that skip the editor to say where they went
  AdwToastOverlay *toast_overlay;
  //across the top, once a newer waytator was installed while this one runs
  AdwBanner *out_of_date_banner;
  GtkWidget *ocr_panel;
  GtkWidget *ocr_panel_toggle_container;
  GtkToggleButton *ocr_panel_toggle_button;
  GtkButton *ocr_panel_close_button;
  GtkStack *ocr_panel_stack;
  GtkStackSwitcher *ocr_panel_tabs;
  GtkScrolledWindow *ocr_selected_page;
  GtkScrolledWindow *ocr_all_page;
  GtkTextView *ocr_selected_text_view;
  GtkTextView *ocr_all_text_view;
  GtkWidget *start_actions;
  GtkWidget *end_actions;
  GtkWidget *top_bar;
  GtkWidget *bottom_bar;
  GtkWidget *dock_box;
  GtkWidget *options_row;
  GtkWidget *chrome_watcher;
  GtkWidget *open_label_button;
  GtkMenuButton *open_menu_button;
  GtkWidget *open_separator;
  GtkWidget *crop_actions;
  GtkWidget *zoom_out_button;
  GtkWidget *zoom_in_button;
  GtkRevealer *zoom_drawer;
  GtkToggleButton *zoom_drawer_button;
  GtkWidget *zoom_drawer_fit_button;
  GtkLabel *zoom_menu_label;
  GtkWidget *zoom_menu_fit_button;
  GtkWidget *zoom_menu_row;
  GtkLabel *zoom_osd;
  GMenu *app_menu;
  char *app_menu_key;
  //how many times the row with the zoom controls went into that menu
  guint zoom_menu_rows;
  GtkWidget *start_window_controls_pill;
  GtkWindowControls *start_window_controls;
  GListModel *start_window_controls_children;
  GtkWidget *open_actions;
  GtkButton *capture_button;
  GtkButton *record_button;
  GtkImage *record_icon;
  GtkLabel *record_time;
  guint record_tick_id;
  GtkLabel *capture_area_hint;
  GtkLabel *open_hint;
  GtkWidget *file_group;
  GtkMenuButton *file_button;
  GtkLabel *file_label;
  GtkLabel *zoom_label;
  GtkWidget *tool_group;
  GtkToggleButton *pan_tool_button;
  GtkToggleButton *select_tool_button;
  GtkToggleButton *crop_tool_button;
  GtkToggleButton *brush_tool_button;
  GtkToggleButton *highlighter_tool_button;
  GtkToggleButton *eraser_tool_button;
  GtkMenuButton *shapes_tool_button;
  GtkPopover *shapes_popover;
  GtkToggleButton *rectangle_tool_button;
  GtkToggleButton *circle_tool_button;
  GtkToggleButton *line_tool_button;
  GtkToggleButton *arrow_tool_button;
  GtkToggleButton *ocr_tool_button;
  GtkToggleButton *text_tool_button;
  GtkToggleButton *blur_tool_button;
  GtkToggleButton *color_tool_button;
  //for videos only, NULL until one is annotated
  GtkToggleButton *keys_tool_button;
  GtkButton *rotate_counter_clockwise_button;
  GtkButton *flip_horizontal_button;
  GtkButton *flip_vertical_button;
  GtkWidget *history_actions;
  GtkButton *undo_button;
  GtkButton *redo_button;
  GtkWidget *document_actions;
  GtkMenuButton *save_button;
  GtkButton *save_as_button;
  GMenu *save_menu;
  //Screenshot and Record in the folded menu, with Stop recording in Record's place while one is under way
  GMenu *capture_menu;
  char *save_menu_key;
  GtkStack *save_icon_stack;
  GtkImage *save_default_icon;
  GtkImage *save_working_icon;
  GtkImage *save_success_icon;
  GtkButton *copy_button;
  GtkButton *copy_keep_open_button;
  GtkButton *trash_button;
  GtkMenuButton *actions_button;
  //custom buttons from actions.ini, WaytatorAction pointers
  GPtrArray *actions;
  gint64 actions_stamp;
  guint actions_generation;
  //keeps the size of the Actions popover in step with the window while it is open
  guint actions_tick_id;
  GtkMenuButton *app_menu_button;
  GtkWindowControls *end_window_controls;
  GListModel *end_window_controls_children;
  GtkStack *copy_icon_stack;
  GtkImage *copy_default_icon;
  GtkImage *copy_success_icon;
  GtkStack *copy_keep_open_icon_stack;
  GtkImage *copy_keep_open_default_icon;
  GtkImage *copy_keep_open_success_icon;
  GtkWidget *zoom_group;
  GtkButton *fit_zoom_button;
  GtkWidget *settings_group;
  //the stroke's pinned colors on the toolbar, see waytator-window-palette.c: at most four, or all of them once the
  //chevron after them is clicked, on a rail when the window has no room for them all
  GtkWidget *palette_box;
  GtkWidget *palette_fade;
  GtkScrolledWindow *palette_rail;
  GtkWidget *palette_row;
  GtkWidget *palette_buttons[WAYTATOR_MAX_PALETTE_COLORS];
  GtkWidget *palette_swatches[WAYTATOR_MAX_PALETTE_COLORS];
  GtkWidget *palette_hints[WAYTATOR_MAX_PALETTE_COLORS];
  guint palette_built;
  GtkWidget *palette_expand;
  GtkWidget *palette_custom;
  GtkWidget *palette_custom_swatch;
  //all of them showing rather than the first four, kept like the size slider's drawer
  gboolean palette_expanded;
  //the rail's width, and the width it is gliding to
  double palette_width;
  double palette_width_to;
  AdwAnimation *palette_width_glide;
  AdwAnimation *palette_scroll_glide;
  //the whole circle the rail is gliding to put first, while it is
  int palette_first;
  double palette_wheel_rest;
  GtkColorDialogButton *fill_color_button;
  GtkRevealer *size_drawer;
  GtkScale *width_scale;
  GtkWidget *size_presets;
  GtkWidget *size_preset_buttons[WAYTATOR_N_SIZE_PRESETS];
  GtkWidget *size_readout;
  GtkWidget *size_value_box;
  GtkStack *size_value_stack;
  GtkLabel *size_value_label;
  GtkText *size_value_entry;
  GtkToggleButton *size_drawer_button;
  GtkWidget *size_focus_before;
  GtkSpinButton *text_size_spin;
  GtkDropDown *blur_type_dropdown;
  //the Color tool's options, built in waytator-window-color.c: tabs and buttons on top, the ruler that slides in
  //when there is something to set, and the tab's own row of dials, looks or effects
  GtkWidget *color_panel;
  GtkToggleButton *color_tabs[3];
  GtkWidget *color_compare_button;
  GtkWidget *color_compare_hint;
  GtkRevealer *color_ruler_revealer;
  GtkWidget *color_ruler;
  GtkStack *color_pages;
  //Auto first, then one per dial
  GtkWidget *color_dials[WAYTATOR_COLOR_N_SLIDERS + 1];
  GtkScrolledWindow *color_looks_scroller;
  GtkWidget *color_looks_back;
  GtkWidget *color_looks_forward;
  GtkWidget *color_look_buttons[WAYTATOR_COLOR_N_LOOKS];
  GtkWidget *color_look_pictures[WAYTATOR_COLOR_N_LOOKS];
  GtkWidget *color_effect_buttons[WAYTATOR_COLOR_N_EFFECTS];
  //slides the looks along for the arrows at their ends
  AdwAnimation *color_looks_glide;
  GtkCssProvider *window_css_provider;
  GtkCssProvider *widget_css_provider;
  char *shortcut_accels[WAYTATOR_N_SHORTCUTS];
  char *shortcut_overrides[WAYTATOR_N_SHORTCUTS];
  AdwActionRow *shortcut_rows[WAYTATOR_N_SHORTCUTS];
  GtkWidget *shortcut_capture_button;
  AdwPreferencesGroup *palette_group;
  GtkWidget *palette_add_button;
  //Preferences' General row that leads to the pinned colors, and its dots
  GtkWidget *palette_summary_row;
  GtkWidget *palette_summary_dots;
  GtkWidget *tool_shortcut_hints[WAYTATOR_N_TOOLS];

  GFile *current_file;
  char *source_name;
  GdkTexture *texture;
  cairo_surface_t *image_surface;
  WaytatorDocument *document;
  //what the Color tool is set to. it shows on the image through color_preview until it is applied, which happens
  //on Apply, on leaving the tool, and before a copy, a save, a turn or a flip
  WaytatorColorEdit color_edit;
  WaytatorColorPreview *color_preview;
  //the tab showing, the dial on the ruler, and the effect on the ruler in the Effects tab or -1
  int color_tab;
  int color_dial;
  int color_effect;
  //Auto's matrix for this image, worked out the first time Auto is switched on
  WaytatorColorMatrix color_auto_matrix;
  gboolean color_auto_ready;
  //held down to see the image as it was
  gboolean color_comparing;
  //the key holding it down, 0 when no key is
  guint color_compare_keycode;
  //a small copy of the image for the looks' pictures, and the edit they were last made for
  cairo_surface_t *color_thumb;
  WaytatorColorEdit color_thumbs_edit;
  guint color_thumbs_id;
  WaytatorStroke *current_stroke;
  //what the select tool has picked. it lives in the document's list, so it is dropped whenever that is swapped
  WaytatorStroke *selected_stroke;
  //while a drag has hold of the selected stroke: the stroke as it was when the drag began, what the drag took
  //hold of, where on the image it began and where in the viewport
  WaytatorStroke *select_original;
  WaytatorHandle select_handle;
  double select_start_x;
  double select_start_y;
  double select_press_x;
  double select_press_y;
  gboolean select_moved;
  //the last click that picked a stroke without moving it, for telling a double click on a text
  WaytatorStroke *select_click_stroke;
  guint32 select_click_time;
  double zoom;
  gboolean fit_mode;
  //a freshly opened image follows the window, no larger than its own size, until its zoom settles
  gboolean opening_zoom;
  WaytatorTool active_tool;
  gboolean drawing;
  guint copy_feedback_timeout_id;
  guint save_spinner_timeout_id;
  guint save_feedback_timeout_id;
  gint64 save_feedback_started_at;
  gboolean copy_in_progress;
  gboolean auto_copy_pending;
  gboolean close_after_copy;
  gboolean close_copy_pending;
  gboolean save_in_progress;
  gboolean never_saved;
  gboolean from_capture;
  //set in dispose, for callbacks that hold a reference past it
  gboolean disposed;
  //the close question was answered with Discard, so the next close goes through
  gboolean close_confirmed;
  WaytatorPasteKey paste_key;
  //a fresh capture is still being written to the screenshot folder
  gboolean capture_storing;
  //counts the images this window has shown, so late news about an old one can be told apart
  guint image_serial;
  GFile *adopt_file;
  //where the first save of a piped image goes, from --save-path. kept until that save is over, then the saved file is
  //the open one, or after a failure the next save asks
  GFile *save_target;
  //adopt_file is an empty one made to claim a name in the screenshot folder
  gboolean adopt_file_reserved;
  WaytatorSettings settings;
  WaytatorCaptureMode capture_mode;
  //whether the capture under way hides waytator, it starts out as the preference and the box on the
  //overlay changes only this
  gboolean capture_hide;
  gboolean capture_in_progress;
  gboolean capture_window_was_visible;
  gboolean capture_retake;
  GPtrArray *capture_hidden_windows;
  char *capture_output_name;
  guint capture_delay_id;
  //a delay someone asked for, counting down on screen
  WaytatorCountdown *capture_countdown;
  //taken before this window was built, the command line starts it while the window is still being put together
  WaytatorCaptureEarly *capture_early;
  WaytatorAfterSave after_save;
  char *saved_path;
  guint ocr_generation;
  gboolean ocr_running;
  double last_draw_x;
  double last_draw_y;
  //the stylus pressure of the pen stroke being drawn, negative when the stroke doesn't follow pressure: another
  //tool, or a device without it
  double draw_pressure;
  double drag_start_offset_x;
  double drag_start_offset_y;
  double pinch_start_zoom;
  double pinch_anchor_rel_x;
  double pinch_anchor_rel_y;
  double crop_start_x;
  double crop_start_y;
  double crop_end_x;
  double crop_end_y;

  double pointer_x;
  double pointer_y;
  //where the pointer is over the viewport. not over the image, which moves under it as it zooms and scrolls
  double pointer_viewport_x;
  double pointer_viewport_y;
  gboolean pointer_over_canvas;
  gboolean pointer_in;
  WaytatorWindowBackgroundMode window_background_mode;
  WaytatorChromeFolds folds;
  int chrome_width;
  WaytatorChromeWidths chrome_widths;
  gboolean chrome_widths_stale;
  guint chrome_layout_id;
  guint zoom_osd_timeout_id;

  gboolean updating_ui;
  gboolean size_drawer_open;
  gboolean size_editing;
  gboolean size_scrubbing;
  double size_scrub_start;
  gboolean interaction_has_undo_step;
  gboolean blur_commit_warning_accepted;
  gboolean blur_commit_warning_showing;
  GdkEventSequence *active_touch_draw_sequence;
  GdkEventSequence *cancelled_touch_draw_sequence;
  GHashTable *active_touch_sequences;
  GHashTable *touch_tap_points;
  gboolean touch_tap_candidate;
  gboolean touch_tap_cancelled;
  guint touch_tap_max_points;
  gint64 touch_tap_started_at;
  gboolean close_on_copy;
  int close_on_copy_override;
  GdkModifierType angle_snap_modifiers;
  gboolean allow_highlighter_overlap;
  gboolean auto_copy_latest_change;
  //a new window starts with the tool and tool settings the last one closed with
  gboolean remember_last_tool;
  double window_background_opacity;
  GdkRGBA default_highlighter_color;
  GdkRGBA default_fill_color;
  GdkRGBA palette_colors[WAYTATOR_MAX_PALETTE_COLORS];
  guint n_palette_colors;
  double tool_widths[WAYTATOR_N_TOOLS];
  GdkRGBA tool_colors[WAYTATOR_N_TOOLS];
  GdkRGBA tool_fill_colors[WAYTATOR_N_TOOLS];
  int blur_type;
  WaytatorEraserStyle eraser_style;
  WaytatorPenEraser pen_eraser;
  //touches on the image are ignored while a pen is near, see waytator-palm-rejection.c
  WaytatorPalmRejection palm_rejection;
  //the small gray dot a pen shows for a tool that starts at an exact point, made when first needed
  GdkCursor *pen_dot_cursor;
  //kept from every pointer event, for keeping GTK's layout motion away while the pen is in use
  WaytatorPenInput last_pointer_input;
  //the pen picked the tool, not a hand on the toolbar
  gboolean pen_eraser_switching;
  GPtrArray *ocr_lines;
  WaytatorOcrLine *selected_ocr_line;
  char *ocr_all_text;

  //takes the canvas' place while a video is open, see waytator-window-video.c
  GtkWidget *video_editor;
  //the video on its way is to be copied as soon as it is open
  gboolean copy_once_open;
  //the tools and their options are with the video editor, see waytator-window-video-tools.c. which tool is active and how
  //each draws is a video's then, and other_tools has an image's. it is the other way round once they are back
  gboolean tools_lent;
  WaytatorLastTool other_tools;
  //set while one takes the other's place, which picks a tool without anyone having picked one
  gboolean swapping_tools;
  //what the options were last seen to show
  WaytatorVideoAnnotateStyle shown_options;
};

GPtrArray *waytator_window_strokes(WaytatorWindow *self);
void waytator_window_show_error(WaytatorWindow *self,
                                const char     *message);
gboolean waytator_window_error_is_user_dismissed(const GError *error);
void waytator_window_begin_save_feedback(WaytatorWindow *self);
void waytator_window_finish_save_feedback(WaytatorWindow *self);
void waytator_window_store_capture(WaytatorWindow *self,
                                   GdkTexture     *texture,
                                   const char     *name);
gboolean waytator_window_save_to_file(WaytatorWindow *self,
                                      GFile          *file);

void waytator_window_setup_video(WaytatorWindow *self);
gboolean waytator_window_is_video(WaytatorWindow *self);
GFile *waytator_window_get_shown_file(WaytatorWindow *self);
void waytator_window_sync_video_state(WaytatorWindow *self);
void waytator_window_update_video_history_buttons(WaytatorWindow *self);
void waytator_window_video_undo(WaytatorWindow *self,
                                gboolean        redo);
gboolean waytator_window_video_handle_key(WaytatorWindow *self,
                                          guint           keyval,
                                          GdkModifierType state);
gboolean waytator_window_open_video(WaytatorWindow *self,
                                    GFile          *file);
gboolean waytator_window_video_close_request(WaytatorWindow *self);
void waytator_window_update_video_save_menu(WaytatorWindow *self);
void waytator_window_update_video_save_controls(WaytatorWindow *self);
void waytator_window_video_save(WaytatorWindow          *self,
                                WaytatorVideoSaveRequest request);
AdwPreferencesPage *waytator_window_new_videos_page(WaytatorWindow *self);
//the shortcuts that go on recordings and whether they do, for the page about recordings
AdwPreferencesGroup *waytator_window_new_recorded_shortcuts_group(WaytatorWindow *self);

//the tools on a video, see waytator-window-video-tools.c
void waytator_window_setup_video_tools(WaytatorWindow *self);
//into the image editor again, set the way they were for the image. does nothing when they never left
void waytator_window_take_back_tools(WaytatorWindow *self);
//begins annotating with a tool, unless videos don't have it or can't be annotated right now
void waytator_window_pick_video_tool(WaytatorWindow *self,
                                     WaytatorTool    tool);
//active_tool is another one now, or how it draws
void waytator_window_tool_changed(WaytatorWindow *self);
//the preferences for the pointer and the pen
void waytator_window_update_video_input(WaytatorWindow *self);
//whose options are shown, and what they say: the selected object's on a video, or else the active tool's. everything
//that shows or changes them asks here
void waytator_window_get_options(WaytatorWindow             *self,
                                 WaytatorVideoAnnotateStyle *options);
//changes the fields picked of whatever they belong to. more_to_come for a slider, see waytator_video_editor_restyle
void waytator_window_change_options(WaytatorWindow                   *self,
                                    const WaytatorVideoAnnotateStyle *options,
                                    WaytatorVideoAnnotateField        fields,
                                    gboolean                          more_to_come);
//brings the controls up to date with them
void waytator_window_show_options(WaytatorWindow *self);
//gives the keyboard back to the image or the video
void waytator_window_focus_picture(WaytatorWindow *self);
//what tools draw with before anything else is picked, WAYTATOR_N_TOOLS of each
void waytator_window_default_tool_colors(WaytatorWindow *self,
                                         gboolean        on_video,
                                         GdkRGBA        *colors,
                                         GdkRGBA        *fill_colors);
void waytator_window_update_ocr_overlay(WaytatorWindow *self);
void waytator_window_maybe_start_ocr(WaytatorWindow *self);
void waytator_window_update_ocr_panel(WaytatorWindow *self);
void waytator_window_reset_save_button(WaytatorWindow *self);
void waytator_window_update_save_menu(WaytatorWindow *self);
void waytator_window_update_copy_controls(WaytatorWindow *self);
gboolean waytator_window_closes_on_copy(WaytatorWindow *self);
void waytator_window_setup_chrome_layout(WaytatorWindow *self);
void waytator_window_queue_chrome_layout(WaytatorWindow *self);
//custom actions, waytator-window-actions.c
void waytator_window_install_actions_action(GtkWidgetClass *widget_class);
void waytator_window_setup_actions(WaytatorWindow *self);
void waytator_window_refresh_actions(WaytatorWindow *self);
void waytator_window_update_actions_button(WaytatorWindow *self);
void waytator_window_append_actions_menu(WaytatorWindow *self, GMenu *menu);
gboolean waytator_window_actions_handle_key(WaytatorWindow *self, guint keyval, GdkModifierType state);
//whether a shortcut or a fixed key already has the accelerator
gboolean waytator_window_accel_taken(WaytatorWindow *self, const char *accelerator);
void waytator_window_update_chrome_layout(WaytatorWindow *self);
void waytator_window_flash_zoom_readout(WaytatorWindow *self);
void waytator_window_update_history_buttons(WaytatorWindow *self);
//something to redo, which the Color tool's sliders off 0 leave nothing of, as any new change does
gboolean waytator_window_can_redo(WaytatorWindow *self);
void waytator_window_clear_history(WaytatorWindow *self);
void waytator_window_record_undo_step(WaytatorWindow *self);
void waytator_window_maybe_auto_copy_latest_change(WaytatorWindow *self);
void waytator_window_trigger_copy(WaytatorWindow *self);
gboolean waytator_window_shortcut_is_active(WaytatorWindow  *self,
                                            WaytatorShortcut shortcut);
const char *waytator_window_shortcut_accel(WaytatorWindow  *self,
                                           WaytatorShortcut shortcut);
void waytator_window_activate_shortcut(WaytatorWindow  *self,
                                       WaytatorShortcut shortcut);
//a key by its keycode, or a right click or tablet button by its accelerator, let go of: ends the shortcuts that act
//while held
void waytator_window_release_shortcut(WaytatorWindow *self,
                                      guint           keycode,
                                      const char     *accelerator);
const char *waytator_window_shortcut_title(WaytatorShortcut shortcut);
gboolean waytator_window_capture_tablet_button(WaytatorWindow *self,
                                               guint           button);
int waytator_window_shortcut_conflict(WaytatorWindow  *self,
                                      WaytatorShortcut shortcut,
                                      gboolean         with_overrides);
//NULL for one the window has no button for
GtkToggleButton *waytator_window_tool_button(WaytatorWindow *self,
                                             WaytatorTool    tool);
void waytator_window_connect_tool_toggle(WaytatorWindow  *self,
                                         GtkToggleButton *button);
void waytator_window_select_tool(WaytatorWindow *self,
                                 WaytatorTool    tool);
void waytator_window_step_tool_size(WaytatorWindow *self,
                                    int             direction);
//moving the shown image's file to the trash, see waytator-window-trash.c
#define WAYTATOR_TRASH_ACTION "win.move-to-trash"
void waytator_window_install_trash_action(GtkWidgetClass *widget_class);
void waytator_window_update_trash_action(WaytatorWindow *self);
//the toolbar's pinned colors, see waytator-window-palette.c
void waytator_window_install_palette_actions(GtkWidgetClass *widget_class);
void waytator_window_setup_palette(WaytatorWindow *self);
void waytator_window_palette_dispose(WaytatorWindow *self);
//after the pinned colors changed, how many or which
void waytator_window_palette_rebuild(WaytatorWindow *self);
//which circle has the ring, after the tool or its color changed
void waytator_window_palette_sync(WaytatorWindow *self);
//as many circles as fit beside the rest, see waytator-chrome-layout.c. TRUE when the width changed
gboolean waytator_window_palette_fit(WaytatorWindow *self);
//the tools the pinned colors are for
gboolean waytator_tool_has_stroke_color(WaytatorTool tool);
//the drawing tools, which all draw with the same one. a text on a video isn't among them, there it is a caption that is
//read on its plate
gboolean waytator_tool_shares_color(WaytatorTool tool,
                                    gboolean     on_video);
//one color for the tools sharing it, and one fill, after a remembered tool brought back one each
void waytator_window_share_tool_colors(WaytatorWindow *self);
//the tool in use draws with this color from now on
void waytator_window_set_stroke_color(WaytatorWindow *self,
                                      const GdkRGBA  *color);
//the same as the settings file writes them, eight bits a channel, alpha left out: the built-in colors aren't whole
//steps of it
gboolean waytator_window_same_color(const GdkRGBA *left,
                                    const GdkRGBA *right);
//after a pinned color was added or taken away: saved, and the toolbar and every window show it
void waytator_window_palette_count_changed(WaytatorWindow *self);
//a pinned color changed: the tools drawing with it follow, the toolbar and Preferences show it, and it is saved
void waytator_window_change_pinned_color(WaytatorWindow *self,
                                         guint           index,
                                         const GdkRGBA  *color);
//what GTK's color picker gave, for pinned color index or for the color in use when it is -1. was is what that color
//was when the picker opened
void waytator_window_take_picked_color(WaytatorWindow *self,
                                       int             index,
                                       const GdkRGBA  *was,
                                       const GdkRGBA  *picked);
//a new pinned color at the end, FALSE when all of them are taken
gboolean waytator_window_pin_color(WaytatorWindow *self,
                                   const GdkRGBA  *color);
//Preferences open at the Shortcuts page's pinned colors, which light up for a moment
void waytator_window_show_pinned_colors(WaytatorWindow *self);
//Preferences' General row and the Shortcuts page's list, after the pinned colors changed
void waytator_window_update_palette_preferences(WaytatorWindow *self);
//the color drawing tools start with: the first pinned one
void waytator_window_first_pinned_color(WaytatorWindow *self,
                                        GdkRGBA        *color);
void waytator_window_apply_palette_color(WaytatorWindow *self,
                                         guint           index);
void waytator_window_setup_tool_shortcut_hints(WaytatorWindow *self);
void waytator_window_update_tool_shortcut_hints(WaytatorWindow *self);
void waytator_window_restore_strokes(WaytatorWindow *self,
                                     GPtrArray      *strokes);
//the image takes the place of the one it was made from, the strokes stay as they are
void waytator_window_commit_transformed_surface(WaytatorWindow  *self,
                                                cairo_surface_t *surface);

//the Color tool, see waytator-window-color.c
void waytator_window_install_color_actions(GtkWidgetClass *widget_class);
void waytator_window_setup_color(WaytatorWindow *self);
//whether anything is set, shown on the image but not yet part of it
gboolean waytator_window_color_pending(WaytatorWindow *self);
//makes what is set part of the image as one undo step, nothing when nothing is
void waytator_window_apply_color(WaytatorWindow *self);
//puts everything back and the image as it is, TRUE when something was set
gboolean waytator_window_reset_color(WaytatorWindow *self);
//after color_edit changed: the image, the controls and the history buttons follow it
void waytator_window_color_edit_changed(WaytatorWindow *self);
//the image was swapped for another, or for the same with a change made: nothing set carries over to it
void waytator_window_color_image_changed(WaytatorWindow *self);
//TRUE shows the image as it was while held
void waytator_window_color_compare(WaytatorWindow *self,
                                   gboolean        comparing);
void waytator_window_color_dispose(WaytatorWindow *self);

gboolean waytator_window_get_image_point(WaytatorWindow *self,
                                         double          widget_x,
                                         double          widget_y,
                                         gboolean        clamp_to_image,
                                         double         *image_x,
                                         double         *image_y);
void waytator_window_get_zoom_anchor(WaytatorWindow *self,
                                    double         *x,
                                    double         *y);
void waytator_window_get_viewport_center(WaytatorWindow *self,
                                         double         *x,
                                         double         *y);
double waytator_window_get_effective_zoom(WaytatorWindow *self);
void waytator_window_apply_zoom_mode(WaytatorWindow *self);
void waytator_window_update_zoom_label(WaytatorWindow *self);
void waytator_window_refresh_document_state(WaytatorWindow *self);
void waytator_window_apply_crop(WaytatorWindow *self,
                                int             left,
                                int             top,
                                int             width,
                                int             height);
void waytator_window_queue_opening_zoom(WaytatorWindow *self);
void waytator_window_toggle_fit(WaytatorWindow *self);
void waytator_window_settle_opening_zoom(WaytatorWindow *self);
void waytator_window_zoom_about(WaytatorWindow *self,
                               double          zoom,
                               double          rel_x,
                               double          rel_y,
                               double          viewport_x,
                               double          viewport_y);
void waytator_window_set_zoom_at(WaytatorWindow *self,
                                 double          zoom,
                                 double          viewport_x,
                                 double          viewport_y);
void waytator_window_update_size_controls(WaytatorWindow *self);
void waytator_window_save_preferences(WaytatorWindow *self);
void waytator_window_update_tool_ui(WaytatorWindow *self);
void waytator_window_sync_state(WaytatorWindow *self);
void waytator_window_install_history_actions(GtkWidgetClass *widget_class);
void waytator_window_setup_tool_signals(WaytatorWindow *self);
void waytator_window_install_canvas_actions(GtkWidgetClass *widget_class);
void waytator_window_setup_controllers(WaytatorWindow *self);
void waytator_window_setup_signals(WaytatorWindow *self);
gboolean waytator_window_event_is_touch(GtkEventController *controller);
gboolean waytator_window_canvas_touch_begin(WaytatorWindow *self,
                                            gconstpointer   sequence,
                                            gint64          now);
void waytator_window_call_off_touches(WaytatorWindow *self);
//calls off a drag that is under way the way Escape does, TRUE when there was one
gboolean waytator_window_cancel_current_interaction(WaytatorWindow *self);
gboolean waytator_window_snap_modifier_active(GtkGestureDrag *gesture,
                                              WaytatorWindow *self);
void waytator_window_record_interaction_undo_step(WaytatorWindow *self);
//a popover with an entry in it, pointing at a place on the image
GtkWidget *waytator_window_new_text_popover(WaytatorWindow *self,
                                            double          image_x,
                                            double          image_y,
                                            GtkWidget     **entry);
void waytator_window_setup_selection(WaytatorWindow *self);
void waytator_window_update_selection(WaytatorWindow *self);
//TRUE when there was something selected
gboolean waytator_window_clear_selection(WaytatorWindow *self);
gboolean waytator_window_delete_selection(WaytatorWindow *self);
gboolean waytator_window_cancel_selection_drag(WaytatorWindow *self);
//whether the pointer last over the window was a pen, either end of it, rather than a mouse
gboolean waytator_window_pointer_is_pen(WaytatorWindow *self);
//whether the tool's preview shows under the pointer, see waytator-tool-behaviour.c
gboolean waytator_window_shows_preview(WaytatorWindow *self);
//the image's cursor, for the tool and the pointer in use
void waytator_window_update_canvas_cursor(WaytatorWindow *self);
//how far the eraser reaches from its centre, in image pixels, with the pen's pressure while erasing with one
double waytator_window_eraser_radius(WaytatorWindow *self);
//whether the canvas view's point is on the buttons beside the selected stroke
gboolean waytator_window_selection_actions_at(WaytatorWindow *self,
                                              double          viewport_x,
                                              double          viewport_y);
//where the selected stroke is in the document's list, -1 with nothing selected. the list is swapped for a copy by
//undo and redo, the same place in the new one is the same stroke as long as none was added or removed
int waytator_window_get_selection_index(WaytatorWindow *self);
void waytator_window_set_selection_index(WaytatorWindow *self,
                                         int             index);
void waytator_window_update_select_cursor(WaytatorWindow *self,
                                          double          viewport_x,
                                          double          viewport_y);
void waytator_window_drawing_area_draw(GtkDrawingArea *area,
                                       cairo_t        *cr,
                                       int             width,
                                       int             height,
                                       gpointer        user_data);
