/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/

#ifndef SDL_dstorage_c_h_
#define SDL_dstorage_c_h_

/*
 * Minimal self-contained C nano-COM ABI definitions for dynamically loading
 * Microsoft DirectStorage (dstorage.dll) at runtime without requiring the
 * DirectStorage NuGet SDK at compile time.
 */

#if defined(_WIN32) && !(defined(SDL_PLATFORM_XBOXONE) || defined(SDL_PLATFORM_XBOXSERIES))

#define SDL_DSTORAGE_DLL "dstorage.dll"

#define SDL_DSTORAGE_MIN_QUEUE_CAPACITY 128u
#define SDL_DSTORAGE_MAX_QUEUE_CAPACITY 2048u

#define SDL_DSTORAGE_PRIORITY_NORMAL 0

#define SDL_DSTORAGE_REQUEST_SOURCE_FILE   0u
#define SDL_DSTORAGE_REQUEST_SOURCE_MEMORY 1u

#define SDL_DSTORAGE_REQUEST_DESTINATION_MEMORY                0u
#define SDL_DSTORAGE_REQUEST_DESTINATION_BUFFER                1u
#define SDL_DSTORAGE_REQUEST_DESTINATION_TEXTURE_REGION        2u
#define SDL_DSTORAGE_REQUEST_DESTINATION_MULTIPLE_SUBRESOURCES 3u
#define SDL_DSTORAGE_REQUEST_DESTINATION_TILES                 4u

#define SDL_DSTORAGE_COMPRESSION_FORMAT_NONE     0u
#define SDL_DSTORAGE_COMPRESSION_FORMAT_GDEFLATE 1u

/* Official DirectStorage nano-COM IIDs */
static const IID SDL_IID_IDStorageFactory = {
    0x6924ea0c, 0xc3cd, 0x4826, { 0xb1, 0x0a, 0xf6, 0x4f, 0x4e, 0xd9, 0x27, 0xc1 }
};
static const IID SDL_IID_IDStorageFile = {
    0x5de95e7b, 0x955a, 0x4868, { 0xa7, 0x3c, 0x24, 0x3b, 0x29, 0xf4, 0xb8, 0xda }
};
static const IID SDL_IID_IDStorageQueue = {
    0xcfdbd83f, 0x9e06, 0x4fda, { 0x8e, 0xa5, 0x69, 0x04, 0x21, 0x37, 0xf4, 0x9b }
};

typedef struct SDL_IDStorageFactory SDL_IDStorageFactory;
typedef struct SDL_IDStorageFile SDL_IDStorageFile;
typedef struct SDL_IDStorageQueue SDL_IDStorageQueue;

typedef struct SDL_DSTORAGE_QUEUE_DESC
{
    UINT64 SourceType;
    UINT16 Capacity;
    INT8 Priority;
    const CHAR *Name;
    ID3D12Device *Device;
} SDL_DSTORAGE_QUEUE_DESC;

typedef struct SDL_DSTORAGE_REQUEST_OPTIONS
{
    UINT8 CompressionFormat;
    UINT8 Reserved1[7];
    UINT64 SourceAndDestFlags; /* bit 0: SourceType; bits 1..7: DestinationType; bits 8..63: 0 */
} SDL_DSTORAGE_REQUEST_OPTIONS;

typedef struct SDL_DSTORAGE_SOURCE_FILE
{
    SDL_IDStorageFile *Source;
    UINT64 Offset;
    UINT32 Size;
} SDL_DSTORAGE_SOURCE_FILE;

typedef struct SDL_DSTORAGE_SOURCE_MEMORY
{
    const void *Source;
    UINT32 Size;
} SDL_DSTORAGE_SOURCE_MEMORY;

typedef union SDL_DSTORAGE_SOURCE
{
    SDL_DSTORAGE_SOURCE_MEMORY Memory;
    SDL_DSTORAGE_SOURCE_FILE File;
} SDL_DSTORAGE_SOURCE;

typedef struct SDL_DSTORAGE_DESTINATION_MEMORY
{
    void *Buffer;
    UINT32 Size;
} SDL_DSTORAGE_DESTINATION_MEMORY;

typedef struct SDL_DSTORAGE_DESTINATION_BUFFER
{
    ID3D12Resource *Resource;
    UINT64 Offset;
    UINT32 Size;
} SDL_DSTORAGE_DESTINATION_BUFFER;

typedef struct SDL_DSTORAGE_DESTINATION_TEXTURE_REGION
{
    ID3D12Resource *Resource;
    UINT SubresourceIndex;
    D3D12_BOX Region;
} SDL_DSTORAGE_DESTINATION_TEXTURE_REGION;

typedef struct SDL_DSTORAGE_DESTINATION_MULTIPLE_SUBRESOURCES
{
    ID3D12Resource *Resource;
    UINT FirstSubresource;
} SDL_DSTORAGE_DESTINATION_MULTIPLE_SUBRESOURCES;

typedef struct SDL_DSTORAGE_DESTINATION_TILES
{
    ID3D12Resource *Resource;
    D3D12_TILED_RESOURCE_COORDINATE TiledRegionStartCoordinate;
    D3D12_TILE_REGION_SIZE TileRegionSize;
} SDL_DSTORAGE_DESTINATION_TILES;

typedef union SDL_DSTORAGE_DESTINATION
{
    SDL_DSTORAGE_DESTINATION_MEMORY Memory;
    SDL_DSTORAGE_DESTINATION_BUFFER Buffer;
    SDL_DSTORAGE_DESTINATION_TEXTURE_REGION Texture;
    SDL_DSTORAGE_DESTINATION_MULTIPLE_SUBRESOURCES MultipleSubresources;
    SDL_DSTORAGE_DESTINATION_TILES Tiles;
} SDL_DSTORAGE_DESTINATION;

