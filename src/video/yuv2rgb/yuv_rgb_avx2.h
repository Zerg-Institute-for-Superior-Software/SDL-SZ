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

#ifdef SDL_AVX2_INTRINSICS

#include "yuv_rgb_common.h"

void yuv420_rgba_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv420_bgra_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv420_argb_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv420_abgr_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuvnv12_rgba_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuvnv12_bgra_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuvnv12_argb_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuvnv12_abgr_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv422_rgba_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv422_bgra_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv422_argb_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv422_abgr_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv444_rgba_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv444_bgra_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv444_argb_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

void yuv444_abgr_avx2(
    uint32_t width, uint32_t height,
    const uint8_t *y, const uint8_t *u, const uint8_t *v, uint32_t y_stride, uint32_t uv_stride,
    uint8_t *rgb, uint32_t rgb_stride,
    YCbCrType yuv_type);

#endif
