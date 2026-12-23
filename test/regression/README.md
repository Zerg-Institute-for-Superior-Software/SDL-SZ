# White-box regression tests

Most regression tests belong in `test/testautomation_*.c`, which uses the public
API. This directory is for the bugs that can't be reached that way: driver code
that needs a fake backend, static functions, and sources for platforms that can't
be built on the host.

    ctest --test-dir build -R '^regression/'
    ctest --test-dir build -R '^regression/<area>/<case>$'

Every subdirectory is one area and is picked up automatically. A test is a small
program that links to the static SDL library:

```c
#include "SDL_internal.h"
#include "video/x11/edid.h"

#include "regression.h"

static void truncated_cta_block(void)
{
    ...
    CHECK_INT(count, 1);
}

static const RegressionCase cases[] = {
    { "truncated_cta_block", truncated_cta_block },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
```

```cmake
add_sdl_regression_test(edid
    SOURCES regress_edid.c
    CASES
        truncated_cta_block
)
```

Guidelines:

- Every case runs in its own process with a timeout, so a case may crash or hang
  when the bug it covers comes back.
- Test the real code. Call it through the library, or `#include` the source file
  to reach static functions. Don't copy the code into the test.
- Put fake system headers and libraries next to the test and keep them as small as
  possible. A fake must behave like the documented API that it replaces.
- Sources for other platforms can be compiled on the host against fake headers. That
  proves the logic, not that the platform build works.
- Use `SKIP()` when the machine lacks something that the test needs.
