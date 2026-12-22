//an nvidia driver for a machine without one: as much of libcuda and libnvidia-encode as FFmpeg's h264_nvenc and
//cuda device call, and cuda's sharing with OpenGL, which waytator-record-draw.c calls. both are loaded by name, so a test only has to put them in its library
//path. what it assumes about the real one:
//- memory on the gpu is ordinary memory here, and everything is finished by the time a call returns
//- there is room for any number of pictures, or as many as the file named by WAYTATOR_FAKE_NVIDIA_ROOM says
//- an encoder takes NV12 pictures of 145 by 49 and up, and makes H.264 only. libx264 makes it here
//- a forced keyframe is an idr picture only when one was asked for, like the real one
//- a texture can be shared when its OpenGL context is current, and read only while it is mapped. the pixels are
//  whatever the OpenGL here drew, on any gpu. with WAYTATOR_FAKE_NVIDIA_UNSHARED set none can be, which is what
//  the real one says to a context on another gpu
//the encoders that are opened and the pictures they get are written down, one per line, in the file named by
//WAYTATOR_FAKE_NVIDIA_LOG
#include <GL/gl.h>
#include <GL/glext.h>
#include <ffnvcodec/dynlink_cuda.h>
#include <ffnvcodec/nvEncodeAPI.h>
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define EXPORT __attribute__((visibility("default")))

//----- libcuda

//functions FFmpeg wants to find and the paths tested here never call
#define MISSING(name)                  \
  EXPORT CUresult name(void);          \
  EXPORT CUresult                      \
  name(void)                           \
  {                                    \
    return CUDA_ERROR_UNKNOWN;   \
  }

MISSING(cuCtxSynchronize)
MISSING(cuCtxGetStreamPriorityRange)
MISSING(cuCtxSetLimit)
MISSING(cuMemAllocPitch_v2)
MISSING(cuMemAllocManaged)
MISSING(cuMemsetD8Async)
MISSING(cuMemsetD16Async)
MISSING(cuMemsetD32Async)
MISSING(cuMemsetD2D8Async)
MISSING(cuMemsetD2D16Async)
MISSING(cuMemsetD2D32Async)
MISSING(cuMemAllocAsync)
MISSING(cuMemFreeAsync)
MISSING(cuMemcpy)
MISSING(cuMemcpyAsync)
MISSING(cuMemcpyHtoD_v2)
MISSING(cuMemcpyHtoDAsync_v2)
MISSING(cuMemcpyDtoH_v2)
MISSING(cuMemcpyDtoHAsync_v2)
MISSING(cuMemcpyDtoD_v2)
MISSING(cuMemcpyDtoDAsync_v2)
MISSING(cuCtxGetDevice)
MISSING(cuDevicePrimaryCtxRetain)
MISSING(cuDevicePrimaryCtxRelease)
MISSING(cuDevicePrimaryCtxSetFlags)
MISSING(cuDevicePrimaryCtxGetState)
MISSING(cuDevicePrimaryCtxReset)
MISSING(cuStreamCreate)
MISSING(cuStreamCreateWithPriority)
MISSING(cuStreamQuery)
MISSING(cuStreamDestroy_v2)
MISSING(cuStreamAddCallback)
MISSING(cuStreamWaitEvent)
MISSING(cuEventCreate)
MISSING(cuEventDestroy_v2)
MISSING(cuEventSynchronize)
MISSING(cuEventQuery)
MISSING(cuEventRecord)
MISSING(cuLaunchKernel)
MISSING(cuLaunchHostFunc)
MISSING(cuLinkCreate)
MISSING(cuLinkAddData)
MISSING(cuLinkComplete)
MISSING(cuLinkDestroy)
MISSING(cuModuleLoadData)
MISSING(cuModuleUnload)
MISSING(cuModuleGetFunction)
MISSING(cuModuleGetGlobal)
MISSING(cuTexObjectCreate)
MISSING(cuTexObjectDestroy)
MISSING(cuGLGetDevices_v2)
MISSING(cuGraphicsResourceGetMappedPointer_v2)
MISSING(cuArrayCreate_v2)
MISSING(cuArray3DCreate_v2)
MISSING(cuArrayDestroy)
MISSING(cuArray3DGetDescriptor_v2)
//a declaration and the start of the definition in one
#define CUDA(name, ...) \
  EXPORT CUresult name(__VA_ARGS__); \
  EXPORT CUresult name(__VA_ARGS__)

