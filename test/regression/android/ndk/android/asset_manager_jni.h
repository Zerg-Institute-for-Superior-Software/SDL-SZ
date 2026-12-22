/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The parts of the NDK's asset manager API that SDL uses. The tests define the functions. */
#ifndef fake_asset_manager_jni_h_
#define fake_asset_manager_jni_h_

#include <jni.h>
#include <stddef.h>
#include <stdint.h>

enum
{
    AASSET_MODE_RANDOM = 1
};

typedef struct AAssetManager AAssetManager;
typedef struct AAsset AAsset;

AAssetManager *AAssetManager_fromJava(JNIEnv *env, jobject assetManager);
AAsset *AAssetManager_open(AAssetManager *mgr, const char *filename, int mode);
void AAsset_close(AAsset *asset);
int64_t AAsset_getLength64(AAsset *asset);
int64_t AAsset_seek64(AAsset *asset, int64_t offset, int whence);
int AAsset_read(AAsset *asset, void *buf, size_t count);

#endif /* fake_asset_manager_jni_h_ */
