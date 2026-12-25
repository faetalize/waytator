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
} WaytatorVideoPlacedObject;

//a list of WaytatorVideoPlacedObject, bottom first, holding a reference to each object. every list of them here is one
//of these: freed with g_array_unref, and an entry taken out of it lets its object go
GArray *waytator_video_objects_new(void);
//adds an object on top, with a reference of its own
void waytator_video_objects_add(GArray              *objects,
                                guint                id,
                                gint64               start,
                                gint64               end,
                                WaytatorVideoObject *object);
//a copy to change. g_array_copy would share the objects without a reference to them
GArray *waytator_video_objects_copy(const GArray *objects);
const WaytatorVideoPlacedObject *waytator_video_objects_get(const GArray *objects,
                                                            guint         index);
//NULL when no object has that id
const WaytatorVideoPlacedObject *waytator_video_objects_find(const GArray *objects,
                                                             guint         id);
//whether two lists hold the very same objects in the same order, whatever their times, so a picture drawn from one
//shows the other. NULL is a list with nothing in it
gboolean waytator_video_objects_same(const GArray *first,
                                     const GArray *second);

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