static __thread CUcontext current_context;

//a texture of OpenGL's that is shared, which is also the array its pixels are read as
struct CUgraphicsResource_st {
  GLuint texture;
  int mapped;
};

CUDA(cuInit, unsigned int flags)
{
  (void) flags;
  return CUDA_SUCCESS;
}

CUDA(cuDriverGetVersion, int *version)
{
  *version = 12080;
  return CUDA_SUCCESS;
}

CUDA(cuDeviceGetCount, int *count)
{
  *count = 1;
  return CUDA_SUCCESS;
}

CUDA(cuDeviceGet, CUdevice *device, int ordinal)
{
  *device = 0;
  return ordinal == 0 ? CUDA_SUCCESS : CUDA_ERROR_UNKNOWN;
}

//only the alignment of a picture's rows is asked for
CUDA(cuDeviceGetAttribute, int *value, CUdevice_attribute attribute, CUdevice device)
{
  (void) attribute;
  (void) device;
  *value = 256;
  return CUDA_SUCCESS;
}

CUDA(cuDeviceGetName, char *name, int length, CUdevice device)
{
  (void) device;
  snprintf(name, (size_t) length, "Fake NVIDIA");
  return CUDA_SUCCESS;
}

CUDA(cuDeviceComputeCapability, int *major, int *minor, CUdevice device)
{
  (void) device;
  *major = 9;
  *minor = 0;
  return CUDA_SUCCESS;
}

CUDA(cuCtxCreate_v2, CUcontext *context, unsigned int flags, CUdevice device)
{
  (void) flags;
  (void) device;
  *context = calloc(1, 1);
  current_context = *context;
  return CUDA_SUCCESS;
}

CUDA(cuCtxPushCurrent_v2, CUcontext context)
{
  current_context = context;
  return CUDA_SUCCESS;
}

CUDA(cuCtxPopCurrent_v2, CUcontext *context)
{
  *context = current_context;
  current_context = NULL;
  return CUDA_SUCCESS;
}

CUDA(cuCtxGetCurrent, CUcontext *context)
{
  *context = current_context;
  return CUDA_SUCCESS;
}

CUDA(cuCtxDestroy_v2, CUcontext context)
{
  free(context);
  return CUDA_SUCCESS;
}

//whether one more picture fits, which it then takes up
static int
take_room(void)
{
  const char *path = getenv("WAYTATOR_FAKE_NVIDIA_ROOM");
  FILE *file = path != NULL ? fopen(path, "r+e") : NULL;
  int room = 0;

  if (file == NULL)
    return 1;
  if (fscanf(file, "%d", &room) == 1 && room > 0) {
    rewind(file);
    fprintf(file, "%d\n", room - 1);
  }
  fclose(file);
  return room > 0;
}

CUDA(cuMemAlloc_v2, CUdeviceptr *pointer, size_t size)
{
  if (!take_room())
    return CUDA_ERROR_UNKNOWN;
  *pointer = (CUdeviceptr) (uintptr_t) malloc(size);
  return *pointer != 0 ? CUDA_SUCCESS : CUDA_ERROR_UNKNOWN;
}

CUDA(cuMemFree_v2, CUdeviceptr pointer)
{
  free((void *) (uintptr_t) pointer);
  return CUDA_SUCCESS;
}

CUDA(cuMemHostAlloc, void **pointer, size_t size, unsigned int flags)
{
  (void) flags;
  *pointer = malloc(size);
  return *pointer != NULL ? CUDA_SUCCESS : CUDA_ERROR_UNKNOWN;
}

CUDA(cuMemFreeHost, void *pointer)
{
  free(pointer);
  return CUDA_SUCCESS;
}

CUDA(cuGraphicsGLRegisterImage, CUgraphicsResource *resource, GLuint texture, GLenum target, unsigned int flags)
{
  if (getenv("WAYTATOR_FAKE_NVIDIA_UNSHARED") != NULL)
    return CUDA_ERROR_UNKNOWN;
  if (current_context == NULL || target != GL_TEXTURE_2D || flags != CU_GRAPHICS_REGISTER_FLAGS_READ_ONLY
      || !glIsTexture(texture))
    return CUDA_ERROR_UNKNOWN;
  *resource = calloc(1, sizeof **resource);
  (*resource)->texture = texture;
  return CUDA_SUCCESS;
}

CUDA(cuGraphicsUnregisterResource, CUgraphicsResource resource)
{
  free(resource);
  return CUDA_SUCCESS;
}

