#pragma once

#include <gtk/gtk.h>

#include "waytator-video-edit.h"

G_BEGIN_DECLS

//where the rails get their pictures and sound from, so the timeline needs nothing but these
typedef struct {
  //the thumbnail of a source frame, or of the closest frame before it that has one. NULL when none does
  //yet, shown_frame says which frame it really is. the caller owns the reference
  GdkTexture *(*thumbnail)(gpointer data,
                           guint    frame,
                           guint   *shown_frame);
  //which source frames are on screen, every step-th one from first to last, so they get made
  void (*request_thumbnails)(gpointer data,
                             guint    first,
                             guint    last,
                             guint    step);
  //the lowest and highest sample in n equal parts of a stretch of the source, FALSE when there is no sound
  gboolean (*peaks)(gpointer data,
                    gint64   source_start,
                    gint64   source_end,
                    guint    n,
                    float   *minimum,
                    float   *maximum);
} WaytatorVideoTimelineSources;

//the video, audio and objects rails under a ruler, scrolled and zoomed from the whole recording with room to
//spare down to single frames. objects are on the lane of their row, which they can be dragged up and down between, and from
//the fourth on the wheel over their rail, a finger moved up or down on it or the bar at its end scrolls those. cuts, trims
//and moves made on it go straight into the edit
#define WAYTATOR_TYPE_VIDEO_TIMELINE (waytator_video_timeline_get_type())
G_DECLARE_FINAL_TYPE(WaytatorVideoTimeline, waytator_video_timeline, WAYTATOR, VIDEO_TIMELINE, GtkWidget)

//emits "seek" (gint64 time, gboolean scrubbing) when the playhead is dragged or clicked somewhere, or a chip is clicked
//whose object isn't showing, with scrubbing set while the drag goes on, and "selection-changed" when the selection
//changes. for the objects "objects-selection-changed" when others are selected, whoever changed that, also when one is
//gone from the edit, "objects-clicked" for a click anywhere on their rail, on a chip or beside them, once the selection
//has changed, "object-activated" (guint id) for a double click on a chip, with the first object it stands for, and
//"objects-dropped" once a drag of chips is over, whether it was let go of or called off
GtkWidget *waytator_video_timeline_new(void);
void waytator_video_timeline_set_edit(WaytatorVideoTimeline *self,
                                      WaytatorVideoEdit     *edit);
//sources is copied, data is let go with destroy when other sources come or the timeline goes
void waytator_video_timeline_set_sources(WaytatorVideoTimeline              *self,
                                         const WaytatorVideoTimelineSources *sources,
                                         gpointer                            data,
                                         GDestroyNotify                      destroy);
//for when more thumbnails or more of the sound are ready
void waytator_video_timeline_refresh(WaytatorVideoTimeline *self);

void waytator_video_timeline_set_playhead(WaytatorVideoTimeline *self,
                                          gint64                 time);
gint64 waytator_video_timeline_get_playhead(WaytatorVideoTimeline *self);
//keeps the playhead in view while it plays, by turning the page when it reaches the edge
void waytator_video_timeline_set_following(WaytatorVideoTimeline *self,
                                           gboolean               following);

//the selection is one or more stretches of the timeline on the rail they were picked on, ctrl and a click
//adding a block or taking it out. this gives from the start of the first to the end of the last, start
//equal to end for no selection
void waytator_video_timeline_get_selection(WaytatorVideoTimeline *self,
                                           gint64                *start,
                                           gint64                *end,
                                           WaytatorVideoRail     *rail);
guint waytator_video_timeline_get_n_ranges(WaytatorVideoTimeline *self);
void waytator_video_timeline_get_range(WaytatorVideoTimeline *self,
                                       guint                  index,
                                       gint64                *start,
                                       gint64                *end);
//selects n stretches, bounds holding each one's start and end in turn
void waytator_video_timeline_set_ranges(WaytatorVideoTimeline *self,
                                        const gint64          *bounds,
                                        guint                  n,
                                        WaytatorVideoRail      rail);
//selects the one stretch
void waytator_video_timeline_set_selection(WaytatorVideoTimeline *self,
                                           gint64                 start,
                                           gint64                 end,
                                           WaytatorVideoRail      rail);

//the objects selected on their rail, as ids in no order. they are apart from the stretches above, which are always
//footage, and selecting some of either lets go of the other: both have changed by the time either's signal comes. a
//chip that stands for several objects shows as selected when any of them is, and a click on it selects them all. the
//ids stay valid until "objects-selection-changed", and are NULL for none
const guint *waytator_video_timeline_get_selected_objects(WaytatorVideoTimeline *self,
                                                          guint                 *n_ids);
//ids the edit doesn't have are passed over, going by the edit itself, so an object can be selected as soon as it is
//added. nothing is emitted when they already are what is selected, in whatever order, and giving none leaves the
//stretches alone. chips that weren't selected are scrolled into view, whoever selects them
void waytator_video_timeline_set_selected_objects(WaytatorVideoTimeline *self,
                                                  const guint           *ids,
                                                  guint                  n_ids);
//scrolls to the chips of what is selected, for when it is pressed somewhere else again. where they are too far apart for
//that, one in view is enough
void waytator_video_timeline_show_selected_objects(WaytatorVideoTimeline *self);
//selects every object of the edit, for a key like Ctrl+A. leaves everything as it is when there is none
void waytator_video_timeline_select_all_objects(WaytatorVideoTimeline *self);
//keeps the objects' rail as high as it is with objects on it, with a hint while it has none. in a timeline that gets
//less than the height it asks for, the sound then gives way first, until its rail is gone, and then there are fewer
//lanes in view
void waytator_video_timeline_set_annotating(WaytatorVideoTimeline *self,
                                            gboolean               annotating);
//calls off a drag of objects, which puts them back. FALSE when there is none, for the key to do something else
gboolean waytator_video_timeline_escape(WaytatorVideoTimeline *self);
//whether chips are on their way with the pointer. nothing that moves the timeline may happen until "objects-dropped", or
//they would go somewhere the pointer didn't
gboolean waytator_video_timeline_is_dragging_objects(WaytatorVideoTimeline *self);

//zoom in or out a step around the playhead, or fit the whole video
void waytator_video_timeline_zoom_in(WaytatorVideoTimeline *self);
void waytator_video_timeline_zoom_out(WaytatorVideoTimeline *self);
void waytator_video_timeline_zoom_fit(WaytatorVideoTimeline *self);

G_END_DECLS
