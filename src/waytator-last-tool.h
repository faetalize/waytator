#pragma once

#include "waytator-types.h"

G_BEGIN_DECLS

//where the settings file has them. videos keep their own, whose sizes go by a video's and not by an image's pixels
#define WAYTATOR_LAST_TOOL_GROUP "last_tool"
#define WAYTATOR_LAST_VIDEO_TOOL_GROUP "last_video_tool"

//the tool a window had picked when it went and how every tool was set, for the next window to start with
typedef struct {
  WaytatorTool tool;
  double widths[WAYTATOR_N_TOOLS];
  GdkRGBA colors[WAYTATOR_N_TOOLS];
  GdkRGBA fill_colors[WAYTATOR_N_TOOLS];
  int blur_type;
} WaytatorLastTool;

//what a tool is called in the settings file
const char *waytator_last_tool_name(WaytatorTool tool);
void waytator_last_tool_read(WaytatorLastTool *last_tool,
                             const char       *group,
                             GKeyFile         *key_file);
void waytator_last_tool_write(const WaytatorLastTool *last_tool,
                              const char             *group,
                              GKeyFile               *key_file);
void waytator_last_tool_carry_over(GKeyFile *from,
                                   GKeyFile *to);
gboolean waytator_last_tool_load(WaytatorLastTool *last_tool,
                                 const char       *group);
gboolean waytator_last_tool_save(const WaytatorLastTool *last_tool,
                                 const char             *group);

G_END_DECLS