typedef struct SDL_DSTORAGE_REQUEST
{
    SDL_DSTORAGE_REQUEST_OPTIONS Options;
    SDL_DSTORAGE_SOURCE Source;
    SDL_DSTORAGE_DESTINATION Destination;
    UINT32 UncompressedSize;
    UINT64 CancellationTag;
    const CHAR *Name;
} SDL_DSTORAGE_REQUEST;

typedef struct SDL_DSTORAGE_ERROR_FIRST_FAILURE
{
    HRESULT HResult;
    UINT32 CommandType;
    union
    {
        SDL_DSTORAGE_REQUEST Request;
        struct
        {
            void *StatusArray;
            UINT32 Index;
        } Status;
        struct
        {
            ID3D12Fence *Fence;
            UINT64 Value;
        } Signal;
    } Params;
} SDL_DSTORAGE_ERROR_FIRST_FAILURE;

typedef struct SDL_DSTORAGE_ERROR_RECORD
{
    UINT32 FailureCount;
    SDL_DSTORAGE_ERROR_FIRST_FAILURE FirstFailure;
} SDL_DSTORAGE_ERROR_RECORD;

typedef struct SDL_DSTORAGE_QUEUE_INFO
{
    SDL_DSTORAGE_QUEUE_DESC Desc;
    UINT16 EmptySlotCount;
    UINT16 RequestCountUntilAutoSubmit;
} SDL_DSTORAGE_QUEUE_INFO;

typedef struct SDL_IDStorageFileVtbl
{
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(SDL_IDStorageFile *This, REFIID riid, void **ppvObject);
    ULONG (STDMETHODCALLTYPE *AddRef)(SDL_IDStorageFile *This);
    ULONG (STDMETHODCALLTYPE *Release)(SDL_IDStorageFile *This);
    void (STDMETHODCALLTYPE *Close)(SDL_IDStorageFile *This);
    HRESULT (STDMETHODCALLTYPE *GetFileInformation)(SDL_IDStorageFile *This, BY_HANDLE_FILE_INFORMATION *info);
} SDL_IDStorageFileVtbl;

struct SDL_IDStorageFile
{
    const SDL_IDStorageFileVtbl *lpVtbl;
};

typedef struct SDL_IDStorageQueueVtbl
{
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(SDL_IDStorageQueue *This, REFIID riid, void **ppvObject);
    ULONG (STDMETHODCALLTYPE *AddRef)(SDL_IDStorageQueue *This);
    ULONG (STDMETHODCALLTYPE *Release)(SDL_IDStorageQueue *This);
    void (STDMETHODCALLTYPE *EnqueueRequest)(SDL_IDStorageQueue *This, const SDL_DSTORAGE_REQUEST *request);
    void (STDMETHODCALLTYPE *EnqueueStatus)(SDL_IDStorageQueue *This, void *statusArray, UINT32 index);
    void (STDMETHODCALLTYPE *EnqueueSignal)(SDL_IDStorageQueue *This, ID3D12Fence *fence, UINT64 value);
    void (STDMETHODCALLTYPE *Submit)(SDL_IDStorageQueue *This);
    void (STDMETHODCALLTYPE *CancelRequestsWithTag)(SDL_IDStorageQueue *This, UINT64 mask, UINT64 value);
    void (STDMETHODCALLTYPE *Close)(SDL_IDStorageQueue *This);
    HANDLE (STDMETHODCALLTYPE *GetErrorEvent)(SDL_IDStorageQueue *This);
    void (STDMETHODCALLTYPE *RetrieveErrorRecord)(SDL_IDStorageQueue *This, SDL_DSTORAGE_ERROR_RECORD *record);
    void (STDMETHODCALLTYPE *Query)(SDL_IDStorageQueue *This, SDL_DSTORAGE_QUEUE_INFO *info);
} SDL_IDStorageQueueVtbl;

struct SDL_IDStorageQueue
{
    const SDL_IDStorageQueueVtbl *lpVtbl;
};

typedef struct SDL_IDStorageFactoryVtbl
{
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(SDL_IDStorageFactory *This, REFIID riid, void **ppvObject);
    ULONG (STDMETHODCALLTYPE *AddRef)(SDL_IDStorageFactory *This);
    ULONG (STDMETHODCALLTYPE *Release)(SDL_IDStorageFactory *This);
    HRESULT (STDMETHODCALLTYPE *CreateQueue)(SDL_IDStorageFactory *This, const SDL_DSTORAGE_QUEUE_DESC *desc, REFIID riid, void **ppv);
    HRESULT (STDMETHODCALLTYPE *OpenFile)(SDL_IDStorageFactory *This, const WCHAR *path, REFIID riid, void **ppv);
    HRESULT (STDMETHODCALLTYPE *CreateStatusArray)(SDL_IDStorageFactory *This, UINT32 capacity, PCSTR name, REFIID riid, void **ppv);
    void (STDMETHODCALLTYPE *SetDebugFlags)(SDL_IDStorageFactory *This, UINT32 flags);
    HRESULT (STDMETHODCALLTYPE *SetStagingBufferSize)(SDL_IDStorageFactory *This, UINT32 size);
} SDL_IDStorageFactoryVtbl;

struct SDL_IDStorageFactory
{
    const SDL_IDStorageFactoryVtbl *lpVtbl;
};

typedef HRESULT (WINAPI *PFN_DStorageGetFactory)(REFIID riid, void **ppv);

static inline UINT64 SDL_DStorageMakeFlags(UINT64 sourceType, UINT64 destType)
{
    return (sourceType & 1ULL) | ((destType & 0x7FULL) << 1);
}

#endif /* _WIN32 && !Xbox */

#endif /* SDL_dstorage_c_h_ */
