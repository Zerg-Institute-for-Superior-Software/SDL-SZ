/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The file dialogs of Haiku, with the fake file panel of fakebe.h. */

#include "SDL_internal.h"

#include "../../../src/core/haiku/SDL_BeApp.h"

#include "fakebe.h"

#include "../regression.h"

BApplication *be_app;
BFilePanel *BFilePanel::current;
FakeScreen fake_screen;
const char *SDL_signature = "application/x-SDL-executable";

static int num_app_users;

bool SDL_InitBeApp(void)
{
    ++num_app_users;
    return true;
}

void SDL_QuitBeApp(void)
{
    --num_app_users;
}

static void SDLCALL store_choice(void *userdata, const char * const *files, int filter)
{
    std::string *choice = (std::string *)userdata;

    REQUIRE(files != NULL);
    for (; *files; ++files) {
        *choice += *files;
        *choice += '\n';
    }
}

static void test_all_files_filter(void)
{
    static const SDL_DialogFileFilter images = { "Images", "png;jpeg" };
    static const SDL_DialogFileFilter all_files = { "All files", "*" };
    static const SDL_DialogFileFilter images_or_all[] = { { "Images", "png;jpeg" }, { "All files", "*" } };
    static const struct
    {
        const char *name;
        const SDL_DialogFileFilter *filters;
        int num_filters;
        bool shows_all;
    } tests[] = {
        { "no filter", NULL, 0, true },
        { "images", &images, 1, false },
        { "all files", &all_files, 1, true },
        { "images or all files", images_or_all, 2, true },
    };
    int i;

    for (i = 0; i < (int)SDL_arraysize(tests); ++i) {
        std::string choice;

        printf("%s\n", tests[i].name);
        SDL_ShowOpenFileDialog(store_choice, &choice, NULL, tests[i].filters, tests[i].num_filters, NULL, false);
        REQUIRE(BFilePanel::current != NULL);
        CHECK(BFilePanel::current->IsShown());

        CHECK(BFilePanel::current->Shows("/boot/home/picture.png", false));
        CHECK(BFilePanel::current->Shows("/boot/home/picture.jpeg", false));
        CHECK(BFilePanel::current->Shows("/boot/home/directory", true));
        CHECK_INT(BFilePanel::current->Shows("/boot/home/notes.txt", false), tests[i].shows_all);
        CHECK_INT(BFilePanel::current->Shows("/boot/home/README", false), tests[i].shows_all);
        CHECK_INT(BFilePanel::current->Shows("/boot/home/png", false), tests[i].shows_all);

        BFilePanel::current->Choose("/boot/home/picture.png");
        CHECK(choice == "/boot/home/picture.png\n");
        CHECK(BFilePanel::current == NULL);
        CHECK_INT(num_app_users, 0);
    }
}

static const RegressionCase cases[] = {
    { "all_files_filter", test_all_files_filter },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