CUDA(cuGraphicsMapResources, unsigned int count, CUgraphicsResource *resources, CUstream stream)
{
  (void) stream;
  for (unsigned int i = 0; i < count; i++)
    resources[i]->mapped = 1;
  return CUDA_SUCCESS;
}

CUDA(cuGraphicsUnmapResources, unsigned int count, CUgraphicsResource *resources, CUstream stream)
{
  (void) stream;
  for (unsigned int i = 0; i < count; i++)
    resources[i]->mapped = 0;
  return CUDA_SUCCESS;
}

CUDA(cuGraphicsSubResourceGetMappedArray, CUarray *array, CUgraphicsResource resource, unsigned int index, unsigned int level)
{
  *array = (CUarray) resource;
  return resource->mapped && index == 0 && level == 0 ? CUDA_SUCCESS : CUDA_ERROR_UNKNOWN;
}

//the whole of a shared texture, the only part that is asked for
static CUresult
copy_texture(const CUDA_MEMCPY2D *copy)
{
  const struct CUgraphicsResource_st *resource = (const struct CUgraphicsResource_st *) copy->srcArray;
  GLint width;
  GLint height;
  GLint format;
  int channels;

  glBindTexture(GL_TEXTURE_2D, resource->texture);
  glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &width);
  glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &height);
  glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
  channels = format == GL_RG8 ? 2 : 1;
  if (!resource->mapped || copy->srcXInBytes != 0 || copy->srcY != 0 || copy->dstXInBytes != 0 || copy->dstY != 0
      || copy->dstMemoryType != CU_MEMORYTYPE_DEVICE || copy->WidthInBytes != (size_t) (width * channels)
      || copy->Height != (size_t) height || copy->dstPitch < copy->WidthInBytes)
    return CUDA_ERROR_UNKNOWN;

  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glPixelStorei(GL_PACK_ROW_LENGTH, (GLint) copy->dstPitch / channels);
  glGetTexImage(GL_TEXTURE_2D, 0, channels == 2 ? GL_RG : GL_RED, GL_UNSIGNED_BYTE, (void *) (uintptr_t) copy->dstDevice);
  return glGetError() == GL_NO_ERROR ? CUDA_SUCCESS : CUDA_ERROR_UNKNOWN;
}

CUDA(cuMemcpy2D_v2, const CUDA_MEMCPY2D *copy)
{
  const char *source = copy->srcMemoryType == CU_MEMORYTYPE_HOST ? copy->srcHost : (const char *) (uintptr_t) copy->srcDevice;
  char *destination = copy->dstMemoryType == CU_MEMORYTYPE_HOST ? copy->dstHost : (char *) (uintptr_t) copy->dstDevice;

  if (current_context == NULL || copy->dstMemoryType == CU_MEMORYTYPE_ARRAY)
    return CUDA_ERROR_UNKNOWN;
  if (copy->srcMemoryType == CU_MEMORYTYPE_ARRAY)
    return copy_texture(copy);

  source += copy->srcY * copy->srcPitch + copy->srcXInBytes;
  destination += copy->dstY * copy->dstPitch + copy->dstXInBytes;
  for (size_t row = 0; row < copy->Height; row++)
    memcpy(destination + row * copy->dstPitch, source + row * copy->srcPitch, copy->WidthInBytes);
  return CUDA_SUCCESS;
}

CUDA(cuMemcpy2DAsync_v2, const CUDA_MEMCPY2D *copy, CUstream stream)
{
  (void) stream;
  return cuMemcpy2D_v2(copy);
}

CUDA(cuStreamSynchronize, CUstream stream)
{
  (void) stream;
  return CUDA_SUCCESS;
}

CUDA(cuGetErrorName, CUresult error, const char **text)
{
  *text = error == CUDA_SUCCESS ? "no error" : "not in the fake driver";
  return CUDA_SUCCESS;
}

CUDA(cuGetErrorString, CUresult error, const char **text)
{
  return cuGetErrorName(error, text);
}

//----- libnvidia-encode

typedef struct {
  AVCodecContext *x264;
  int width;
  int height;
  int64_t count;
} Session;

//a picture to encode, in memory of its own or somebody else's
typedef struct {
  uint8_t *pixels;
  uint8_t *owned;
  uint32_t pitch;
} Picture;

