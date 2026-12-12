//fcntl's F_DUPFD_CLOEXEC, which strict c11 leaves out
#define _DEFAULT_SOURCE
#define GL_GLEXT_PROTOTYPES

#include "waytator-record-draw.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <dlfcn.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <gbm.h>
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_drm.h>
#include <math.h>
#include <unistd.h>

//the little of cuda that is used, written out here as nvidia's ABI has it, so that building doesn't take
//nvidia's headers
typedef struct CUctx_st *CUcontext;
typedef struct CUstream_st *CUstream;
typedef struct CUarray_st *CUarray;
typedef struct CUgraphicsResource_st *CUgraphicsResource;
typedef unsigned long long CUdeviceptr;

//the start of FFmpeg's AVCUDADeviceContext, whose header wants nvidia's too
typedef struct {
  CUcontext context;
  CUstream stream;
} WaytatorCudaDevice;

enum {
  WAYTATOR_CUDA_READ_ONLY = 1,
  WAYTATOR_CUDA_DEVICE_MEMORY = 2,
  WAYTATOR_CUDA_ARRAY_MEMORY = 3,
};

typedef struct {
  size_t source_x;
  size_t source_y;
  int source_type;
  const void *source_host;
  CUdeviceptr source_device;
  CUarray source_array;
  size_t source_pitch;
  size_t x;
  size_t y;
  int type;
  void *host;
  CUdeviceptr device;
  CUarray array;
  size_t pitch;
  size_t width_in_bytes;
  size_t height;
} WaytatorCudaCopy;

//each returns 0 when it worked
typedef struct {
  int (*push)(CUcontext context);
  int (*pop)(CUcontext *context);
  int (*register_texture)(CUgraphicsResource *resource,
                          GLuint              texture,
                          GLenum              target,
                          unsigned int        flags);
  int (*unregister)(CUgraphicsResource resource);
  int (*map)(unsigned int        n_resources,
             CUgraphicsResource *resources,
             CUstream            stream);
  int (*unmap)(unsigned int        n_resources,
               CUgraphicsResource *resources,
               CUstream            stream);
  int (*get_array)(CUarray           *array,
                   CUgraphicsResource resource,
                   unsigned int       index,
                   unsigned int       level);
  int (*copy)(const WaytatorCudaCopy *copy,
              CUstream                stream);
} WaytatorCuda;

//an NV12 picture is brightness in full size and colour in half, each drawn into a texture of its own
enum {
  WAYTATOR_RECORD_DRAW_LUMA,
  WAYTATOR_RECORD_DRAW_CHROMA,
  WAYTATOR_RECORD_DRAW_PLANES,
};

struct _WaytatorRecordDraw {
  int width;
  int height;

  //cuda's device and what is called of it, NULL for pictures in memory
  AVBufferRef *device;
  void *library;
  WaytatorCuda cuda;
  //whether cuda reads what OpenGL drew. memory carries it over otherwise
  gboolean shared;
  AVFrame *memory;
  //both channels of colour as OpenGL has them, for a picture in memory that wants them apart
  guint8 *chroma;

  int drm_fd;
  struct gbm_device *gbm;
  EGLDisplay display;
  EGLContext context;
  //glEGLImageTargetTexture2DOES, which only comes from the driver itself
  void (*show_image)(GLenum   target,
                     EGLImage image);
  GLuint vertices;
  GLuint programs[WAYTATOR_RECORD_DRAW_PLANES];
  GLuint textures[WAYTATOR_RECORD_DRAW_PLANES];
  GLuint framebuffers[WAYTATOR_RECORD_DRAW_PLANES];
  CUgraphicsResource resources[WAYTATOR_RECORD_DRAW_PLANES];
};

//a triangle that covers the viewport, whose rows go down from the first in memory like the picture's do
static const char waytator_record_draw_vertex[] =
  "#version 130\n"
  "out vec2 place;\n"
  "void main() {\n"
  "  place = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
  "  gl_Position = vec4(place * 2.0 - 1.0, 0.0, 1.0);\n"
  "}\n";

