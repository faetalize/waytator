#pragma once

//keeps what is drawn on a video where a pointer can get at it: whatever is done to an annotation, a piece of it stays in
//the part of the picture that shows. plain arithmetic, all of it in the source's own pixels. there the visible part is a
//straight rectangle however the picture is turned and mirrored, and the same one in every segment

#include "waytator-video-place.h"

G_BEGIN_DECLS

//whether any of a stroke's ink is in the part of the picture that shows. FALSE for one without ink
gboolean waytator_video_reach_shows(const WaytatorVideoPlace *place,
                                    const WaytatorStroke     *stroke);
//makes a step the nearest one that leaves each of the strokes in reach: that is a piece of its line or its box 24 units
//of the target long, or all of it when it is smaller, with ink to press on. a line along the very edge of the picture is
//in reach, so one drawn there stays put. a step of nothing gives what it takes to bring them in. FALSE when no step
//does for all of them, which leaves it as it was; for a single stroke there always is one. strokes without ink don't count
gboolean waytator_video_reach_hold_step(const WaytatorVideoPlace    *place,
                                        const WaytatorStroke *const *strokes,
                                        guint                        n_strokes,
                                        double                      *dx,
                                        double                      *dy);
//moves strokes that are out of reach to the edge of the picture, all by the same step where one does for all, or else
//each by its own. TRUE when that moved any
gboolean waytator_video_reach_bring_in(const WaytatorVideoPlace *place,
                                       WaytatorStroke *const    *strokes,
                                       guint                     n_strokes);

G_END_DECLS