typedef struct {
  uint8_t *data;
  int size;
  uint64_t time;
  uint64_t duration;
  NV_ENC_PIC_TYPE type;
} Output;

static void
write_down(const char *format,
           ...)
{
  const char *path = getenv("WAYTATOR_FAKE_NVIDIA_LOG");
  FILE *file = path != NULL ? fopen(path, "ae") : NULL;
  va_list arguments;

  if (file == NULL)
    return;
  va_start(arguments, format);
  vfprintf(file, format, arguments);
  va_end(arguments);
  fclose(file);
}

static NVENCSTATUS NVENCAPI
open_session(NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS *params,
             void                                **encoder)
{
  if (params->deviceType != NV_ENC_DEVICE_TYPE_CUDA || params->device == NULL)
    return NV_ENC_ERR_INVALID_DEVICE;
  *encoder = calloc(1, sizeof(Session));
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
get_codec_count(void     *encoder,
                uint32_t *count)
{
  (void) encoder;
  *count = 1;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
get_codecs(void     *encoder,
           GUID     *codecs,
           uint32_t  size,
           uint32_t *count)
{
  (void) encoder;
  if (size < 1)
    return NV_ENC_ERR_INVALID_PARAM;
  codecs[0] = NV_ENC_CODEC_H264_GUID;
  *count = 1;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
get_caps(void              *encoder,
         GUID               codec,
         NV_ENC_CAPS_PARAM *params,
         int               *value)
{
  (void) encoder;
  (void) codec;
  switch (params->capsToQuery) {
  case NV_ENC_CAPS_WIDTH_MAX:
  case NV_ENC_CAPS_HEIGHT_MAX:
    *value = 4096;
    break;
  case NV_ENC_CAPS_NUM_MAX_BFRAMES:
    *value = 4;
    break;
  default:
    *value = 1;
    break;
  }
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
get_preset(void                 *encoder,
           GUID                  codec,
           GUID                  preset,
           NV_ENC_TUNING_INFO    tuning,
           NV_ENC_PRESET_CONFIG *config)
{
  (void) encoder;
  (void) codec;
  (void) preset;
  (void) tuning;
  config->presetCfg.gopLength = 250;
  config->presetCfg.frameIntervalP = 1;
  config->presetCfg.rcParams.averageBitRate = 5000000;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
initialize(void                     *encoder,
           NV_ENC_INITIALIZE_PARAMS *params)
{
  Session *session = encoder;
  const NV_ENC_CONFIG *config = params->encodeConfig;
  const NV_ENC_CONFIG_H264_VUI_PARAMETERS *vui = &config->encodeCodecConfig.h264Config.h264VUIParameters;
  const int constant = config->rcParams.rateControlMode == NV_ENC_PARAMS_RC_CONSTQP;
  AVCodecContext *x264;

  if (params->encodeWidth < 145 || params->encodeHeight < 49)
    return NV_ENC_ERR_INVALID_PARAM;

  session->width = (int) params->encodeWidth;
  session->height = (int) params->encodeHeight;
  x264 = session->x264 = avcodec_alloc_context3(avcodec_find_encoder_by_name("libx264"));
  x264->width = session->width;
  x264->height = session->height;
  x264->pix_fmt = AV_PIX_FMT_NV12;
  x264->time_base = (AVRational) { (int) params->frameRateDen, (int) params->frameRateNum };
  x264->framerate = (AVRational) { (int) params->frameRateNum, (int) params->frameRateDen };
  x264->gop_size = (int) config->gopLength;
  x264->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
  x264->color_range = vui->videoFullRangeFlag ? AVCOL_RANGE_JPEG : AVCOL_RANGE_MPEG;
  x264->colorspace = (enum AVColorSpace) vui->colourMatrix;
  x264->color_primaries = (enum AVColorPrimaries) vui->colourPrimaries;
  x264->color_trc = (enum AVColorTransferCharacteristic) vui->transferCharacteristics;
  x264->thread_count = 1;
  av_opt_set(x264->priv_data, "preset", "ultrafast", 0);
  av_opt_set(x264->priv_data, "tune", "zerolatency", 0);
  av_opt_set_int(x264->priv_data, "forced-idr", 1, 0);
  if (constant)
    av_opt_set_int(x264->priv_data, "qp", config->rcParams.constQP.qpInterP, 0);
  else
    x264->bit_rate = config->rcParams.averageBitRate;
  if (avcodec_open2(x264, NULL, NULL) < 0)
    return NV_ENC_ERR_GENERIC;

  write_down("open %dx%d %s %u\n", session->width, session->height, constant ? "constqp" : "rate",
             constant ? config->rcParams.constQP.qpInterP : config->rcParams.averageBitRate);
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
create_input(void                       *encoder,
             NV_ENC_CREATE_INPUT_BUFFER *params)
{
  Picture *picture;

  (void) encoder;
  if (params->bufferFmt != NV_ENC_BUFFER_FORMAT_NV12)
    return NV_ENC_ERR_UNSUPPORTED_PARAM;
  picture = calloc(1, sizeof *picture);
  picture->pitch = (params->width + 255) & ~255u;
  picture->pixels = picture->owned = malloc((size_t) picture->pitch * params->height * 3 / 2);
  params->inputBuffer = picture;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
destroy_input(void               *encoder,
              NV_ENC_INPUT_PTR    input)
{
  Picture *picture = input;

  (void) encoder;
  free(picture->owned);
  free(picture);
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
lock_input(void                     *encoder,
           NV_ENC_LOCK_INPUT_BUFFER *params)
{
  Picture *picture = params->inputBuffer;

  (void) encoder;
  params->bufferDataPtr = picture->pixels;
  params->pitch = picture->pitch;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
unlock_input(void            *encoder,
             NV_ENC_INPUT_PTR input)
{
  (void) encoder;
  (void) input;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
create_output(void                           *encoder,
              NV_ENC_CREATE_BITSTREAM_BUFFER *params)
{
  (void) encoder;
  params->bitstreamBuffer = calloc(1, sizeof(Output));
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
destroy_output(void             *encoder,
               NV_ENC_OUTPUT_PTR bitstream)
{
  Output *output = bitstream;

  (void) encoder;
  free(output->data);
  free(output);
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
register_resource(void                     *encoder,
                  NV_ENC_REGISTER_RESOURCE *params)
{
  Picture *picture;

  (void) encoder;
  if (params->resourceType != NV_ENC_INPUT_RESOURCE_TYPE_CUDADEVICEPTR
      || params->bufferFormat != NV_ENC_BUFFER_FORMAT_NV12)
    return NV_ENC_ERR_UNSUPPORTED_PARAM;
  picture = calloc(1, sizeof *picture);
  picture->pixels = params->resourceToRegister;
  picture->pitch = params->pitch;
  params->registeredResource = picture;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
unregister_resource(void                 *encoder,
                    NV_ENC_REGISTERED_PTR resource)
{
  (void) encoder;
  free(resource);
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
map_resource(void                      *encoder,
             NV_ENC_MAP_INPUT_RESOURCE *params)
{
  (void) encoder;
  params->mappedResource = params->registeredResource;
  params->mappedBufferFmt = NV_ENC_BUFFER_FORMAT_NV12;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
unmap_resource(void            *encoder,
               NV_ENC_INPUT_PTR resource)
{
  (void) encoder;
  (void) resource;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
encode(void               *encoder,
       NV_ENC_PIC_PARAMS  *params)
{
  Session *session = encoder;
  const Picture *picture = params->inputBuffer;
  const int idr = (params->encodePicFlags & NV_ENC_PIC_FLAG_FORCEIDR) != 0;
  const int intra = (params->encodePicFlags & NV_ENC_PIC_FLAG_FORCEINTRA) != 0;
  Output *output = params->outputBitstream;
  NVENCSTATUS status = NV_ENC_ERR_GENERIC;
  AVPacket *packet;
  AVFrame *frame;

  if ((params->encodePicFlags & NV_ENC_PIC_FLAG_EOS) != 0)
    return NV_ENC_SUCCESS;

  frame = av_frame_alloc();
  packet = av_packet_alloc();
  frame->format = AV_PIX_FMT_NV12;
  frame->width = session->width;
  frame->height = session->height;
  frame->data[0] = picture->pixels;
  frame->data[1] = picture->pixels + (size_t) picture->pitch * (size_t) session->height;
  frame->linesize[0] = frame->linesize[1] = (int) picture->pitch;
  frame->pts = session->count++;
  frame->pict_type = idr ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
  if (avcodec_send_frame(session->x264, frame) >= 0 && avcodec_receive_packet(session->x264, packet) >= 0) {
    free(output->data);
    output->data = malloc((size_t) packet->size);
    memcpy(output->data, packet->data, (size_t) packet->size);
    output->size = packet->size;
    output->time = params->inputTimeStamp;
    output->duration = params->inputDuration;
    output->type = (packet->flags & AV_PKT_FLAG_KEY) != 0 ? NV_ENC_PIC_TYPE_IDR : NV_ENC_PIC_TYPE_P;
    status = NV_ENC_SUCCESS;
  }
  write_down("picture %s %s\n", picture->owned != NULL ? "memory" : "cuda", idr ? "idr" : intra ? "intra" : "-");
  av_packet_free(&packet);
  av_frame_free(&frame);
  return status;
}

static NVENCSTATUS NVENCAPI
lock_output(void                  *encoder,
            NV_ENC_LOCK_BITSTREAM *params)
{
  const Output *output = params->outputBitstream;

  (void) encoder;
  params->bitstreamBufferPtr = output->data;
  params->bitstreamSizeInBytes = (uint32_t) output->size;
  params->outputTimeStamp = output->time;
  params->outputDuration = output->duration;
  params->pictureType = output->type;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
unlock_output(void             *encoder,
              NV_ENC_OUTPUT_PTR bitstream)
{
  (void) encoder;
  (void) bitstream;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
get_headers(void                          *encoder,
            NV_ENC_SEQUENCE_PARAM_PAYLOAD *params)
{
  const Session *session = encoder;

  if (session->x264->extradata_size > (int) params->inBufferSize)
    return NV_ENC_ERR_NOT_ENOUGH_BUFFER;
  memcpy(params->spsppsBuffer, session->x264->extradata, (size_t) session->x264->extradata_size);
  *params->outSPSPPSPayloadSize = (uint32_t) session->x264->extradata_size;
  return NV_ENC_SUCCESS;
}

static NVENCSTATUS NVENCAPI
set_streams(void                *encoder,
            NV_ENC_CUSTREAM_PTR  input,
            NV_ENC_CUSTREAM_PTR  output)
{
  (void) encoder;
  (void) input;
  (void) output;
  return NV_ENC_SUCCESS;
}

static const char *NVENCAPI
last_error(void *encoder)
{
  (void) encoder;
  return "";
}

static NVENCSTATUS NVENCAPI
destroy(void *encoder)
{
  Session *session = encoder;

  avcodec_free_context(&session->x264);
  free(session);
  return NV_ENC_SUCCESS;
}

EXPORT NVENCSTATUS NVENCAPI NvEncodeAPIGetMaxSupportedVersion(uint32_t *version);
EXPORT NVENCSTATUS NVENCAPI NvEncodeAPICreateInstance(NV_ENCODE_API_FUNCTION_LIST *functions);

//newer than any FFmpeg asks for
EXPORT NVENCSTATUS NVENCAPI
NvEncodeAPIGetMaxSupportedVersion(uint32_t *version)
{
  *version = 99 << 4;
  return NV_ENC_SUCCESS;
}

EXPORT NVENCSTATUS NVENCAPI
NvEncodeAPICreateInstance(NV_ENCODE_API_FUNCTION_LIST *functions)
{
  functions->nvEncOpenEncodeSessionEx = open_session;
  functions->nvEncGetEncodeGUIDCount = get_codec_count;
  functions->nvEncGetEncodeGUIDs = get_codecs;
  functions->nvEncGetEncodeCaps = get_caps;
  functions->nvEncGetEncodePresetConfigEx = get_preset;
  functions->nvEncInitializeEncoder = initialize;
  functions->nvEncCreateInputBuffer = create_input;
  functions->nvEncDestroyInputBuffer = destroy_input;
  functions->nvEncLockInputBuffer = lock_input;
  functions->nvEncUnlockInputBuffer = unlock_input;
  functions->nvEncCreateBitstreamBuffer = create_output;
  functions->nvEncDestroyBitstreamBuffer = destroy_output;
  functions->nvEncRegisterResource = register_resource;
  functions->nvEncUnregisterResource = unregister_resource;
  functions->nvEncMapInputResource = map_resource;
  functions->nvEncUnmapInputResource = unmap_resource;
  functions->nvEncEncodePicture = encode;
  functions->nvEncLockBitstream = lock_output;
  functions->nvEncUnlockBitstream = unlock_output;
  functions->nvEncGetSequenceParams = get_headers;
  functions->nvEncSetIOCudaStreams = set_streams;
  functions->nvEncGetLastErrorString = last_error;
  functions->nvEncDestroyEncoder = destroy;
  return NV_ENC_SUCCESS;
}
