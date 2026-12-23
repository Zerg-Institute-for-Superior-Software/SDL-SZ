/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The Media Foundation backend with a fake Media Foundation that has one camera. The rest
   of the camera subsystem is the one of the library, and uses the backend in this file. */

#include "SDL_internal.h"
#include "core/windows/SDL_windows.h"

static HMODULE FakeLoadLibrary(const TCHAR *name);
static FARPROC FakeGetProcAddress(HMODULE module, const char *name);
static BOOL FakeFreeLibrary(HMODULE module);

#undef LoadLibrary
#define LoadLibrary FakeLoadLibrary
#undef GetProcAddress
#define GetProcAddress FakeGetProcAddress
#undef FreeLibrary
#define FreeLibrary FakeFreeLibrary

#include "camera/mediafoundation/SDL_camera_mediafoundation.c"

#undef LoadLibrary
#undef GetProcAddress
#undef FreeLibrary

#include <mferror.h>

#include "regression.h"

/* What a media buffer can do in addition to IMFMediaBuffer */
typedef enum BufferType
{
    BUFFER_1D,          /* nothing */
    BUFFER_2D,          /* IMF2DBuffer, like Windows 7 */
    BUFFER_2D_WITH_SIZE /* IMF2DBuffer and IMF2DBuffer2 */
} BufferType;

typedef struct FakeMediaType
{
    IMFMediaType iface;
    GUID subtype;
    UINT64 frame_size;
    UINT64 frame_rate;
    INT32 stride; /* 0 if the attribute isn't set */
} FakeMediaType;

static struct
{
    FakeMediaType type;
    BufferType buffer_type;
    bool broken; /* it can't be activated */
    int width;
    int height;
    BYTE *memory;    /* The picture, with as much memory before and after it that isn't part of it */
    BYTE *start;     /* where the memory of the picture starts */
    BYTE *scanline0; /* the top row of the picture */
    LONG pitch;      /* from the top row to the next one */
    DWORD length;
} camera;

/* The interfaces that the backend got and didn't release yet, and the buffers that are locked */
static SDL_AtomicInt num_references;
static SDL_AtomicInt num_locks;

#define DEFINE_FAKE_RELEASE(type)                                 \
    static ULONG STDMETHODCALLTYPE type##_Fake_Release(type *This) \
    {                                                             \
        return (ULONG)(SDL_AddAtomicInt(&num_references, -1) - 1); \
    }

static void AddReference(void)
{
    SDL_AddAtomicInt(&num_references, 1);
}

/* Media buffer. All of its interfaces belong to the same picture. */

static IMFMediaBuffer fake_buffer;
static IMF2DBuffer fake_buffer2d;
static IMF2DBuffer2 fake_buffer2d2;

DEFINE_FAKE_RELEASE(IMFMediaBuffer)
DEFINE_FAKE_RELEASE(IMF2DBuffer)
DEFINE_FAKE_RELEASE(IMF2DBuffer2)