//area is the part of the picture that is drawn, and edge how far inside it a pixel may be read, or scaling
//would mix in what is around it. cell is what one pixel of the result covers, which is read in taps places
//spread over it and averaged, so that nothing thin falls in between when the picture gets smaller
#define WAYTATOR_RECORD_DRAW_FRAGMENT                                                    \
  "#version 130\n"                                                                       \
  "uniform sampler2D picture;\n"                                                         \
  "uniform vec4 area;\n"                                                                 \
  "uniform vec2 edge;\n"                                                                 \
  "uniform vec2 cell;\n"                                                                 \
  "uniform ivec2 taps;\n"                                                                \
  "in vec2 place;\n"                                                                     \
  "out vec4 result;\n"                                                                   \
  "void main() {\n"                                                                      \
  "  vec2 start = area.xy + edge;\n"                                                     \
  "  vec2 end = area.xy + area.zw - edge;\n"                                             \
  "  vec2 middle = area.xy + place * area.zw;\n"                                         \
  "  vec3 rgb = vec3(0.0);\n"                                                            \
  "  for (int y = 0; y < taps.y; y++) {\n"                                               \
  "    for (int x = 0; x < taps.x; x++) {\n"                                             \
  "      vec2 from_middle = (vec2(x, y) + 0.5) / vec2(taps) - 0.5;\n"                    \
  "      rgb += texture(picture, clamp(middle + from_middle * cell, start, end)).rgb;\n" \
  "    }\n"                                                                              \
  "  }\n"                                                                                \
  "  rgb /= float(taps.x * taps.y);\n"

static const char *const waytator_record_draw_fragments[WAYTATOR_RECORD_DRAW_PLANES] = {
  WAYTATOR_RECORD_DRAW_FRAGMENT
  "  float y = dot(rgb, vec3(0.2126, 0.7152, 0.0722));\n"
  "  result = vec4((16.0 + 219.0 * y) / 255.0, 0.0, 0.0, 1.0);\n"
  "}\n",
  WAYTATOR_RECORD_DRAW_FRAGMENT
  "  float y = dot(rgb, vec3(0.2126, 0.7152, 0.0722));\n"
  "  vec2 uv = vec2((rgb.b - y) / 1.8556, (rgb.r - y) / 1.5748);\n"
  "  result = vec4((128.0 + 224.0 * uv) / 255.0, 0.0, 1.0);\n"
  "}\n",
};

static gboolean
waytator_record_draw_fail(GError    **error,
                          const char *what)
{
  g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, what);
  return FALSE;
}

static WaytatorCudaDevice *
waytator_record_draw_cuda_device(const WaytatorRecordDraw *self)
{
  return ((AVHWDeviceContext *) self->device->data)->hwctx;
}

//FFmpeg has loaded the library by now, wherever it found it, and loading it again by name gives the same one
static gboolean
waytator_record_draw_load_cuda(WaytatorRecordDraw *self,
                               GError            **error)
{
  const struct {
    const char *name;
    void **function;
  } wanted[] = {
    { "cuCtxPushCurrent_v2", (void **) &self->cuda.push },
    { "cuCtxPopCurrent_v2", (void **) &self->cuda.pop },
    { "cuGraphicsGLRegisterImage", (void **) &self->cuda.register_texture },
    { "cuGraphicsUnregisterResource", (void **) &self->cuda.unregister },
    { "cuGraphicsMapResources", (void **) &self->cuda.map },
    { "cuGraphicsUnmapResources", (void **) &self->cuda.unmap },
    { "cuGraphicsSubResourceGetMappedArray", (void **) &self->cuda.get_array },
    { "cuMemcpy2DAsync_v2", (void **) &self->cuda.copy },
  };

  self->library = dlopen("libcuda.so.1", RTLD_LAZY | RTLD_LOCAL);
  for (guint i = 0; i < G_N_ELEMENTS(wanted); i++) {
    *wanted[i].function = self->library != NULL ? dlsym(self->library, wanted[i].name) : NULL;
    if (*wanted[i].function == NULL)
      return waytator_record_draw_fail(error, "cuda can't be loaded");
  }
  return TRUE;
}

