# Contributing to SDL-SZ

We appreciate your interest in contributing to **SDL-SZ (Super Zerged Edition)**, an independent fork of SDL3. For engineering pillars, build/test commands, sanitizer verification, and upstream A/B benchmarking policy, see [AGENTS.md](../AGENTS.md) and [SECURITY.md](../SECURITY.md).

**Table Of Contents**

-   [Filing a GitHub issue](#filing-a-github-issue)
    -   [Reporting a bug](#reporting-a-bug)
    -   [Suggesting enhancements](#suggesting-enhancements)
-   [Contributing code](#contributing-code)
    -   [Forking the project](#forking-the-project)
    -   [Following the style guide](#following-the-style-guide)
    -   [Running the tests](#running-the-tests)
    -   [Opening a pull request](#opening-a-pull-request)
    -   [Continuous integration](#continuous-integration)
-   [Contributing to the documentation](#contributing-to-the-documentation)
    -   [Editing a function documentation](#editing-a-function-documentation)

## Filing a GitHub issue

> **Note:** SDL-SZ is an independent fork of SDL3. Please report SDL-SZ issues and feature requests on the SDL-SZ tracker below — do not file SDL-SZ-specific issues against upstream `libsdl-org/SDL`.

### Reporting a bug

If you think you have found a bug and would like to report it, here are the steps you should take:

-   Before opening a new issue, ensure your bug has not already been reported on the [GitHub Issues page](https://github.com/Zerg-Institute-for-Superior-Software/SDL-SZ/issues).
-   On the issue tracker, click on [New Issue](https://github.com/Zerg-Institute-for-Superior-Software/SDL-SZ/issues/new).
-   Include details about your environment, such as your Operating System, compiler, and SDL-SZ revision.
-   If possible, provide a small example or regression test case that reproduces your bug (and sanitizer/backtrace output when applicable).

### Suggesting enhancements

If you want to suggest changes for the project, here are the steps you should take:

-   Check if the suggestion has already been made on:
    -   the [issue tracker](https://github.com/Zerg-Institute-for-Superior-Software/SDL-SZ/issues);
    -   the [SDL-SZ Roadmap](SDL-SZ-ROADMAP.md);
    -   or if a [pull request](https://github.com/Zerg-Institute-for-Superior-Software/SDL-SZ/pulls) already exists.
-   On the issue tracker, click on [New Issue](https://github.com/Zerg-Institute-for-Superior-Software/SDL-SZ/issues/new).
-   Describe what change you would like to happen.

## Contributing code

This section will cover how the process of forking the project, making a change and opening a pull request.

### Forking the project

The first step consists in making a fork of the project, this is only necessary for the first contribution.

Head over to https://github.com/Zerg-Institute-for-Superior-Software/SDL-SZ and click on the `Fork` button in the top right corner of your screen, you may leave the fields unchanged and click `Create Fork`.

You will be redirected to your fork of the repository, click the green `Code` button and copy the git clone link.

If you had already forked the repository, you may update it from the web page using the `Fetch upstream` button.

### Following the style guide

Code formatting is done using a custom `.clang-format` file, you can learn more about how to run it [here](https://clang.llvm.org/docs/ClangFormat.html).

Some legacy code may not be formatted, so please avoid formatting the whole file at once and only format around your changes.

For your commit message to be properly displayed on GitHub, it should contain:

-   A short description of the commit of 50 characters or less on the first line.
-   If necessary, add a blank line followed by a long description, each line should be 72 characters or less.

For example:

```
Fix crash in SDL_FooBar.

This addresses the issue #123456 by making sure Foo was successful
before calling Bar.
```

### Running the tests

Tests allow you to verify if your changes did not break any behaviour, here are the steps to follow:

-   Before pushing, run the `testautomation` and `regression/` suites on your machine (`cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DSDL_STATIC=ON -DSDL_TESTS=ON -DSDL_TEST_LIBRARY=ON && cmake --build build --parallel && ctest --test-dir build --output-on-failure -j 8`).
-   After pushing to your fork, Continuous Integration (GitHub Actions) will ensure compilation and tests still pass on other systems.

### Opening a pull request

-   Head over to your fork's GitHub page.
-   Click on the `Contribute` button and `Open Pull Request`.
-   Fill out the pull request template.
-   If any changes are requested, you can add new commits to your fork and they will be automatically added to the pull request.

### Continuous integration

For each push and/or pull request, GitHub Actions will try to build SDL-SZ and the test suite on supported platforms (`SDL-SZ Gates` and `Build (All)`).

Its behaviour can be influenced slightly by including SDL-specific tags in your commit message:
- `[sdl-ci-filter GLOB]` limits the platforms for which to run ci.
- `[sdl-ci-artifacts]` forces SDL artifacts, which can then be downloaded from the summary page.
- `[sdl-ci-trackmem-symbol-names]` makes sure the final report generated by `--trackmem` contains symbol names.
- `[sdl-ci-ctest-args]` allows overriding the ctest arguments. Adding `--repeat-until-fail N` and `-R NAME` is useful.

## Contributing to the documentation

### Editing a function documentation

API function documentation lives directly in the public headers' doxygen comments under `include/SDL3/`. Modifications to syntax, function parameters, return values, version tags, or related functions should be made in the header directly.
