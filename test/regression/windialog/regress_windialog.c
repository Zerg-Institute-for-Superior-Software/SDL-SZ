/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The dialog object is a fake that remembers its settings and acts as if the user cancelled or chose some files, so no
 * dialog is shown.
 * The functions for the dialogs of older Windows versions are fakes, too. SDL uses them if it can't create the object.
 */
#include "SDL_internal.h"

#include "core/windows/SDL_windows.h"
#include <objbase.h>

static HRESULT WINAPI FakeCoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID iid, void **object);
#define CoCreateInstance FakeCoCreateInstance
#include <shlobj.h>
static LPITEMIDLIST WINAPI FakeSHBrowseForFolderW(BROWSEINFOW *info);
#undef SHBrowseForFolderW
#define SHBrowseForFolderW FakeSHBrowseForFolderW
static FARPROC WINAPI FakeGetProcAddress(HMODULE module, LPCSTR name);
#define GetProcAddress FakeGetProcAddress
static void WINAPI FakeCoTaskMemFree(LPVOID mem);
#define CoTaskMemFree FakeCoTaskMemFree
#include "../../../src/dialog/windows/SDL_windowsdialog.c"
#undef CoCreateInstance
#undef GetProcAddress
#undef CoTaskMemFree

#include "regression.h"

static bool use_old_dialogs;

static WCHAR dialog_folder[1024];
static WCHAR dialog_file[1024];
static IShellItemArray *chosen_items; /* NULL if the user cancels the dialog */

static IFileOpenDialogVtbl fake_open_vtbl;
static IFileOpenDialog fake_open_dialog = { &fake_open_vtbl };

static HRESULT STDMETHODCALLTYPE Fake_QueryInterface(IFileDialog2 *This, REFIID iid, void **object)
{
    if (WIN_IsEqualIID(iid, &SDL_IID_IFileOpenDialog)) {
        *object = &fake_open_dialog;
    } else {
        *object = This;
    }
    return S_OK;
}

static ULONG STDMETHODCALLTYPE Fake_Release(IFileDialog2 *This)
{
    (void)This;
    return 1;
}

static HRESULT STDMETHODCALLTYPE Fake_Show(IFileDialog2 *This, HWND owner)
{
    (void)This;
    (void)owner;
    return chosen_items ? S_OK : HRESULT_FROM_WIN32(ERROR_CANCELLED);
}