//an OpenGL context without a window, on the gpu the buffers come from. desktop OpenGL, which is the kind cuda
//shares pictures with, and 3.0, the first with everything that is used here, so old gpus can draw too
static gboolean
waytator_record_draw_open_context(WaytatorRecordDraw *self,
                                  const AVFrame      *picture,
                                  GError            **error)
{
  static const EGLint attributes[] = {
    EGL_CONTEXT_MAJOR_VERSION, 3,
    EGL_CONTEXT_MINOR_VERSION, 0,
    EGL_NONE,
  };
  static const char *const extensions[] = {
    "EGL_EXT_image_dma_buf_import",
    "EGL_KHR_no_config_context",
    "EGL_KHR_surfaceless_context",
  };
  g_auto(GStrv) available = NULL;
  const AVHWFramesContext *frames = (const AVHWFramesContext *) picture->hw_frames_ctx->data;
  const AVDRMDeviceContext *drm = frames->device_ctx->hwctx;

  self->drm_fd = fcntl(drm->fd, F_DUPFD_CLOEXEC, 0);
  self->gbm = self->drm_fd >= 0 ? gbm_create_device(self->drm_fd) : NULL;
  if (self->gbm == NULL)
    return waytator_record_draw_fail(error, "there is no gbm device");

  self->display = eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, self->gbm, NULL);
  if (self->display == EGL_NO_DISPLAY || !eglInitialize(self->display, NULL, NULL))
    return waytator_record_draw_fail(error, "there is no EGL display");
  available = g_strsplit(eglQueryString(self->display, EGL_EXTENSIONS), " ", -1);
  for (guint i = 0; i < G_N_ELEMENTS(extensions); i++) {
    if (!g_strv_contains((const char *const *) available, extensions[i]))
      return waytator_record_draw_fail(error, "EGL lacks an extension");
  }

  if (!eglBindAPI(EGL_OPENGL_API))
    return waytator_record_draw_fail(error, "EGL has no OpenGL");
  self->context = eglCreateContext(self->display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attributes);
  if (self->context == EGL_NO_CONTEXT
      || !eglMakeCurrent(self->display, EGL_NO_SURFACE, EGL_NO_SURFACE, self->context))
    return waytator_record_draw_fail(error, "there is no OpenGL 3.0");
  self->show_image = (void (*)(GLenum, EGLImage)) eglGetProcAddress("glEGLImageTargetTexture2DOES");
  if (self->show_image == NULL)
    return waytator_record_draw_fail(error, "OpenGL can't draw the compositor's buffers");
  return TRUE;
}

static GLuint
waytator_record_draw_compile(GLenum      type,
                             const char *source)
{
  GLuint shader = glCreateShader(type);

  glShaderSource(shader, 1, &source, NULL);
  glCompileShader(shader);
  return shader;
}

//a program for each plane, and the texture it draws into, which cuda reads
static gboolean
waytator_record_draw_make_planes(WaytatorRecordDraw *self,
                                 GError            **error)
{
  glGenVertexArrays(1, &self->vertices);
  glBindVertexArray(self->vertices);
  glGenTextures(WAYTATOR_RECORD_DRAW_PLANES, self->textures);
  glGenFramebuffers(WAYTATOR_RECORD_DRAW_PLANES, self->framebuffers);
  glDisable(GL_DITHER);

  for (int plane = 0; plane < WAYTATOR_RECORD_DRAW_PLANES; plane++) {
    const gboolean chroma = plane == WAYTATOR_RECORD_DRAW_CHROMA;
    const GLuint vertex = waytator_record_draw_compile(GL_VERTEX_SHADER, waytator_record_draw_vertex);
    const GLuint fragment = waytator_record_draw_compile(GL_FRAGMENT_SHADER, waytator_record_draw_fragments[plane]);
    GLint linked = GL_FALSE;

    self->programs[plane] = glCreateProgram();
    glAttachShader(self->programs[plane], vertex);
    glAttachShader(self->programs[plane], fragment);
    glLinkProgram(self->programs[plane]);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    glGetProgramiv(self->programs[plane], GL_LINK_STATUS, &linked);
    if (!linked)
      return waytator_record_draw_fail(error, "the shaders don't compile");

    glBindTexture(GL_TEXTURE_2D, self->textures[plane]);
    glTexImage2D(GL_TEXTURE_2D, 0, chroma ? GL_RG8 : GL_R8, chroma ? self->width / 2 : self->width,
                 chroma ? self->height / 2 : self->height, 0, chroma ? GL_RG : GL_RED, GL_UNSIGNED_BYTE, NULL);
    //cuda only takes a texture that is complete, which one without mipmaps is with these
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, self->framebuffers[plane]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, self->textures[plane], 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
      return waytator_record_draw_fail(error, "OpenGL can't draw into the planes of a picture");
  }

  return TRUE;
}

