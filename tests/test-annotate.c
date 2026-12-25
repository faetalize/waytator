//what the tools of the image editor and of the video editor have in common, with no window
#include "waytator-annotate.h"

//a size looks the same on every video, whichever way round its picture is
static void
test_size_scale(void)
{
  g_assert_cmpfloat(waytator_annotate_get_size_scale(1920, 1080), ==, 1.0);
  g_assert_cmpfloat(waytator_annotate_get_size_scale(3840, 2160), ==, 2.0);
  g_assert_cmpfloat(waytator_annotate_get_size_scale(540, 960), ==, 0.5);
}

int
main(int    argc,
     char **argv)
{
  g_test_init(&argc, &argv, NULL);
  g_test_add_func("/annotate/size-scale", test_size_scale);
  return g_test_run();
}