static HRESULT STDMETHODCALLTYPE Buffer_QueryInterface(IMFMediaBuffer *This, REFIID riid, void **object)
{
    if (camera.buffer_type != BUFFER_1D && WIN_IsEqualGUID(riid, &SDL_IID_IMF2DBuffer)) {
        *object = &fake_buffer2d;
    } else if (camera.buffer_type == BUFFER_2D_WITH_SIZE && WIN_IsEqualGUID(riid, &SDL_IID_IMF2DBuffer2)) {
        *object = &fake_buffer2d2;
    } else {
        *object = NULL;
        return E_NOINTERFACE;
    }
    AddReference();
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Buffer_Lock(IMFMediaBuffer *This, BYTE **buffer, DWORD *max_length, DWORD *current_length)
{
    SDL_AddAtomicInt(&num_locks, 1);
    *buffer = camera.start;
    if (max_length) {
        *max_length = camera.length;
    }
    if (current_length) {
        *current_length = camera.length;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Buffer_Unlock(IMFMediaBuffer *This)
{
    SDL_AddAtomicInt(&num_locks, -1);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Buffer2D_Lock2D(IMF2DBuffer *This, BYTE **scanline0, LONG *pitch)
{
    SDL_AddAtomicInt(&num_locks, 1);
    *scanline0 = camera.scanline0;
    *pitch = camera.pitch;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Buffer2D_Unlock2D(IMF2DBuffer *This)
{
    SDL_AddAtomicInt(&num_locks, -1);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Buffer2D2_Lock2DSize(IMF2DBuffer2 *This, MF2DBuffer_LockFlags flags, BYTE **scanline0, LONG *pitch, BYTE **start, DWORD *length)
{
    SDL_AddAtomicInt(&num_locks, 1);
    *scanline0 = camera.scanline0;
    *pitch = camera.pitch;
    *start = camera.start;
    *length = camera.length;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Buffer2D2_Unlock2D(IMF2DBuffer2 *This)
{
    SDL_AddAtomicInt(&num_locks, -1);
    return S_OK;
}

static IMFMediaBufferVtbl fake_buffer_vtbl = {
    .QueryInterface = Buffer_QueryInterface,
    .Release = IMFMediaBuffer_Fake_Release,
    .Lock = Buffer_Lock,
    .Unlock = Buffer_Unlock
};

static IMF2DBufferVtbl fake_buffer2d_vtbl = {
    .Release = IMF2DBuffer_Fake_Release,
    .Lock2D = Buffer2D_Lock2D,
    .Unlock2D = Buffer2D_Unlock2D
};

static IMF2DBuffer2Vtbl fake_buffer2d2_vtbl = {
    .Release = IMF2DBuffer2_Fake_Release,
    .Lock2DSize = Buffer2D2_Lock2DSize,
    .Unlock2D = Buffer2D2_Unlock2D
};

static IMFMediaBuffer fake_buffer = { &fake_buffer_vtbl };
static IMF2DBuffer fake_buffer2d = { &fake_buffer2d_vtbl };
static IMF2DBuffer2 fake_buffer2d2 = { &fake_buffer2d2_vtbl };

/* Sample */

DEFINE_FAKE_RELEASE(IMFSample)

/* The clock of the camera has been running for 10 days when SDL is initialized, and it isn't very precise */
#define CAMERA_CLOCK_START (SDL_SECONDS_TO_NS((Uint64)10 * 24 * 60 * 60))
#define CAMERA_CLOCK_STEP  SDL_US_TO_NS(100)

static int num_samples;           /* since the camera was plugged in */
static LONGLONG sample_time;      /* of the last sample, in units of 100 ns */
static bool (*has_time)(int sample); /* NULL if all samples have one */

static HRESULT STDMETHODCALLTYPE Sample_GetSampleTime(IMFSample *This, LONGLONG *time)
{
    if (has_time && !has_time(num_samples - 1)) {
        return MF_E_NO_SAMPLE_TIMESTAMP;
    }
    *time = sample_time;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Sample_ConvertToContiguousBuffer(IMFSample *This, IMFMediaBuffer **buffer)
{
    AddReference();
    *buffer = &fake_buffer;
    return S_OK;
}

static IMFSampleVtbl fake_sample_vtbl = {
    .Release = IMFSample_Fake_Release,
    .GetSampleTime = Sample_GetSampleTime,
    .ConvertToContiguousBuffer = Sample_ConvertToContiguousBuffer
};

static IMFSample fake_sample = { &fake_sample_vtbl };

/* Media type */

DEFINE_FAKE_RELEASE(IMFMediaType)

static HRESULT STDMETHODCALLTYPE MediaType_GetUINT32(IMFMediaType *This, REFGUID key, UINT32 *value)
{
    const FakeMediaType *type = (const FakeMediaType *)This;

    if (type->stride && WIN_IsEqualGUID(key, &SDL_MF_MT_DEFAULT_STRIDE)) {
        *value = (UINT32)type->stride;
        return S_OK;
    }
    return MF_E_ATTRIBUTENOTFOUND;
}

static HRESULT STDMETHODCALLTYPE MediaType_SetUINT32(IMFMediaType *This, REFGUID key, UINT32 value)
{
    if (WIN_IsEqualGUID(key, &SDL_MF_MT_DEFAULT_STRIDE)) {
        ((FakeMediaType *)This)->stride = (INT32)value;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE MediaType_GetUINT64(IMFMediaType *This, REFGUID key, UINT64 *value)
{
    const FakeMediaType *type = (const FakeMediaType *)This;

    if (WIN_IsEqualGUID(key, &SDL_MF_MT_FRAME_SIZE)) {
        *value = type->frame_size;
        return S_OK;
    } else if (WIN_IsEqualGUID(key, &SDL_MF_MT_FRAME_RATE)) {
        *value = type->frame_rate;
        return S_OK;
    }
    return MF_E_ATTRIBUTENOTFOUND;
}

static HRESULT STDMETHODCALLTYPE MediaType_SetUINT64(IMFMediaType *This, REFGUID key, UINT64 value)
{
    FakeMediaType *type = (FakeMediaType *)This;

    if (WIN_IsEqualGUID(key, &SDL_MF_MT_FRAME_SIZE)) {
        type->frame_size = value;
    } else if (WIN_IsEqualGUID(key, &SDL_MF_MT_FRAME_RATE)) {
        type->frame_rate = value;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE MediaType_GetGUID(IMFMediaType *This, REFGUID key, GUID *value)
{
    if (WIN_IsEqualGUID(key, &SDL_MF_MT_MAJOR_TYPE)) {
        *value = SDL_MFMediaType_Video;
        return S_OK;
    } else if (WIN_IsEqualGUID(key, &SDL_MF_MT_SUBTYPE)) {
        *value = ((const FakeMediaType *)This)->subtype;
        return S_OK;
    }
    return MF_E_ATTRIBUTENOTFOUND;
}

static HRESULT STDMETHODCALLTYPE MediaType_SetGUID(IMFMediaType *This, REFGUID key, REFGUID value)
{
    if (WIN_IsEqualGUID(key, &SDL_MF_MT_SUBTYPE)) {
        ((FakeMediaType *)This)->subtype = *value;
    }
    return S_OK;
}

static IMFMediaTypeVtbl fake_mediatype_vtbl = {
    .Release = IMFMediaType_Fake_Release,
    .GetUINT32 = MediaType_GetUINT32,
    .SetUINT32 = MediaType_SetUINT32,
    .GetUINT64 = MediaType_GetUINT64,
    .SetUINT64 = MediaType_SetUINT64,
    .GetGUID = MediaType_GetGUID,
    .SetGUID = MediaType_SetGUID
};

/* Source reader. It doesn't convert anything, so its media type is always the one of the camera. */

DEFINE_FAKE_RELEASE(IMFSourceReader)

static HRESULT STDMETHODCALLTYPE SourceReader_GetCurrentMediaType(IMFSourceReader *This, DWORD stream, IMFMediaType **type)
{
    AddReference();
    *type = &camera.type.iface;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE SourceReader_SetCurrentMediaType(IMFSourceReader *This, DWORD stream, DWORD *reserved, IMFMediaType *type)
{
    const FakeMediaType *wanted = (const FakeMediaType *)type;

    if (!WIN_IsEqualGUID(&wanted->subtype, &camera.type.subtype) || wanted->frame_size != camera.type.frame_size) {
        return MF_E_INVALIDMEDIATYPE;
    }
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE SourceReader_ReadSample(IMFSourceReader *This, DWORD stream, DWORD control_flags, DWORD *actual_stream, DWORD *stream_flags, LONGLONG *timestamp, IMFSample **sample)
{
    SDL_Delay(1);
    sample_time = (LONGLONG)((CAMERA_CLOCK_START + SDL_GetTicksNS()) / CAMERA_CLOCK_STEP * (CAMERA_CLOCK_STEP / 100));
    ++num_samples;
    *stream_flags = 0;
    AddReference();
    *sample = &fake_sample;
    return S_OK;
}

static IMFSourceReaderVtbl fake_reader_vtbl = {
    .Release = IMFSourceReader_Fake_Release,
    .GetCurrentMediaType = SourceReader_GetCurrentMediaType,
    .SetCurrentMediaType = SourceReader_SetCurrentMediaType,
    .ReadSample = SourceReader_ReadSample
};

static IMFSourceReader fake_reader = { &fake_reader_vtbl };

/* The camera, from its activation object to its only media type */

DEFINE_FAKE_RELEASE(IMFMediaTypeHandler)
DEFINE_FAKE_RELEASE(IMFStreamDescriptor)
DEFINE_FAKE_RELEASE(IMFPresentationDescriptor)
DEFINE_FAKE_RELEASE(IMFMediaSource)
DEFINE_FAKE_RELEASE(IMFActivate)
DEFINE_FAKE_RELEASE(IMFAttributes)

static HRESULT STDMETHODCALLTYPE TypeHandler_GetMediaTypeCount(IMFMediaTypeHandler *This, DWORD *count)
{
    *count = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE TypeHandler_GetMediaTypeByIndex(IMFMediaTypeHandler *This, DWORD index, IMFMediaType **type)
{
    AddReference();
    *type = &camera.type.iface;
    return S_OK;
}

static IMFMediaTypeHandlerVtbl fake_type_handler_vtbl = {
    .Release = IMFMediaTypeHandler_Fake_Release,
    .GetMediaTypeCount = TypeHandler_GetMediaTypeCount,
    .GetMediaTypeByIndex = TypeHandler_GetMediaTypeByIndex
};

static IMFMediaTypeHandler fake_type_handler = { &fake_type_handler_vtbl };

static HRESULT STDMETHODCALLTYPE StreamDescriptor_GetMediaTypeHandler(IMFStreamDescriptor *This, IMFMediaTypeHandler **handler)
{
    AddReference();
    *handler = &fake_type_handler;
    return S_OK;
}

static IMFStreamDescriptorVtbl fake_stream_descriptor_vtbl = {
    .Release = IMFStreamDescriptor_Fake_Release,
    .GetMediaTypeHandler = StreamDescriptor_GetMediaTypeHandler
};

static IMFStreamDescriptor fake_stream_descriptor = { &fake_stream_descriptor_vtbl };

static HRESULT STDMETHODCALLTYPE PresentationDescriptor_GetStreamDescriptorCount(IMFPresentationDescriptor *This, DWORD *count)
{
    *count = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE PresentationDescriptor_GetStreamDescriptorByIndex(IMFPresentationDescriptor *This, DWORD index, BOOL *selected, IMFStreamDescriptor **descriptor)
{
    AddReference();
    *selected = TRUE;
    *descriptor = &fake_stream_descriptor;
    return S_OK;
}

static IMFPresentationDescriptorVtbl fake_presentation_descriptor_vtbl = {
    .Release = IMFPresentationDescriptor_Fake_Release,
    .GetStreamDescriptorCount = PresentationDescriptor_GetStreamDescriptorCount,
    .GetStreamDescriptorByIndex = PresentationDescriptor_GetStreamDescriptorByIndex
};

static IMFPresentationDescriptor fake_presentation_descriptor = { &fake_presentation_descriptor_vtbl };

static HRESULT STDMETHODCALLTYPE MediaSource_CreatePresentationDescriptor(IMFMediaSource *This, IMFPresentationDescriptor **descriptor)
{
    AddReference();
    *descriptor = &fake_presentation_descriptor;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE MediaSource_Shutdown(IMFMediaSource *This)
{
    return S_OK;
}

static IMFMediaSourceVtbl fake_source_vtbl = {
    .Release = IMFMediaSource_Fake_Release,
    .CreatePresentationDescriptor = MediaSource_CreatePresentationDescriptor,
    .Shutdown = MediaSource_Shutdown
};

static IMFMediaSource fake_source = { &fake_source_vtbl };

static HRESULT STDMETHODCALLTYPE Activate_GetAllocatedString(IMFActivate *This, REFGUID key, LPWSTR *value, UINT32 *length)
{
    static const WCHAR text[] = L"Fake camera";

    *value = (LPWSTR)CoTaskMemAlloc(sizeof(text));
    REQUIRE(*value != NULL);
    memcpy(*value, text, sizeof(text));
    *length = SDL_arraysize(text) - 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Activate_ActivateObject(IMFActivate *This, REFIID riid, void **object)
{
    if (camera.broken) {
        *object = NULL;
        return E_FAIL;
    }
    AddReference();
    *object = &fake_source;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Activate_ShutdownObject(IMFActivate *This)
{
    return S_OK;
}

static IMFActivateVtbl fake_activate_vtbl = {
    .Release = IMFActivate_Fake_Release,
    .GetAllocatedString = Activate_GetAllocatedString,
    .ActivateObject = Activate_ActivateObject,
    .ShutdownObject = Activate_ShutdownObject
};

static IMFActivate fake_activate = { &fake_activate_vtbl };

static HRESULT STDMETHODCALLTYPE Attributes_SetGUID(IMFAttributes *This, REFGUID key, REFGUID value)
{
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Attributes_SetString(IMFAttributes *This, REFGUID key, LPCWSTR value)
{
    return S_OK;
}

static IMFAttributesVtbl fake_attributes_vtbl = {
    .Release = IMFAttributes_Fake_Release,
    .SetGUID = Attributes_SetGUID,
    .SetString = Attributes_SetString
};

static IMFAttributes fake_attributes = { &fake_attributes_vtbl };

/* The libraries */

static HRESULT WINAPI Fake_MFStartup(ULONG version, DWORD flags)
{
    return S_OK;
}

static HRESULT WINAPI Fake_MFShutdown(void)
{
    return S_OK;
}

static HRESULT WINAPI Fake_MFCreateAttributes(IMFAttributes **attributes, UINT32 initial_size)
{
    AddReference();
    *attributes = &fake_attributes;
    return S_OK;
}

static HRESULT WINAPI Fake_MFCreateMediaType(IMFMediaType **type)
{
    static FakeMediaType fake_type;

    AddReference();
    SDL_zero(fake_type);
    fake_type.iface.lpVtbl = &fake_mediatype_vtbl;
    *type = &fake_type.iface;
    return S_OK;
}

static LONG GetRowSize(DWORD format, DWORD width)
{
    switch (format) {
    case 20: /* D3DFMT_R8G8B8 */
        return (LONG)width * 3;
    case 21: /* D3DFMT_A8R8G8B8 */
    case 22: /* D3DFMT_X8R8G8B8 */
    case 31: /* D3DFMT_A2B10G10R10 */
        return (LONG)width * 4;
    case 23: /* D3DFMT_R5G6B5 */
    case 24: /* D3DFMT_X1R5G5B5 */
    case SDL_PIXELFORMAT_YUY2:
        return (LONG)width * 2;
    default:
        return (LONG)width; /* the luma plane of the planar formats */
    }
}

/* It only knows the format, and uncompressed RGB is bottom-up unless something else says that it isn't */
static HRESULT WINAPI Fake_MFGetStrideForBitmapInfoHeader(DWORD format, DWORD width, LONG *stride)
{
    const LONG size = (GetRowSize(format, width) + 3) & ~3;

    *stride = (format < 256) ? -size : size;
    return S_OK;
}

static HRESULT WINAPI Fake_MFEnumDeviceSources(IMFAttributes *attributes, IMFActivate ***activations, UINT32 *count)
{
    *activations = (IMFActivate **)CoTaskMemAlloc(sizeof(**activations));
    REQUIRE(*activations != NULL);
    AddReference();
    (*activations)[0] = &fake_activate;
    *count = 1;
    return S_OK;
}

static HRESULT WINAPI Fake_MFCreateDeviceSource(IMFAttributes *attributes, IMFMediaSource **source)
{
    AddReference();
    *source = &fake_source;
    return S_OK;
}

static HRESULT WINAPI Fake_MFCreateSourceReaderFromMediaSource(IMFMediaSource *source, IMFAttributes *attributes, IMFSourceReader **reader)
{
    AddReference();
    *reader = &fake_reader;
    return S_OK;
}

static HMODULE FakeLoadLibrary(const TCHAR *name)
{
    return GetModuleHandle(NULL);
}

static BOOL FakeFreeLibrary(HMODULE module)
{
    return TRUE;
}

static FARPROC FakeGetProcAddress(HMODULE module, const char *name)
{
#define FAKE_FUNCTION(function)                     \
    if (strcmp(name, #function) == 0) {             \
        return (FARPROC)(void (*)(void))Fake_##function; \
    }
    FAKE_FUNCTION(MFStartup)
    FAKE_FUNCTION(MFShutdown)
    FAKE_FUNCTION(MFCreateAttributes)
    FAKE_FUNCTION(MFCreateMediaType)
    FAKE_FUNCTION(MFGetStrideForBitmapInfoHeader)
    FAKE_FUNCTION(MFEnumDeviceSources)
    FAKE_FUNCTION(MFCreateDeviceSource)
    FAKE_FUNCTION(MFCreateSourceReaderFromMediaSource)
#undef FAKE_FUNCTION
    return NULL;
}

/* The tests */

#define OUTSIDE 0xEE /* a byte that isn't part of the picture */

/* A pitch of 0 stands for the default stride, that is, rows without unnecessary padding */
static void PlugInCamera(const GUID *subtype, BufferType buffer_type, int width, int height, LONG pitch, bool bottom_up)
{
    const LONG default_pitch = (GetRowSize(subtype->Data1, (DWORD)width) + 3) & ~3;
    const bool planar = (WIN_IsEqualGUID(subtype, &SDL_MFVideoFormat_NV12) || WIN_IsEqualGUID(subtype, &SDL_MFVideoFormat_NV21) ||
                         WIN_IsEqualGUID(subtype, &SDL_MFVideoFormat_YV12) || WIN_IsEqualGUID(subtype, &SDL_MFVideoFormat_IYUV));

    if (!pitch) {
        pitch = default_pitch;
    }

    SDL_zero(camera);
    camera.type.iface.lpVtbl = &fake_mediatype_vtbl;
    camera.type.subtype = *subtype;
    camera.type.frame_size = ((UINT64)width << 32) | (UINT64)height;
    camera.type.frame_rate = ((UINT64)30 << 32) | 1;
    camera.type.stride = bottom_up ? -default_pitch : default_pitch;
    camera.buffer_type = buffer_type;
    camera.width = width;
    camera.height = height;
    camera.length = (DWORD)(planar ? pitch * height * 3 / 2 : pitch * height);
    camera.memory = (BYTE *)malloc(3 * camera.length);
    REQUIRE(camera.memory != NULL);
    memset(camera.memory, OUTSIDE, 3 * camera.length);
    camera.start = camera.memory + camera.length;
    camera.scanline0 = bottom_up ? camera.start + pitch * (height - 1) : camera.start;
    camera.pitch = bottom_up ? -pitch : pitch;
}

static void UnplugCamera(void)
{
    free(camera.memory);
    camera.memory = NULL;
}

/* Every pixel has one of the eight colors that have no gray in them, so no format changes them */
static void GetExpectedColor(int x, int y, Uint8 *r, Uint8 *g, Uint8 *b)
{
    const int color = (x + 3 * y + 1) & 7;

    *r = (color & 4) ? 255 : 0;
    *g = (color & 2) ? 255 : 0;
    *b = (color & 1) ? 255 : 0;
}

/* The memory layouts are the ones of the Direct3D formats that define the media subtypes */
static void DrawRGBPicture(void)
{
    int x, y, i;

    for (y = 0; y < camera.height; ++y) {
        BYTE *row = camera.scanline0 + y * camera.pitch;
        for (x = 0; x < camera.width; ++x) {
            const DWORD format = camera.type.subtype.Data1;
            const int size = GetRowSize(format, 1);
            Uint32 value = 0;
            Uint8 r, g, b;

            GetExpectedColor(x, y, &r, &g, &b);
            switch (format) {
            case 20: /* D3DFMT_R8G8B8 */
            case 22: /* D3DFMT_X8R8G8B8 */
                value = ((Uint32)r << 16) | ((Uint32)g << 8) | b;
                break;
            case 21: /* D3DFMT_A8R8G8B8 */
                value = 0xFF000000 | ((Uint32)r << 16) | ((Uint32)g << 8) | b;
                break;
            case 23: /* D3DFMT_R5G6B5 */
                value = (r ? 0xF800 : 0) | (g ? 0x07E0 : 0) | (b ? 0x001F : 0);
                break;
            case 24: /* D3DFMT_X1R5G5B5 */
                value = (r ? 0x7C00 : 0) | (g ? 0x03E0 : 0) | (b ? 0x001F : 0);
                break;
            case 31: /* D3DFMT_A2B10G10R10 */
                value = 0xC0000000 | (b ? 0x3FF00000 : 0) | (g ? 0x000FFC00 : 0) | (r ? 0x000003FF : 0);
                break;
            default:
                REQUIRE(!"unknown format");
                break;
            }
            for (i = 0; i < size; ++i) {
                row[x * size + i] = (BYTE)(value >> (8 * i));
            }
        }
    }
}

/* The application gets the pictures in the given format, or in the one of the camera */
static SDL_Camera *OpenFakeCamera(SDL_PixelFormat format)
{
    SDL_CameraID *cameras;
    SDL_Camera *device;
    SDL_CameraSpec spec;
    int count = 0;

    SDL_SetHint(SDL_HINT_CAMERA_DRIVER, "mediafoundation");
    REQUIRE(SDL_Init(SDL_INIT_CAMERA));
    cameras = SDL_GetCameras(&count);
    REQUIRE(cameras != NULL && count == 1);

    SDL_zero(spec);
    spec.format = format;
    spec.width = camera.width;
    spec.height = camera.height;
    spec.framerate_numerator = 30;
    spec.framerate_denominator = 1;
    device = SDL_OpenCamera(cameras[0], (format == SDL_PIXELFORMAT_UNKNOWN) ? NULL : &spec);
    REQUIRE(device != NULL);
    SDL_free(cameras);
    return device;
}

static SDL_Surface *WaitForFrame(SDL_Camera *device, Uint64 *timestamp)
{
    const Uint64 end = SDL_GetTicks() + 10000;
    SDL_Surface *frame = NULL;

    while (!frame) {
        REQUIRE(SDL_GetTicks() < end);
        SDL_Delay(1);
        frame = SDL_AcquireCameraFrame(device, timestamp);
    }
    CHECK_INT(frame->w, camera.width);
    CHECK_INT(frame->h, camera.height);
    return frame;
}

static void CloseFakeCamera(SDL_Camera *device)
{
    SDL_CloseCamera(device);
    SDL_Quit();
    CHECK_INT(SDL_GetAtomicInt(&num_references), 0);
    CHECK_INT(SDL_GetAtomicInt(&num_locks), 0);
}

static void TakePicture(SDL_PixelFormat format, void (*check_frame)(SDL_Surface *frame))
{
    SDL_Camera *device = OpenFakeCamera(format);
    SDL_Surface *frame = WaitForFrame(device, NULL);

    check_frame(frame);
    SDL_ReleaseCameraFrame(device, frame);
    CloseFakeCamera(device);
}

static void CheckRGBFrame(SDL_Surface *frame)
{
    int x, y;

    CHECK(frame->pitch >= (int)SDL_BYTESPERPIXEL(frame->format) * frame->w);

    for (y = 0; y < camera.height; ++y) {
        for (x = 0; x < camera.width; ++x) {
            Uint8 r, g, b, expected_r, expected_g, expected_b;

            GetExpectedColor(x, y, &expected_r, &expected_g, &expected_b);
            REQUIRE(SDL_ReadSurfacePixel(frame, x, y, &r, &g, &b, NULL));
            if (r != expected_r || g != expected_g || b != expected_b) {
                printf("%s, pixel %d,%d: color is %d,%d,%d, expected %d,%d,%d\n", SDL_GetPixelFormatName(frame->format), x, y, r, g, b, expected_r, expected_g, expected_b);
                CHECK(!"wrong color");
                return;
            }
        }
    }
}

static void CheckRGBCamera(const GUID *subtype, BufferType buffer_type, LONG pitch, bool bottom_up)
{
    PlugInCamera(subtype, buffer_type, 7, 6, pitch, bottom_up);
    DrawRGBPicture();
    TakePicture(SDL_PIXELFORMAT_UNKNOWN, CheckRGBFrame); /* the frames go straight to the application */
    TakePicture(SDL_PIXELFORMAT_RGBA32, CheckRGBFrame);  /* SDL converts the frames */
    UnplugCamera();
}

/* The default stride is negative */
static void bottom_up_buffer(void)
{
    CheckRGBCamera(&SDL_MFVideoFormat_RGB32, BUFFER_1D, 0, true);
    CheckRGBCamera(&SDL_MFVideoFormat_RGB565, BUFFER_1D, 0, true);
}

/* The buffer says where the top row is and how to get to the next one */
static void bottom_up_2d_buffer(void)
{
    CheckRGBCamera(&SDL_MFVideoFormat_RGB32, BUFFER_2D, 40, true);
    CheckRGBCamera(&SDL_MFVideoFormat_RGB565, BUFFER_2D, 0, true);
    CheckRGBCamera(&SDL_MFVideoFormat_RGB32, BUFFER_2D, 40, false);
}

static void bottom_up_2d_buffer_with_size(void)
{
    CheckRGBCamera(&SDL_MFVideoFormat_RGB32, BUFFER_2D_WITH_SIZE, 40, true);
    CheckRGBCamera(&SDL_MFVideoFormat_RGB565, BUFFER_2D_WITH_SIZE, 0, true);
    CheckRGBCamera(&SDL_MFVideoFormat_RGB32, BUFFER_2D_WITH_SIZE, 40, false);
}

/* The camera has another row order than Windows assumes if it only knows the format */
static void top_down_buffer(void)
{
    CheckRGBCamera(&SDL_MFVideoFormat_RGB32, BUFFER_1D, 0, false);
    CheckRGBCamera(&SDL_MFVideoFormat_RGB565, BUFFER_1D, 0, false);
}

static void rgb_channel_order(void)
{
    static const GUID *subtypes[] = {
        &SDL_MFVideoFormat_RGB555,
        &SDL_MFVideoFormat_RGB565,
        &SDL_MFVideoFormat_RGB24,
        &SDL_MFVideoFormat_RGB32,
        &SDL_MFVideoFormat_ARGB32,
        &SDL_MFVideoFormat_A2R10G10B10
    };
    int i;

    for (i = 0; i < SDL_arraysize(subtypes); ++i) {
        CheckRGBCamera(subtypes[i], BUFFER_2D_WITH_SIZE, 0, false);
    }
}

static void CheckYUVFrame(SDL_Surface *frame)
{
    const Uint8 *pixels = (const Uint8 *)frame->pixels;
    DWORD i;

    CHECK_INT(frame->pitch, camera.pitch);

    for (i = 0; i < camera.length; ++i) {
        if (pixels[i] != (BYTE)(i + 1)) {
            printf("%s, byte %d of %d\n", SDL_GetPixelFormatName(frame->format), (int)i, (int)camera.length);
            CHECK_INT(pixels[i], (BYTE)(i + 1));
            break;
        }
    }
}

static void CheckYUVCamera(const GUID *subtype, BufferType buffer_type, LONG pitch)
{
    DWORD i;

    PlugInCamera(subtype, buffer_type, 8, 6, pitch, false);
    for (i = 0; i < camera.length; ++i) {
        camera.start[i] = (BYTE)(i + 1);
    }
    TakePicture(SDL_PIXELFORMAT_UNKNOWN, CheckYUVFrame);
    UnplugCamera();
}

/* The chroma planes follow the luma plane */
static void planar_2d_buffer(void)
{
    static const GUID *subtypes[] = {
        &SDL_MFVideoFormat_YUY2, /* not planar */
        &SDL_MFVideoFormat_NV12,
        &SDL_MFVideoFormat_NV21,
        &SDL_MFVideoFormat_YV12,
        &SDL_MFVideoFormat_IYUV
    };
    int i;

    for (i = 0; i < SDL_arraysize(subtypes); ++i) {
        CheckYUVCamera(subtypes[i], BUFFER_2D, 0);
        CheckYUVCamera(subtypes[i], BUFFER_2D, 32);
        CheckYUVCamera(subtypes[i], BUFFER_2D_WITH_SIZE, 32);
        CheckYUVCamera(subtypes[i], BUFFER_1D, 0);
    }
}

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static SDL_AtomicInt num_allocations;

static void *SDLCALL CountingMalloc(size_t size)
{
    void *memory = original_malloc(size);
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void *SDLCALL CountingCalloc(size_t count, size_t size)
{
    void *memory = original_calloc(count, size);
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void *SDLCALL CountingRealloc(void *old_memory, size_t size)
{
    void *memory = original_realloc(old_memory, size);
    if (memory && !old_memory) {
        SDL_AddAtomicInt(&num_allocations, 1);
    }
    return memory;
}

static void SDLCALL CountingFree(void *memory)
{
    if (memory) {
        SDL_AddAtomicInt(&num_allocations, -1);
    }
    original_free(memory);
}

/* Returns how many allocations are left after SDL has looked for cameras and quit */
static int DetectCameras(int expected_count)
{
    const int before = SDL_GetAtomicInt(&num_allocations);
    SDL_CameraID *cameras;
    int count = -1;

    SDL_SetHint(SDL_HINT_CAMERA_DRIVER, "mediafoundation");
    REQUIRE(SDL_Init(SDL_INIT_CAMERA));
    cameras = SDL_GetCameras(&count);
    CHECK(cameras != NULL);
    CHECK_INT(count, expected_count);
    SDL_free(cameras);
    SDL_Quit();
    CHECK_INT(SDL_GetAtomicInt(&num_references), 0);
    return SDL_GetAtomicInt(&num_allocations) - before;
}

/* SDL doesn't report such cameras, and doesn't keep anything that belongs to them */
static void unusable_camera(void)
{
    GUID infrared = SDL_MFVideoFormat_RGB24;

    infrared.Data1 = 50; /* D3DFMT_L8 */

    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));

    PlugInCamera(&SDL_MFVideoFormat_RGB24, BUFFER_1D, 8, 6, 0, false);
    DetectCameras(1); /* things that SDL keeps until the program ends don't count */
    CHECK_INT(DetectCameras(1), 0);
    camera.broken = true;
    CHECK_INT(DetectCameras(0), 0);
    UnplugCamera();

    PlugInCamera(&infrared, BUFFER_1D, 8, 6, 0, false);
    CHECK_INT(DetectCameras(0), 0);
    UnplugCamera();

    SDL_SetMemoryFunctions(original_malloc, original_calloc, original_realloc, original_free);
}

static bool Always(int sample)
{
    return true;
}

static bool Never(int sample)
{
    return false;
}

static bool NotAtFirst(int sample)
{
    return sample >= 10;
}

static bool Sometimes(int sample)
{
    return (sample % 3) != 1;
}

/* The application gets these pictures, too, and all times are the ones of SDL_GetTicksNS() */
static void samples_without_time(void)
{
    static const struct
    {
        const char *name;
        bool (*has_time)(int sample);
    } cameras[] = {
        { "always", Always },
        { "never", Never },
        { "not at first", NotAtFirst },
        { "sometimes", Sometimes }
    };
    int i, j;

    for (i = 0; i < SDL_arraysize(cameras); ++i) {
        const int failures_before = regression_failures;
        Uint64 first_timestamp = 0;
        Uint64 previous_timestamp = 0;
        SDL_Camera *device;
        Uint64 start;

        PlugInCamera(&SDL_MFVideoFormat_RGB32, BUFFER_1D, 7, 6, 0, false);
        DrawRGBPicture();
        num_samples = 0;
        has_time = cameras[i].has_time;
        device = OpenFakeCamera(SDL_PIXELFORMAT_UNKNOWN);
        start = SDL_GetTicksNS();
        SDL_SetHint(SDL_HINT_CAMERA_DRIVER, NULL);

        for (j = 0; j < 30 && regression_failures == failures_before; ++j) {
            Uint64 timestamp = 0;
            SDL_Surface *frame = WaitForFrame(device, &timestamp);

            CheckRGBFrame(frame);
            SDL_ReleaseCameraFrame(device, frame);

            /* The first sample can be late, but not that much. */
            CHECK(timestamp + SDL_SECONDS_TO_NS(5) >= start);
            CHECK(timestamp <= SDL_GetTicksNS() + SDL_SECONDS_TO_NS(5));
            if (cameras[i].has_time != Sometimes && cameras[i].has_time != NotAtFirst) {
                CHECK(timestamp > previous_timestamp);
            }
            if (j == 0) {
                first_timestamp = timestamp;
            } else if (cameras[i].has_time == Always) {
                /* The time between these pictures is the one that the camera measured. */
                CHECK_INT((timestamp - first_timestamp) % CAMERA_CLOCK_STEP, 0);
            }
            previous_timestamp = timestamp;
        }
        CloseFakeCamera(device);
        UnplugCamera();
        if (regression_failures != failures_before) {
            printf("failed if the samples %s have a time, the last one was %f seconds after the start\n", cameras[i].name, (double)(Sint64)(previous_timestamp - start) / SDL_NS_PER_SECOND);
        }
    }
    has_time = NULL;
}

static const RegressionCase cases[] = {
    { "bottom_up_buffer", bottom_up_buffer },
    { "bottom_up_2d_buffer", bottom_up_2d_buffer },
    { "bottom_up_2d_buffer_with_size", bottom_up_2d_buffer_with_size },
    { "top_down_buffer", top_down_buffer },
    { "rgb_channel_order", rgb_channel_order },
    { "planar_2d_buffer", planar_2d_buffer },
    { "unusable_camera", unusable_camera },
    { "samples_without_time", samples_without_time },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
