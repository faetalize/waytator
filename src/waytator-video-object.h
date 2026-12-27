#pragma once

//the annotations of a video as the edit, the rail, the preview and the export pass them around, with nothing of GTK

#include "waytator-stroke-types.h"

G_BEGIN_DECLS

//one drawing on a video, its geometry in pixels of the upright source picture like WaytatorVideoCrop, so a crop, a
//turn or a flip leaves it on what it was drawn over. nothing in it changes once it is made: an edit makes another one,
//and two versions of the edit share the ones that are the same in both. any thread can hold one and let it go
typedef struct _WaytatorVideoObject WaytatorVideoObject;

//takes the stroke over, nothing else may write to it from here on. to change an object, copy its stroke, change the
//copy and make a new object of it
WaytatorVideoObject *waytator_video_object_new(WaytatorStroke *stroke);
WaytatorVideoObject *waytator_video_object_ref(WaytatorVideoObject *object);
//takes NULL too
void waytator_video_object_unref(WaytatorVideoObject *object);
//stays valid as long as the object does
const WaytatorStroke *waytator_video_object_get_stroke(const WaytatorVideoObject *object);
//whether two objects are drawn the same, which the same object always is, without looking
gboolean waytator_video_object_equal(const WaytatorVideoObject *first,
                                     const WaytatorVideoObject *second);
//a blur changes the picture under it instead of being drawn over it, and always lies beneath everything else
gboolean waytator_video_object_is_blur(const WaytatorVideoObject *object);

G_DEFINE_AUTOPTR_CLEANUP_FUNC(WaytatorVideoObject, waytator_video_object_unref)

//an object at its place in the edit, showing from start up to end on the timeline
typedef struct {
  //stays with the object through edits, also when it is changed for another one. never 0
  guint id;
  gint64 start;
  gint64 end;
  WaytatorVideoObject *object;
  //the row of the rail it is on, 0 for the top one. what is on a higher row is in front, save that blurs are beneath
  //everything whatever their row
  guint row;
} WaytatorVideoPlacedObject;

gboolean waytator_video_ids_have(const guint *ids,
                                 guint        n_ids,
                                 guint        id);
//the same for an array of them
gboolean waytator_video_id_array_has(const GArray *ids,
                                     guint         id);
//whether two arrays have the same ids, in any order. neither may have one twice
gboolean waytator_video_id_arrays_equal(const GArray *first,
                                        const GArray *second);

//a list of WaytatorVideoPlacedObject, bottom first, holding a reference to each object. every list of them here is one
//of these: freed with g_array_unref, and an entry taken out of it lets its object go
GArray *waytator_video_objects_new(void);
//adds an object after the others, on the top row, with a reference of its own. nothing on that row is looked at: see
//waytator_video_objects_add_in_front for that
void waytator_video_objects_add(GArray              *objects,
                                guint                id,
                                gint64               start,
                                gint64               end,
                                WaytatorVideoObject *object);
//adds what another list has, on the same row
void waytator_video_objects_add_placed(GArray                          *objects,
                                       const WaytatorVideoPlacedObject *placed);
//a copy to change. g_array_copy would share the objects without a reference to them
GArray *waytator_video_objects_copy(const GArray *objects);
const WaytatorVideoPlacedObject *waytator_video_objects_get(const GArray *objects,
                                                            guint         index);
//the same to write to
WaytatorVideoPlacedObject *waytator_video_objects_entry(GArray *objects,
                                                        guint   index);
//NULL when no object has that id
const WaytatorVideoPlacedObject *waytator_video_objects_find(const GArray *objects,
                                                             guint         id);
//those of the ids that are in the list, each once, as an array of guint. NULL is a list with nothing in it
GArray *waytator_video_objects_keep_ids(const GArray *objects,
                                        const guint  *ids,
                                        guint         n_ids);
//whether two lists hold the very same objects in the same order, whatever their times, so a picture drawn from one
//shows the other. NULL is a list with nothing in it
gboolean waytator_video_objects_same(const GArray *first,
                                     const GArray *second);

//the rows of the list an edit has. no two objects are on a row at the same time, but for the strokes of a word written by
//hand, there is something on every row, and the list goes from the bottom row up and along each of them. each of these
//leaves a list like that, or takes the last step to it as waytator_video_objects_arrange does

//whether two objects are strokes of one word: with the same tool, on the same row, at just the same times. a line drawn by
//hand is the one thing that comes in many pieces. they share a chip, and are moved and deleted as one
gboolean waytator_video_objects_share_chip(const WaytatorVideoPlacedObject *first,
                                           const WaytatorVideoPlacedObject *second);
//adds the ids of all that shares a chip with an object, itself included. nothing for an id that isn't there
void waytator_video_objects_append_chip(const GArray *objects,
                                        guint         id,
                                        GArray       *ids);
guint waytator_video_objects_get_n_rows(const GArray *objects);
//puts a list that was changed in order: of two that are on a row at the same time the later one goes to the nearest row
//beneath that is free for it, or a new one there, and rows with nothing on them close up. overlapping by no more than what
//rounding leaves is side by side
void waytator_video_objects_arrange(GArray *objects);
//adds something new. it goes on the top row, or when that is taken at its time on a new one above, so it is in front and
//in view. a blur goes on the first row beneath all that shows at the same time, and a stroke right in front of the word it
//belongs to joins that
void waytator_video_objects_add_in_front(GArray              *objects,
                                         guint                id,
                                         gint64               start,
                                         gint64               end,
                                         WaytatorVideoObject *object);
//adds copies of the objects with those ids, later by shift, on the row of each when it is free there and like something new
//otherwise. new_ids are the ids the copies get
void waytator_video_objects_add_copies(GArray      *objects,
                                       const guint *ids,
                                       const guint *new_ids,
                                       guint        n_ids,
                                       gint64       shift);
//where a drag up or down on the rail points, for a row of what is dragged
typedef struct {
  //how many rows down, or up when it is negative
  int rows;
  //between that row and the next one, for a new row, also when there would be room on it
  gboolean between;
  //which side of that row a new one goes, when it is between two or there is no room
  gboolean above;
} WaytatorVideoRowAim;

//finds rows for objects whose times were changed, everything being on the rows it was on before. what moves together from
//one row stays together, in the order the rows were. with an aim they go there. with NULL they stay where they are, or go to
//the nearest row beneath that is free, or a new one there. landings has room for n_ids, or is NULL, and gets where each
//comes to lie among the rows as they were: twice the row, or twice the row and one more for a new one right beneath it, so
//-1 is above the first
void waytator_video_objects_drop(GArray                    *objects,
                                 const guint               *ids,
                                 guint                      n_ids,
                                 const WaytatorVideoRowAim *aim,
                                 int                       *landings);

//a blur averages the picture into cells that belong to the picture and not to its box, so they hold still while the
//box is dragged. the preview and the export both take the cells from here, or the export would hide something else than
//was seen. a cell is about 1 << level pixels of the source across, 16 to 128, going by the size of the blur
guint waytator_video_blur_get_level(const WaytatorStroke *stroke);
//how many cells a picture of that size has across and down, at least one each way. only whole ones, so a cell is a
//little bigger than 1 << level when the size doesn't divide evenly. this is also the size of a texture's own mipmap
void waytator_video_blur_get_cells(guint level,
                                   int   width,
                                   int   height,
                                   int  *columns,
                                   int  *rows);

G_END_DECLS
