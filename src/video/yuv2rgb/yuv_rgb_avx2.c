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

#include "SDL_internal.h"

#ifdef SDL_HAVE_YUV
#include "yuv_rgb_internal.h"

#ifdef SDL_AVX2_INTRINSICS

#define AVX2_FUNCTION_NAME yuv420_rgba_avx2
#define STD_FUNCTION_NAME  yuv420_rgba_std
#define YUV_FORMAT         YUV_FORMAT_420
#define RGB_FORMAT         RGB_FORMAT_RGBA
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv420_bgra_avx2
#define STD_FUNCTION_NAME  yuv420_bgra_std
#define YUV_FORMAT         YUV_FORMAT_420
#define RGB_FORMAT         RGB_FORMAT_BGRA
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv420_argb_avx2
#define STD_FUNCTION_NAME  yuv420_argb_std
#define YUV_FORMAT         YUV_FORMAT_420
#define RGB_FORMAT         RGB_FORMAT_ARGB
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv420_abgr_avx2
#define STD_FUNCTION_NAME  yuv420_abgr_std
#define YUV_FORMAT         YUV_FORMAT_420
#define RGB_FORMAT         RGB_FORMAT_ABGR
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuvnv12_rgba_avx2
#define STD_FUNCTION_NAME  yuvnv12_rgba_std
#define YUV_FORMAT         YUV_FORMAT_NV12
#define RGB_FORMAT         RGB_FORMAT_RGBA
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuvnv12_bgra_avx2
#define STD_FUNCTION_NAME  yuvnv12_bgra_std
#define YUV_FORMAT         YUV_FORMAT_NV12
#define RGB_FORMAT         RGB_FORMAT_BGRA
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuvnv12_argb_avx2
#define STD_FUNCTION_NAME  yuvnv12_argb_std
#define YUV_FORMAT         YUV_FORMAT_NV12
#define RGB_FORMAT         RGB_FORMAT_ARGB
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuvnv12_abgr_avx2
#define STD_FUNCTION_NAME  yuvnv12_abgr_std
#define YUV_FORMAT         YUV_FORMAT_NV12
#define RGB_FORMAT         RGB_FORMAT_ABGR
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv422_rgba_avx2
#define STD_FUNCTION_NAME  yuv422_rgba_std
#define YUV_FORMAT         YUV_FORMAT_422
#define RGB_FORMAT         RGB_FORMAT_RGBA
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv422_bgra_avx2
#define STD_FUNCTION_NAME  yuv422_bgra_std
#define YUV_FORMAT         YUV_FORMAT_422
#define RGB_FORMAT         RGB_FORMAT_BGRA
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv422_argb_avx2
#define STD_FUNCTION_NAME  yuv422_argb_std
#define YUV_FORMAT         YUV_FORMAT_422
#define RGB_FORMAT         RGB_FORMAT_ARGB
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv422_abgr_avx2
#define STD_FUNCTION_NAME  yuv422_abgr_std
#define YUV_FORMAT         YUV_FORMAT_422
#define RGB_FORMAT         RGB_FORMAT_ABGR
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv444_rgba_avx2
#define STD_FUNCTION_NAME  yuv444_rgba_std
#define YUV_FORMAT         YUV_FORMAT_444
#define RGB_FORMAT         RGB_FORMAT_RGBA
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv444_bgra_avx2
#define STD_FUNCTION_NAME  yuv444_bgra_std
#define YUV_FORMAT         YUV_FORMAT_444
#define RGB_FORMAT         RGB_FORMAT_BGRA
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv444_argb_avx2
#define STD_FUNCTION_NAME  yuv444_argb_std
#define YUV_FORMAT         YUV_FORMAT_444
#define RGB_FORMAT         RGB_FORMAT_ARGB
#include "yuv_rgb_avx2_func.h"

#define AVX2_FUNCTION_NAME yuv444_abgr_avx2
#define STD_FUNCTION_NAME  yuv444_abgr_std
#define YUV_FORMAT         YUV_FORMAT_444
#define RGB_FORMAT         RGB_FORMAT_ABGR
#include "yuv_rgb_avx2_func.h"

#endif // SDL_AVX2_INTRINSICS

#endif // SDL_HAVE_YUV