//fails when OpenGL draws on another gpu than cuda's, for one
static gboolean
waytator_record_draw_share_planes(WaytatorRecordDraw *self,
                                  GError            **error)
{
  CUcontext previous;
  gboolean shared = TRUE;

  if (self->cuda.push(waytator_record_draw_cuda_device(self)->context) != 0)
    return waytator_record_draw_fail(error, "cuda's context can't be used");
  for (int plane = 0; plane < WAYTATOR_RECORD_DRAW_PLANES && shared; plane++)
    shared = self->cuda.register_texture(&self->resources[plane], self->textures[plane], GL_TEXTURE_2D,
                                         WAYTATOR_CUDA_READ_ONLY) == 0;
  self->cuda.pop(&previous);
  return shared || waytator_record_draw_fail(error, "cuda can't share pictures with OpenGL");
}

WaytatorRecordDraw *
waytator_record_draw_new(AVBufferRef   *cuda,
                         const AVFrame *picture,
                         int            width,
                         int            height,
                         GError       **error)
{
  g_autoptr(WaytatorRecordDraw) self = g_new0(WaytatorRecordDraw, 1);
  g_autoptr(GError) share_error = NULL;

  self->drm_fd = -1;
  self->display = EGL_NO_DISPLAY;
  self->context = EGL_NO_CONTEXT;
  self->width = width;
  self->height = height;
  if (!waytator_record_draw_open_context(self, picture, error) || !waytator_record_draw_make_planes(self, error))
    return NULL;

  if (cuda != NULL) {
    self->device = av_buffer_ref(cuda);
    self->shared = waytator_record_draw_load_cuda(self, &share_error)
                && waytator_record_draw_share_planes(self, &share_error);
    if (!self->shared)
      g_debug("The pictures go to NVENC through memory: %s", share_error->message);
  }
  return g_steal_pointer(&self);
}

//the compositor's buffer as something a texture can show. the buffer stays in use until the image is destroyed
static EGLImage
waytator_record_draw_import(WaytatorRecordDraw *self,
                            const AVFrame      *picture)
{
  static const EGLAttrib names[][5] = {
    { EGL_DMA_BUF_PLANE0_FD_EXT, EGL_DMA_BUF_PLANE0_OFFSET_EXT, EGL_DMA_BUF_PLANE0_PITCH_EXT,
      EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT },
    { EGL_DMA_BUF_PLANE1_FD_EXT, EGL_DMA_BUF_PLANE1_OFFSET_EXT, EGL_DMA_BUF_PLANE1_PITCH_EXT,
      EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT },
    { EGL_DMA_BUF_PLANE2_FD_EXT, EGL_DMA_BUF_PLANE2_OFFSET_EXT, EGL_DMA_BUF_PLANE2_PITCH_EXT,
      EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT },
    { EGL_DMA_BUF_PLANE3_FD_EXT, EGL_DMA_BUF_PLANE3_OFFSET_EXT, EGL_DMA_BUF_PLANE3_PITCH_EXT,
      EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT, EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT },
  };
  const AVDRMFrameDescriptor *descriptor = (const AVDRMFrameDescriptor *) picture->data[0];
  const AVDRMLayerDescriptor *layer = &descriptor->layers[0];
  EGLAttrib attributes[6 + G_N_ELEMENTS(names) * 10 + 1];
  guint n = 0;

  if (descriptor->nb_layers != 1 || layer->nb_planes < 1 || layer->nb_planes > (int) G_N_ELEMENTS(names))
    return EGL_NO_IMAGE;

  attributes[n++] = EGL_WIDTH;
  attributes[n++] = picture->width;
  attributes[n++] = EGL_HEIGHT;
  attributes[n++] = picture->height;
  attributes[n++] = EGL_LINUX_DRM_FOURCC_EXT;
  attributes[n++] = layer->format;
  for (int i = 0; i < layer->nb_planes; i++) {
    const AVDRMPlaneDescriptor *plane = &layer->planes[i];
    const AVDRMObjectDescriptor *object = &descriptor->objects[plane->object_index];

    attributes[n++] = names[i][0];
    attributes[n++] = object->fd;
    attributes[n++] = names[i][1];
    attributes[n++] = plane->offset;
    attributes[n++] = names[i][2];
    attributes[n++] = plane->pitch;
    //without one the driver knows the layout itself
    if (object->format_modifier != DRM_FORMAT_MOD_INVALID) {
      attributes[n++] = names[i][3];
      attributes[n++] = (EGLAttrib) (object->format_modifier & 0xffffffff);
      attributes[n++] = names[i][4];
      attributes[n++] = (EGLAttrib) (object->format_modifier >> 32);
    }
  }
  attributes[n] = EGL_NONE;

  return eglCreateImage(self->display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attributes);
}