static HRESULT STDMETHODCALLTYPE Fake_GetFileTypeIndex(IFileDialog2 *This, UINT *index)
{
    (void)This;
    *index = 1;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Fake_GetResult(IFileDialog2 *This, IShellItem **item)
{
    (void)This;
    return chosen_items->lpVtbl->GetItemAt(chosen_items, 0, item);
}

static ULONG STDMETHODCALLTYPE FakeOpen_Release(IFileOpenDialog *This)
{
    (void)This;
    return 1;
}

static HRESULT STDMETHODCALLTYPE FakeOpen_GetResults(IFileOpenDialog *This, IShellItemArray **items)
{
    (void)This;
    chosen_items->lpVtbl->AddRef(chosen_items);
    *items = chosen_items;
    return S_OK;
}

static DWORD dialog_flags;
static FILEOPENDIALOGOPTIONS initial_options;
static WCHAR dialog_extension[32];

static HRESULT STDMETHODCALLTYPE Fake_SetDefaultExtension(IFileDialog2 *This, LPCWSTR extension)
{
    (void)This;
    SDL_wcslcpy(dialog_extension, extension, SDL_arraysize(dialog_extension));
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Fake_SetOptions(IFileDialog2 *This, FILEOPENDIALOGOPTIONS options)
{
    (void)This;
    dialog_flags = options;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Fake_GetOptions(IFileDialog2 *This, FILEOPENDIALOGOPTIONS *options)
{
    (void)This;
    *options = initial_options;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Fake_SetFolder(IFileDialog2 *This, IShellItem *item)
{
    LPWSTR path = NULL;

    (void)This;
    REQUIRE(SUCCEEDED(item->lpVtbl->GetDisplayName(item, SIGDN_FILESYSPATH, &path)));
    SDL_wcslcpy(dialog_folder, path, SDL_arraysize(dialog_folder));
    CoTaskMemFree(path);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE Fake_SetFileName(IFileDialog2 *This, LPCWSTR name)
{
    (void)This;
    SDL_wcslcpy(dialog_file, name, SDL_arraysize(dialog_file));
    return S_OK;
}

static IFileDialog2Vtbl fake_vtbl;
static IFileDialog2 fake_dialog;

static HRESULT WINAPI FakeCoCreateInstance(REFCLSID clsid, LPUNKNOWN outer, DWORD context, REFIID iid, void **object)
{
    (void)clsid;
    (void)outer;
    (void)context;
    (void)iid;
    if (use_old_dialogs) {
        return REGDB_E_CLASSNOTREG;
    }
    fake_vtbl.QueryInterface = Fake_QueryInterface;
    fake_vtbl.Release = Fake_Release;
    fake_vtbl.Show = Fake_Show;
    fake_vtbl.SetOptions = Fake_SetOptions;
    fake_vtbl.SetDefaultExtension = Fake_SetDefaultExtension;
    fake_vtbl.GetOptions = Fake_GetOptions;
    fake_vtbl.SetFolder = Fake_SetFolder;
    fake_vtbl.SetFileName = Fake_SetFileName;
    fake_vtbl.GetFileTypeIndex = Fake_GetFileTypeIndex;
    fake_vtbl.GetResult = Fake_GetResult;
    fake_open_vtbl.Release = FakeOpen_Release;
    fake_open_vtbl.GetResults = FakeOpen_GetResults;
    fake_dialog.lpVtbl = &fake_vtbl;
    *object = &fake_dialog;
    return S_OK;
}

static void SDLCALL dialog_callback(void *userdata, const char * const *files, int filter)
{
    (void)filter;
    CHECK(files && !files[0]);
    ++*(int *)userdata;
}

/* Opens a dialog at a folder with something appended, and checks which folder and file name it starts with */
static void check_location(SDL_FileDialogType type, const WCHAR *folder, const char *suffix, bool forward_slashes, const WCHAR *expected_file)
{
    char *location = NULL;
    char *folder_utf8 = WIN_StringToUTF8W(folder);
    int calls = 0;

    SDL_asprintf(&location, "%s%s", folder_utf8, suffix);
    REQUIRE(location != NULL);
    for (char *c = location; forward_slashes && *c; ++c) {
        if (*c == '\\') {
            *c = '/';
        }
    }

    dialog_folder[0] = L'\0';
    dialog_file[0] = L'\0';
    CHECK(windows_ShowModernFileFolderDialog(type, location, NULL, false, dialog_callback, &calls, NULL, NULL, NULL, NULL, 0, NULL, false));
    CHECK_INT(calls, 1);
    CHECK(SDL_wcscasecmp(dialog_folder, folder) == 0);
    CHECK(SDL_wcscmp(dialog_file, expected_file) == 0);
    if (SDL_wcscasecmp(dialog_folder, folder) != 0 || SDL_wcscmp(dialog_file, expected_file) != 0) {
        printf("location '%s': folder '%ls', file '%ls'\n", location, dialog_folder, dialog_file);
    }
    SDL_free(location);
    SDL_free(folder_utf8);
}

static void forward_slashes(void)
{
    WCHAR folder[MAX_PATH];
    int i;

    /* Any folder that exists and that isn't the root of a drive */
    REQUIRE(GetSystemDirectoryW(folder, SDL_arraysize(folder)) > 3);

    for (i = 0; i < 2; ++i) {
        const bool forward = (i == 1);
        check_location(SDL_FILEDIALOG_OPENFILE, folder, "\\", forward, L"");
        check_location(SDL_FILEDIALOG_OPENFILE, folder, "\\file.txt", forward, L"file.txt");
        check_location(SDL_FILEDIALOG_SAVEFILE, folder, "\\", forward, L"");
        check_location(SDL_FILEDIALOG_SAVEFILE, folder, "\\file.txt", forward, L"file.txt");
        check_location(SDL_FILEDIALOG_OPENFOLDER, folder, "", forward, L"");
        check_location(SDL_FILEDIALOG_OPENFOLDER, folder, "\\", forward, L"");
    }

    /* Both kinds in one path */
    check_location(SDL_FILEDIALOG_OPENFILE, folder, "/file.txt", false, L"file.txt");
    check_location(SDL_FILEDIALOG_OPENFOLDER, folder, "/", false, L"");
}

/* Stands in for the window of the old folder dialog */
static LRESULT CALLBACK FolderDialogProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
{
    if (message == BFFM_SETSELECTIONW && wparam) {
        SDL_wcslcpy(dialog_folder, (const WCHAR *)lparam, SDL_arraysize(dialog_folder));
        return 0;
    }
    return DefWindowProcW(hwnd, message, wparam, lparam);
}

static LPITEMIDLIST selected_folder; /* NULL if the user cancels the dialog */
static void *freed_folder;

static void WINAPI FakeCoTaskMemFree(LPVOID mem)
{
    freed_folder = mem;
    CoTaskMemFree(mem);
}

static LPITEMIDLIST WINAPI FakeSHBrowseForFolderW(BROWSEINFOW *info)
{
    HWND hwnd = CreateWindowExW(0, L"STATIC", NULL, 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, NULL, NULL);

    REQUIRE(hwnd != NULL);
    SetWindowLongPtrW(hwnd, GWLP_WNDPROC, (LONG_PTR)FolderDialogProc);
    info->lpfn(hwnd, BFFM_INITIALIZED, 0, info->lParam);
    DestroyWindow(hwnd);
    SDL_wcslcpy(info->pszDisplayName, L"Display name", MAX_PATH);
    return selected_folder;
}

static void check_old_folder_location(const char *location, const WCHAR *expected)
{
    int calls = 0;
    winFArgs args;

    SDL_zero(args);
    args.callback = dialog_callback;
    args.userdata = &calls;
    args.default_folder = (char *)location;

    dialog_folder[0] = L'\0';
    windows_ShowFolderDialog(&args);
    CHECK_INT(calls, 1);
    CHECK(SDL_wcscmp(dialog_folder, expected) == 0);
}

static void old_folder_location(void)
{
    use_old_dialogs = true;
    check_old_folder_location("C:\\Program Files", L"C:\\Program Files");
    check_old_folder_location("C:\\caf\xc3\xa9\\\xe6\x97\xa5\xe6\x9c\xac", L"C:\\caf\x00e9\\\x65e5\x672c");
    check_old_folder_location("C:/Program Files", L"C:\\Program Files");
    check_old_folder_location(NULL, L"");
}

static SDL_malloc_func original_malloc;
static SDL_calloc_func original_calloc;
static SDL_realloc_func original_realloc;
static SDL_free_func original_free;
static int allocations_until_failure;

static bool fail_this_allocation(void)
{
    return (allocations_until_failure > 0 && --allocations_until_failure == 0);
}

static void *SDLCALL failing_malloc(size_t size)
{
    return fail_this_allocation() ? NULL : original_malloc(size);
}

static void *SDLCALL failing_calloc(size_t nmemb, size_t size)
{
    return fail_this_allocation() ? NULL : original_calloc(nmemb, size);
}

static void *SDLCALL failing_realloc(void *mem, size_t size)
{
    return fail_this_allocation() ? NULL : original_realloc(mem, size);
}

static void use_failing_allocator(void)
{
    SDL_GetMemoryFunctions(&original_malloc, &original_calloc, &original_realloc, &original_free);
    REQUIRE(SDL_SetMemoryFunctions(failing_malloc, failing_calloc, failing_realloc, original_free));

    /* The first error of a thread allocates memory that stays */
    SDL_SetError("Test");
}

static void filters_out_of_memory(void)
{
    static const SDL_DialogFileFilter filters[] = {
        { "Text files", "txt;md" },
        { "All files", "*" }
    };
    wchar_t *list = NULL;
    int i;

    use_failing_allocator();

    /* Let each allocation fail once */
    for (i = 1; i < 100 && !list; ++i) {
        allocations_until_failure = i;
        list = win_get_filters(filters, SDL_arraysize(filters));
        CHECK((list == NULL) == (allocations_until_failure == 0));
        allocations_until_failure = 0;
    }
    CHECK(i > 5);
    REQUIRE(list != NULL);
    CHECK(SDL_wcscmp(list, L"Text files") == 0);
    SDL_free(list);
}

/* Remembers the files, or that there was an error */
static void SDLCALL result_callback(void *userdata, const char * const *files, int filter)
{
    char *results = (char *)userdata;

    (void)filter;
    if (!files) {
        SDL_strlcat(results, "error", 4096);
    }
    for (; files && *files; ++files) {
        SDL_strlcat(results, *files, 4096);
        SDL_strlcat(results, "|", 4096);
    }
}

static void check_old_folder_result(const char *expected)
{
    char results[4096] = "";
    winFArgs args;

    SDL_zero(args);
    args.callback = result_callback;
    args.userdata = results;

    REQUIRE(selected_folder != NULL);
    freed_folder = NULL;
    windows_ShowFolderDialog(&args);
    CHECK(freed_folder == selected_folder);
    selected_folder = NULL;
    CHECK(SDL_strcmp(results, expected) == 0);
    if (SDL_strcmp(results, expected) != 0) {
        printf("results are '%s', expected '%s'\n", results, expected);
    }
}

static void old_folder_result(void)
{
    use_old_dialogs = true;

    REQUIRE(SUCCEEDED(CoInitialize(NULL)));
    selected_folder = ILCreateFromPathW(L"C:\\");
    check_old_folder_result("C:\\|");

    /* The dialog also shows folders that aren't in the file system, like "This PC" */
    REQUIRE(SUCCEEDED(SHGetSpecialFolderLocation(NULL, CSIDL_DRIVES, &selected_folder)));
    check_old_folder_result("error");
    CoUninitialize();
}

/* Stands in for GetOpenFileNameW() and GetSaveFileNameW() */
static const WCHAR *selected_file_folder; /* NULL if the user cancels the dialog */
static const WCHAR *selected_files;       /* separated with '|' */

static BOOL WINAPI FakeGetAnyFileNameW(LPOPENFILENAMEW dialog)
{
    SDL_wcslcpy(dialog_folder, dialog->lpstrInitialDir ? dialog->lpstrInitialDir : L"", SDL_arraysize(dialog_folder));
    SDL_wcslcpy(dialog_file, dialog->lpstrFile, SDL_arraysize(dialog_file));
    dialog_flags = dialog->Flags;
    if (dialog->lpstrDefExt) {
        SDL_wcslcpy(dialog_extension, dialog->lpstrDefExt, SDL_arraysize(dialog_extension));
    }

    if (selected_file_folder) {
        /* A single file has a complete path, more of them are a list with the folder at the start */
        const bool single = (SDL_wcsstr(selected_files, L"|") == NULL);
        WCHAR *c;

        SDL_wcslcpy(dialog->lpstrFile, selected_file_folder, dialog->nMaxFile);
        SDL_wcslcat(dialog->lpstrFile, single ? L"\\" : L"|", dialog->nMaxFile);
        SDL_wcslcat(dialog->lpstrFile, selected_files, dialog->nMaxFile);
        for (c = dialog->lpstrFile; *c; ++c) {
            if (*c == L'|') {
                *c = L'\0';
            }
        }
        c[1] = L'\0';
        dialog->nFilterIndex = 1;
        return TRUE;
    }
    return FALSE;
}

static DWORD WINAPI FakeCommDlgExtendedError(void)
{
    return 0; /* cancelled */
}

static FARPROC WINAPI FakeGetProcAddress(HMODULE module, LPCSTR name)
{
    if (SDL_strcmp(name, "GetOpenFileNameW") == 0 || SDL_strcmp(name, "GetSaveFileNameW") == 0) {
        return (FARPROC)FakeGetAnyFileNameW;
    } else if (SDL_strcmp(name, "CommDlgExtendedError") == 0) {
        return (FARPROC)FakeCommDlgExtendedError;
    }
    return GetProcAddress(module, name);
}

static void check_old_file_location(const char *location, const WCHAR *expected_folder, const WCHAR *expected_file)
{
    int calls = 0;
    winArgs args;

    SDL_zero(args);
    args.callback = dialog_callback;
    args.userdata = &calls;
    args.default_file = (char *)location;

    dialog_folder[0] = L'\0';
    dialog_file[0] = L'\0';
    windows_ShowFileDialog(&args);
    CHECK_INT(calls, 1);
    CHECK(SDL_wcscmp(dialog_folder, expected_folder) == 0);
    CHECK(SDL_wcscmp(dialog_file, expected_file) == 0);
}

static void old_file_location(void)
{
    /* The memory in front of the empty string can't be read */
    char *pages = (char *)VirtualAlloc(NULL, 0x20000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    char *empty = pages + 0x10000;
    DWORD protection;

    REQUIRE(pages != NULL);
    REQUIRE(VirtualProtect(pages, 0x10000, PAGE_NOACCESS, &protection));

    use_old_dialogs = true;
    check_old_file_location("C:\\folder\\", L"C:\\folder\\", L"");
    check_old_file_location("C:/folder/file.txt", L"", L"C:\\folder\\file.txt");
    check_old_file_location(NULL, L"", L"");
    check_old_file_location(empty, L"", L"");

    VirtualFree(pages, 0, MEM_RELEASE);
}

/* Selects files in a folder with a name of this many characters */
static void check_old_file_result(WCHAR character, int length, const char *suffix)
{
    WCHAR folder[MAX_PATH];
    char folder_utf8[1024];
    char expected[4096];
    char results[4096];
    char *text;
    winArgs args;
    int i;

    SDL_wcslcpy(folder, L"C:\\", SDL_arraysize(folder));
    for (i = 3; i < 3 + length; ++i) {
        folder[i] = character;
    }
    folder[i] = L'\0';
    text = WIN_StringToUTF8W(folder);
    REQUIRE(text != NULL);
    SDL_snprintf(folder_utf8, sizeof(folder_utf8), "%s%s", text, suffix);
    SDL_free(text);
    text = NULL;
    for (i = 0; suffix[i]; ++i) {
        folder[3 + length + i] = (WCHAR)suffix[i];
    }
    folder[3 + length + i] = L'\0';

    SDL_zero(args);
    args.callback = result_callback;
    args.userdata = results;
    args.allow_many = true;
    args.flags = OFN_ALLOWMULTISELECT;
    selected_file_folder = folder;

    results[0] = '\0';
    selected_files = L"a.txt";
    windows_ShowFileDialog(&args);
    SDL_snprintf(expected, sizeof(expected), "%s\\a.txt|", folder_utf8);
    CHECK(SDL_strcmp(results, expected) == 0);

    results[0] = '\0';
    selected_files = L"a.txt|caf\x00e9.txt|c";
    windows_ShowFileDialog(&args);
    SDL_snprintf(expected, sizeof(expected), "%s\\a.txt|%s\\caf\xc3\xa9.txt|%s\\c|", folder_utf8, folder_utf8, folder_utf8);
    CHECK(SDL_strcmp(results, expected) == 0);
    if (SDL_strcmp(results, expected) != 0) {
        printf("folder with %d characters: %s\n", (int)SDL_wcslen(folder), results);
    }

    selected_file_folder = NULL;
}

static void old_file_result(void)
{
    use_old_dialogs = true;
    check_old_file_result(L'a', 6, "");
    check_old_file_result(L'a', 200, "");

    /* Windows has a limit of MAX_PATH characters, but these have three bytes each in UTF-8 */
    check_old_file_result(0x65e5, 80, "");
    check_old_file_result(0x65e5, 85, "");
    check_old_file_result(0x65e5, 85, "x"); /* 259 bytes */
    check_old_file_result(0x65e5, 200, "");
}

static void SDLCALL count_callback(void *userdata, const char * const *files, int filter)
{
    int *calls = (int *)userdata;

    (void)filter;
    ++calls[0];
    if (!files) {
        ++calls[1];
    }
}

static void old_file_out_of_memory(void)
{
    bool failed = true;
    int errors = 0;
    int i;

    use_old_dialogs = true;
    use_failing_allocator();

    /* Let each allocation fail once */
    for (i = 1; i < 100 && failed; ++i) {
        int calls[2] = { 0, 0 }; /* all of them, and those that report an error */
        winArgs args;

        SDL_zero(args);
        args.callback = count_callback;
        args.userdata = calls;
        args.default_file = "a.txt";
        args.title = "Title";

        dialog_file[0] = L'\0';
        allocations_until_failure = i;
        windows_ShowFileDialog(&args);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;
        CHECK_INT(calls[0], 1);
        /* There is an error if the dialog wasn't shown */
        CHECK_INT(calls[1], dialog_file[0] ? 0 : 1);
        errors += calls[1];
    }
    CHECK(errors > 0);
    CHECK(!failed);
}

/* Chooses files while each allocation fails once. The files are never missing without an error. */
static void check_result_out_of_memory(bool allow_many, const char *expected)
{
    bool failed = true;
    int errors = 0;
    int i;

    for (i = 1; i < 100 && failed; ++i) {
        char results[4096] = "";
        winArgs args;

        SDL_zero(args);
        args.callback = result_callback;
        args.userdata = results;
        args.allow_many = allow_many;
        args.flags = allow_many ? OFN_ALLOWMULTISELECT : 0;

        SDL_ClearError();
        allocations_until_failure = i;
        windows_ShowFileDialog(&args);
        failed = (allocations_until_failure == 0);
        allocations_until_failure = 0;
        if (failed && SDL_strcmp(results, "error") == 0) {
            CHECK(*SDL_GetError() != '\0');
            ++errors;
        } else {
            CHECK(SDL_strcmp(results, expected) == 0);
            if (SDL_strcmp(results, expected) != 0) {
                printf("allocation %d: '%s'\n", i, results);
            }
        }
    }
    CHECK(errors > 0);
    CHECK(!failed);
}

static void result_out_of_memory(void)
{
    LPITEMIDLIST items[2];

    use_failing_allocator();
    REQUIRE(SUCCEEDED(CoInitialize(NULL)));

    /* These don't have to be files */
    items[0] = ILCreateFromPathW(L"C:\\Windows");
    items[1] = ILCreateFromPathW(L"C:\\Windows\\System32");
    REQUIRE(items[0] != NULL && items[1] != NULL);
    REQUIRE(SUCCEEDED(SHCreateShellItemArrayFromIDLists(2, (LPCITEMIDLIST *)items, &chosen_items)));
    check_result_out_of_memory(false, "C:\\Windows|");
    check_result_out_of_memory(true, "C:\\Windows|C:\\Windows\\System32|");
    chosen_items->lpVtbl->Release(chosen_items);
    chosen_items = NULL;
    ILFree(items[0]);
    ILFree(items[1]);
    CoUninitialize();

    use_old_dialogs = true;
    selected_file_folder = L"C:\\folder";
    selected_files = L"a.txt";
    check_result_out_of_memory(false, "C:\\folder\\a.txt|");
    check_result_out_of_memory(true, "C:\\folder\\a.txt|");
    selected_files = L"a.txt|b.txt";
    check_result_out_of_memory(true, "C:\\folder\\a.txt|C:\\folder\\b.txt|");
    selected_file_folder = NULL;
}

static void save_options(void)
{
    int backend, mode;
    for (backend = 0; backend < 2; ++backend) {
        use_old_dialogs = backend != 0;
        for (mode = 0; mode < 3; ++mode) {
            SDL_PropertiesID props = SDL_CreateProperties();
            winArgs args;
            int calls = 0;
            SDL_zero(args);
            args.callback = dialog_callback;
            args.userdata = &calls;
            args.is_save = mode != 2;
            REQUIRE(props != 0);
            initial_options = mode == 1 ? FOS_OVERWRITEPROMPT : 0;
            if (mode != 0) {
                REQUIRE(SDL_SetStringProperty(props, SDL_PROP_FILE_DIALOG_DEFAULT_EXTENSION_STRING, "txt"));
                REQUIRE(SDL_SetBooleanProperty(props, SDL_PROP_FILE_DIALOG_OVERWRITE_PROMPT_BOOLEAN, false));
            }
            REQUIRE(SetFileDialogOptions(&args, props));
            SDL_DestroyProperties(props);

            dialog_extension[0] = 0;
            dialog_flags = 0;
            windows_ShowFileDialog(&args);
            CHECK_INT(calls, 1);
            CHECK(SDL_wcscmp(dialog_extension, mode == 1 ? L"txt" : L"") == 0);
            CHECK(((dialog_flags & (use_old_dialogs ? OFN_OVERWRITEPROMPT : FOS_OVERWRITEPROMPT)) != 0) == (mode == 0));
            SDL_free(args.default_extension);
        }
    }
    use_old_dialogs = false;
}

static const RegressionCase cases[] = {
    { "filters_out_of_memory", filters_out_of_memory },
    { "forward_slashes", forward_slashes },
    { "old_file_location", old_file_location },
    { "old_file_out_of_memory", old_file_out_of_memory },
    { "old_file_result", old_file_result },
    { "old_folder_location", old_folder_location },
    { "old_folder_result", old_folder_result },
    { "save_options", save_options },
    { "result_out_of_memory", result_out_of_memory },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
