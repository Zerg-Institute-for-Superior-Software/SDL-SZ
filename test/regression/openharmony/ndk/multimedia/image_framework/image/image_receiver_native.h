/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

#ifndef fake_image_receiver_native_h_
#define fake_image_receiver_native_h_

#include "image_native.h"

typedef struct OH_ImageReceiverNative OH_ImageReceiverNative;
typedef struct OH_ImageReceiverOptions OH_ImageReceiverOptions;

typedef void (*OH_ImageReceiver_OnCallback)(OH_ImageReceiverNative *receiver);

Image_ErrorCode OH_ImageReceiverOptions_Create(OH_ImageReceiverOptions **options);
Image_ErrorCode OH_ImageReceiverOptions_SetSize(OH_ImageReceiverOptions *options, Image_Size size);
Image_ErrorCode OH_ImageReceiverOptions_SetCapacity(OH_ImageReceiverOptions *options, int32_t capacity);
Image_ErrorCode OH_ImageReceiverOptions_Release(OH_ImageReceiverOptions *options);

Image_ErrorCode OH_ImageReceiverNative_Create(OH_ImageReceiverOptions *options, OH_ImageReceiverNative **receiver);
Image_ErrorCode OH_ImageReceiverNative_GetReceivingSurfaceId(OH_ImageReceiverNative *receiver, uint64_t *surfaceID);
Image_ErrorCode OH_ImageReceiverNative_ReadNextImage(OH_ImageReceiverNative *receiver, OH_ImageNative **image);
Image_ErrorCode OH_ImageReceiverNative_On(OH_ImageReceiverNative *receiver, OH_ImageReceiver_OnCallback callback);
Image_ErrorCode OH_ImageReceiverNative_Release(OH_ImageReceiverNative *receiver);

#endif /* fake_image_receiver_native_h_ */