//in how many places along one side a pixel of the result is read when it covers this many of the picture. one
//place averages the two pixels it lies between, and more than that takes a place for each pixel
static int
waytator_record_draw_taps(float covered)
{
  return covered <= 2.0f ? 1 : MIN((int) ceilf(covered), 32);
}

static gboolean
waytator_record_draw_fill_planes(WaytatorRecordDraw       *self,
                                 const AVFrame            *picture,
                                 const WaytatorRecordArea *from,
                                 const WaytatorRecordArea *to)
{
  static const float black[WAYTATOR_RECORD_DRAW_PLANES][4] = {
    { 16.0f / 255.0f, 0.0f, 0.0f, 1.0f },
    { 128.0f / 255.0f, 128.0f / 255.0f, 0.0f, 1.0f },
  };
  const float width = (float) picture->width;
  const float height = (float) picture->height;
  EGLImage image = waytator_record_draw_import(self, picture);
  GLuint texture;
  gboolean drawn;

  if (image == EGL_NO_IMAGE)
    return FALSE;

  //what went wrong before isn't this picture's fault
  while (glGetError() != GL_NO_ERROR)
    ;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_2D, texture);
  self->show_image(GL_TEXTURE_2D, image);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  for (int plane = 0; plane < WAYTATOR_RECORD_DRAW_PLANES; plane++) {
    const GLuint program = self->programs[plane];
    const int shrink = plane == WAYTATOR_RECORD_DRAW_CHROMA ? 2 : 1;
    //the pixels of the picture that one of the plane covers
    const float across = (float) (from->width * shrink) / (float) to->width;
    const float down = (float) (from->height * shrink) / (float) to->height;

    glBindFramebuffer(GL_FRAMEBUFFER, self->framebuffers[plane]);
    glClearBufferfv(GL_COLOR, 0, black[plane]);
    glViewport(to->x / shrink, to->y / shrink, to->width / shrink, to->height / shrink);
    glUseProgram(program);
    glUniform4f(glGetUniformLocation(program, "area"), (float) from->x / width, (float) from->y / height,
                (float) from->width / width, (float) from->height / height);
    glUniform2f(glGetUniformLocation(program, "edge"), 0.5f / width, 0.5f / height);
    glUniform2f(glGetUniformLocation(program, "cell"), across / width, down / height);
    glUniform2i(glGetUniformLocation(program, "taps"), waytator_record_draw_taps(across),
                waytator_record_draw_taps(down));
    glDrawArrays(GL_TRIANGLES, 0, 3);
  }

  drawn = glGetError() == GL_NO_ERROR;
  glDeleteTextures(1, &texture);
  eglDestroyImage(self->display, image);
  return drawn;
}

//mapping waits for the drawing, on the gpu, and the encoder reads frame after the copy on the same stream
static gboolean
waytator_record_draw_copy_planes(WaytatorRecordDraw *self,
                                 AVFrame            *frame)
{
  const WaytatorCudaDevice *device = waytator_record_draw_cuda_device(self);
  CUcontext previous;
  gboolean copied;

  if (self->cuda.push(device->context) != 0)
    return FALSE;

  copied = self->cuda.map(WAYTATOR_RECORD_DRAW_PLANES, self->resources, device->stream) == 0;
  if (copied) {
    for (int plane = 0; plane < WAYTATOR_RECORD_DRAW_PLANES && copied; plane++) {
      WaytatorCudaCopy copy = {
        .source_type = WAYTATOR_CUDA_ARRAY_MEMORY,
        .type = WAYTATOR_CUDA_DEVICE_MEMORY,
        .device = (CUdeviceptr) (uintptr_t) frame->data[plane],
        .pitch = (size_t) frame->linesize[plane],
        //half as many pixels of colour, of two bytes each
        .width_in_bytes = (size_t) self->width,
        .height = (size_t) (plane == WAYTATOR_RECORD_DRAW_CHROMA ? self->height / 2 : self->height),
      };

      copied = self->cuda.get_array(&copy.source_array, self->resources[plane], 0, 0) == 0
            && self->cuda.copy(&copy, device->stream) == 0;
    }
    self->cuda.unmap(WAYTATOR_RECORD_DRAW_PLANES, self->resources, device->stream);
  }

  self->cuda.pop(&previous);
  return copied;
}

