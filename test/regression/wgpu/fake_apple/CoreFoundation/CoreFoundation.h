#ifndef SDL_TEST_FAKE_COREFOUNDATION_H_
#define SDL_TEST_FAKE_COREFOUNDATION_H_

#ifdef __cplusplus
extern "C" {
#endif

extern void SDL_TestFake_CFRelease(const void *cf);

#ifdef __cplusplus
}
#endif

#define CFRelease SDL_TestFake_CFRelease

#endif
