#pragma once

#include <gtk/gtk.h>

#include "waytator-video-edit.h"
#include "waytator-video-place.h"
#include "waytator-video-source.h"

G_BEGIN_DECLS

//shows a frame the way the edit turns it out, cropped, rotated and flipped, fitted to the widget, with the objects
//showing at that time over it. while cropping it shows the whole picture with the crop on top, to drag into shape
#define WAYTATOR_TYPE_VIDEO_VIEW (waytator_video_view_get_type())
G_DECLARE_FINAL_TYPE(WaytatorVideoView, waytator_video_view, WAYTATOR, VIDEO_VIEW, GtkWidget)

//how small the picture's room can get while a video is open. what is above and below the view in a short window has to
//give way first
#define WAYTATOR_VIDEO_VIEW_MIN_HEIGHT 48

//emits "place-changed" when waytator_video_view_get_place gives another place, or none any more: after a resize, a
//crop, a turn, or a segment with other flips. never from the middle of a layout, so a handler can move other widgets
GtkWidget *waytator_video_view_new(void);
//the edit the crop goes into. the view follows its crop, its rotation and its objects. what is dragged, drawn and
//selected is let go of, and the position is the beginning, where a player starts too
void waytator_video_view_set_edit(WaytatorVideoView *self,
                                  WaytatorVideoEdit *edit);
//quarter turns clockwise that decoded frames need to be upright
void waytator_video_view_set_orientation(WaytatorVideoView *self,
                                         int                orientation);
//a picture in decoder orientation, of the source's size or smaller. segment is the id of the segment it is from, whose
//flips it shows with. an id and not an index, since a cut moves the segments up in the list before a frame of the new
//edit comes. without a segment of that id the one at the position counts
void waytator_video_view_set_texture(WaytatorVideoView *self,
                                     GdkTexture        *texture,
                                     guint              segment);
//where the playhead is on the timeline, which says what objects show. any time will do, also one from a clock while it
//plays: the objects are those of the step it falls in, as in the file. call it on every tick, it only draws when other
//objects show
void waytator_video_view_set_position(WaytatorVideoView *self,
                                      gint64             time);
//the start of the step the objects are shown for
gint64 waytator_video_view_get_position(WaytatorVideoView *self);
void waytator_video_view_set_cropping(WaytatorVideoView *self,
                                      gboolean           cropping);
gboolean waytator_video_view_get_cropping(WaytatorVideoView *self);

//leaves room free under the picture for the options that float over the bottom of the view while annotating, reserved
//units high, and draws what is selected. the room is part of the height the view asks for, on top of its smallest one.
//height the picture doesn't fill goes over it first, for the knob that turns what is selected at its top edge.
//always give the same height while it is on, whichever options show, or the picture would move under the pointer.
//reserved doesn't matter when it is off
void waytator_video_view_set_annotating(WaytatorVideoView *self,
                                        gboolean           annotating,
                                        int                reserved);

//where the picture is, from the source to the view's own units, for everything that is pressed on it or placed beside
//it. always up to date, also before "place-changed". FALSE when nothing is open, while cropping, and
//when there is no room for a picture
gboolean waytator_video_view_get_place(WaytatorVideoView  *self,
                                       WaytatorVideoPlace *place);

//the rest is for whoever changes objects on the view, see waytator-video-annotate.h. none of it touches the edit. an
//object is drawn by a thread of the view's own, and until that is done what was last drawn of it stands in

//shows objects otherwise than the edit has them, while they are dragged or typed: objects is a list of
//WaytatorVideoPlacedObject, see waytator_video_objects_new, whose objects take the place of the ones with the same ids.
//only the ids and the objects in it count, and one that isn't showing at the position isn't shown for being in it.
//moved says that they were only moved from where the edit has them, so the pictures of those are moved along instead of
//drawing every step afresh. replaces what was given before, and NULL goes back to what the edit has. to keep a change,
//put the very same objects into the edit first and then give NULL, and nothing flashes in between
void waytator_video_view_set_dragged(WaytatorVideoView *self,
                                     const GArray      *objects,
                                     gboolean           moved);

//shows a stroke that is in no edit yet, on top of everything, or beneath it all for a blur: a shape being pulled out, a
//text being typed, a pen's line. the stroke is copied, so call it again whenever it changed, and NULL to take it away.
//a pen or highlighter stroke may only have points added since the last call, or its last one moved, and then only its
//end is drawn afresh: put a NULL between two different ones
void waytator_video_view_set_draft(WaytatorVideoView    *self,
                                   const WaytatorStroke *stroke);
//the draft was added to the edit as the object of that id. it goes on showing in its place until that is drawn, so it
//doesn't blink out. 0, which is what a locked edit gives, just takes it away
void waytator_video_view_finish_draft(WaytatorVideoView *self,
                                      guint              id);

//which objects are marked as selected: one with its box and handles, several with one box around them all, always as
//they are shown now, dragged or not. ids that nothing showing has are passed over, so they can stay selected while the
//playhead is elsewhere. nothing is marked unless annotating
void waytator_video_view_set_selected(WaytatorVideoView *self,
                                      const guint       *ids,
                                      guint              n_ids);
//the lines through the middle of the picture, down it and across it, for while a drag holds something to them
void waytator_video_view_set_guides(WaytatorVideoView *self,
                                    gboolean           down,
                                    gboolean           across);
//what a pen or a highlighter would put down where the pointer is, area being that on the view: an ellipse in it or all of
//it, in the color, inside the picture. NULL for nothing. the view shows it on top until it is told otherwise
void waytator_video_view_set_nib(WaytatorVideoView     *self,
                                 const graphene_rect_t *area,
                                 gboolean               round,
                                 const GdkRGBA         *color);

G_END_DECLS