//what was drawn into frame in memory, waiting for the gpu to be done
static gboolean
waytator_record_draw_read_planes(WaytatorRecordDraw *self,
                                 AVFrame            *frame)
{
  while (glGetError() != GL_NO_ERROR)
    ;
  glPixelStorei(GL_PACK_ALIGNMENT, 1);

  glBindFramebuffer(GL_FRAMEBUFFER, self->framebuffers[WAYTATOR_RECORD_DRAW_LUMA]);
  glPixelStorei(GL_PACK_ROW_LENGTH, frame->linesize[0]);
  glReadPixels(0, 0, self->width, self->height, GL_RED, GL_UNSIGNED_BYTE, frame->data[0]);

  glBindFramebuffer(GL_FRAMEBUFFER, self->framebuffers[WAYTATOR_RECORD_DRAW_CHROMA]);
  if (frame->format == AV_PIX_FMT_NV12) {
    glPixelStorei(GL_PACK_ROW_LENGTH, frame->linesize[1] / 2);
    glReadPixels(0, 0, self->width / 2, self->height / 2, GL_RG, GL_UNSIGNED_BYTE, frame->data[1]);
  } else {
    //split here rather than read one channel at a time: Mesa keeps what it read last without noting which
    //channel it was, and can give the first one again for the second
    if (self->chroma == NULL)
      self->chroma = g_malloc((gsize) self->width * self->height / 2);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glReadPixels(0, 0, self->width / 2, self->height / 2, GL_RG, GL_UNSIGNED_BYTE, self->chroma);
    for (int row = 0; row < self->height / 2; row++) {
      const guint8 *both = self->chroma + (gsize) row * self->width;
      guint8 *u = frame->data[1] + (gsize) row * frame->linesize[1];
      guint8 *v = frame->data[2] + (gsize) row * frame->linesize[2];

      for (int x = 0; x < self->width / 2; x++) {
        u[x] = both[2 * x];
        v[x] = both[2 * x + 1];
      }
    }
  }
  return glGetError() == GL_NO_ERROR;
}

//what was drawn into frame on the cuda device, by way of memory
static gboolean
waytator_record_draw_upload_planes(WaytatorRecordDraw *self,
                                   AVFrame            *frame)
{
  if (self->memory == NULL) {
    self->memory = av_frame_alloc();
    self->memory->format = AV_PIX_FMT_NV12;
    self->memory->width = self->width;
    self->memory->height = self->height;
    if (av_frame_get_buffer(self->memory, 0) < 0) {
      av_frame_free(&self->memory);
      return FALSE;
    }
  }
  return waytator_record_draw_read_planes(self, self->memory)
      && av_hwframe_transfer_data(frame, self->memory, 0) >= 0;
}

gboolean
waytator_record_draw_picture(WaytatorRecordDraw       *self,
                             const AVFrame            *picture,
                             const WaytatorRecordArea *from,
                             AVFrame                  *frame,
                             const WaytatorRecordArea *to,
                             GError                  **error)
{
  if (!waytator_record_draw_fill_planes(self, picture, from, to)) {
    g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "OpenGL can't draw it");
    return FALSE;
  }
  if (self->shared && waytator_record_draw_copy_planes(self, frame))
    return TRUE;
  if (self->shared)
    g_debug("The pictures go to NVENC through memory from here on: cuda can't read what OpenGL drew");
  self->shared = FALSE;

  if (self->device != NULL ? !waytator_record_draw_upload_planes(self, frame)
                           : !waytator_record_draw_read_planes(self, frame))
    return waytator_record_draw_fail(error, "what OpenGL drew can't be read");
  return TRUE;
}

void
waytator_record_draw_free(WaytatorRecordDraw *self)
{
  CUcontext previous;

  if (self == NULL)
    return;

  av_frame_free(&self->memory);
  g_free(self->chroma);
  if (self->resources[0] != NULL && self->cuda.push(waytator_record_draw_cuda_device(self)->context) == 0) {
    for (int plane = 0; plane < WAYTATOR_RECORD_DRAW_PLANES; plane++) {
      if (self->resources[plane] != NULL)
        self->cuda.unregister(self->resources[plane]);
    }
    self->cuda.pop(&previous);
  }

  //what OpenGL made goes with its context
  if (self->display != EGL_NO_DISPLAY) {
    eglMakeCurrent(self->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (self->context != EGL_NO_CONTEXT)
      eglDestroyContext(self->display, self->context);
    eglTerminate(self->display);
    eglReleaseThread();
  }
  g_clear_pointer(&self->gbm, gbm_device_destroy);
  if (self->drm_fd >= 0)
    close(self->drm_fd);
  if (self->library != NULL)
    dlclose(self->library);
  av_buffer_unref(&self->device);
  g_free(self);
}
