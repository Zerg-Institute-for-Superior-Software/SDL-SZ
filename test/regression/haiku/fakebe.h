/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* The part of the Haiku API that SDL uses, with a fake screen and fake windows.
 *
 * There is only one thread: a posted message is handled before PostMessage() returns.
 * CMakeLists.txt generates the headers of the Haiku kits, which all include this file.
 */
#ifndef fakebe_h_
#define fakebe_h_

/* SDL includes some of the headers in an extern "C" block */
extern "C++" {

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <map>
#include <memory>
#include <new>
#include <string>
#include <vector>

typedef int8_t int8;
typedef uint8_t uint8;
typedef int32_t int32;
typedef uint16_t uint16;
typedef uint32_t uint32;
typedef int32 status_t;
typedef uint32 type_code;

enum
{
    B_OK = 0,
    B_ERROR = -1
};

enum
{
    B_INT8_TYPE = 'BYTE',
    B_MIME_TYPE = 'MIME',
    B_MOUSE_MOVED = '_MMV',
    B_MOUSE_DOWN = '_MDN',
    B_MOUSE_UP = '_MUP',
    B_MOUSE_WHEEL_CHANGED = '_MWC',
    B_KEY_DOWN = '_KYD',
    B_KEY_UP = '_KYU',
    B_UNMAPPED_KEY_DOWN = '_UKD',
    B_UNMAPPED_KEY_UP = '_UKU',
    B_LOCALE_CHANGED = '_LCC',
    B_REFS_RECEIVED = '_RRC',
    B_SAVE_REQUESTED = '_SRQ',
    B_CANCEL = '_CNC'
};

enum
{
    B_PRIMARY_MOUSE_BUTTON = 1,
    B_SECONDARY_MOUSE_BUTTON = 2,
    B_TERTIARY_MOUSE_BUTTON = 4,
    B_EXITED_VIEW = 2
};

enum window_look
{
    B_NO_BORDER_WINDOW_LOOK = 19,
    B_TITLED_WINDOW_LOOK = 1,
    B_MODAL_WINDOW_LOOK = 3
};

enum window_feel
{
    B_NORMAL_WINDOW_FEEL = 0,
    B_MODAL_SUBSET_WINDOW_FEEL = 2
};

enum
{
    B_NOT_RESIZABLE = 0x2,
    B_NOT_ZOOMABLE = 0x40,
    B_WILL_DRAW = 0x20000000,
    B_FRAME_EVENTS = 0x4000000,
    B_CLOSE_ON_ESCAPE = 0x200000,
    B_FOLLOW_ALL_SIDES = 0x1234
};

enum color_space
{
    B_RGB32 = 0x0008,
    B_RGBA32 = 0x2008,
    B_RGB24 = 0x0003,
    B_RGB16 = 0x0005,
    B_RGB15 = 0x0010,
    B_RGBA15 = 0x2010,
    B_CMAP8 = 0x0004,
    B_RGB32_BIG = 0x1008,
    B_RGBA32_BIG = 0x3008,
    B_RGB24_BIG = 0x1003,
    B_RGB16_BIG = 0x1005,
    B_RGB15_BIG = 0x1010,
    B_RGBA15_BIG = 0x3010
};

typedef struct
{
    uint32 pixel_clock; /* in kHz */
    uint16 h_display;
    uint16 h_sync_start;
    uint16 h_sync_end;
    uint16 h_total;
    uint16 v_display;
    uint16 v_sync_start;
    uint16 v_sync_end;
    uint16 v_total;
    uint32 flags;
} display_timing;

typedef struct
{
    display_timing timing;
    uint32 space;
    uint16 virtual_width;
    uint16 virtual_height;
    uint16 h_display_start;
    uint16 v_display_start;
    uint32 flags;
} display_mode;

class BPoint
{
  public:
    float x, y;

    BPoint(float px = 0.0f, float py = 0.0f) : x(px), y(py) {}
};

#define B_ORIGIN BPoint(0.0f, 0.0f)

/* The right and bottom edges belong to the rectangle, so one of N pixels has a width of N - 1. */
class BRect
{
  public:
    float left, top, right, bottom;

    BRect(float l = 0.0f, float t = 0.0f, float r = -1.0f, float b = -1.0f) : left(l), top(t), right(r), bottom(b) {}
    float Width() const { return right - left; }
    float Height() const { return bottom - top; }
    void OffsetTo(float x, float y)
    {
        right += x - left;
        bottom += y - top;
        left = x;
        top = y;
    }
};

/* A file, which doesn't have to exist */
struct entry_ref
{
    std::string path;
};

class BPath
{
  public:
    const char *Path() const { return path.c_str(); }
    status_t GetParent(BPath *parent) const
    {
        parent->path = path.substr(0, path.rfind('/'));
        return B_OK;
    }

    std::string path;
};

class BEntry
{
  public:
    BEntry() {}
    BEntry(const entry_ref *file) : ref(*file) {}
    BEntry(const char *path, bool) { ref.path = path; }

    status_t SetTo(const entry_ref *file)
    {
        ref = *file;
        return B_OK;
    }
    status_t SetTo(const char *path)
    {
        ref.path = path;
        return B_OK;
    }
    status_t GetRef(entry_ref *file) const
    {
        *file = ref;
        return B_OK;
    }
    status_t GetPath(BPath *path) const
    {
        path->path = ref.path;
        return B_OK;
    }

  private:
    entry_ref ref;
};

class BNode
{
  public:
    BNode(bool is_directory) : directory(is_directory) {}

    status_t GetStat(struct stat *info) const
    {
        memset(info, 0, sizeof(*info));
        info->st_mode = directory ? S_IFDIR : S_IFREG;
        return B_OK;
    }

  private:
    bool directory;
};

/* The tests that use these define them */

enum path_base_directory
{
    B_FIND_PATH_IMAGE_PATH = 1000
};

enum directory_which
{
    B_USER_SETTINGS_DIRECTORY = 3006,
    B_USER_CACHE_DIRECTORY = 3014
};

#define B_APP_IMAGE_SYMBOL ((const void *)NULL)

status_t find_path(const void *code, path_base_directory base, const char *subpath, char *path, size_t size);
status_t find_directory(directory_which which, dev_t volume, bool create, char *path, int32 size);
status_t create_directory(const char *path, mode_t mode);

/* Data that ends right before an inaccessible page, so reading too much of it crashes */
class GuardedData
{
  public:
    GuardedData(const void *data, size_t data_size) : size(data_size)
    {
        const size_t page = (size_t)sysconf(_SC_PAGESIZE);
        readable_size = (size / page + 1) * page;
        mapped_size = readable_size + page;
        memory = (char *)mmap(NULL, mapped_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (memory == MAP_FAILED) {
            abort();
        }
        memcpy(memory + readable_size - size, data, size);
        mprotect(memory + readable_size, page, PROT_NONE);
    }
    ~GuardedData() { munmap(memory, mapped_size); }
    GuardedData(const GuardedData &) = delete;
    GuardedData &operator=(const GuardedData &) = delete;

    const void *Data() const { return memory + readable_size - size; }
    size_t Size() const { return size; }
    void SetReadable(bool readable) { mprotect(memory, readable_size, readable ? PROT_READ : PROT_NONE); }

  private:
    size_t size, readable_size, mapped_size;
    char *memory;
};

class BMessage
{
  public:
    uint32 what;

    BMessage(uint32 command = 0) : what(command) {}

    status_t AddString(const char *name, const char *value) { return Add(strings, name, std::string(value)); }
    status_t AddInt32(const char *name, int32 value) { return Add(numbers, name, value); }
    status_t AddBool(const char *name, bool value) { return Add(numbers, name, value ? 1 : 0); }
    status_t AddRef(const char *name, const entry_ref *file)
    {
        refs[name].push_back(*file);
        return B_OK;
    }
    status_t AddData(const char *name, type_code, const void *value, ssize_t size)
    {
        data[name] = std::make_shared<GuardedData>(value, (size_t)size);
        return B_OK;
    }

    status_t FindInt32(const char *name, int32 *value) const
    {
        const std::map<std::string, int32>::const_iterator i = numbers.find(name);
        if (i == numbers.end()) {
            return B_ERROR;
        }
        *value = i->second;
        return B_OK;
    }
    status_t FindBool(const char *name, bool *value) const
    {
        int32 number;
        if (FindInt32(name, &number) != B_OK) {
            return B_ERROR;
        }
        *value = (number != 0);
        return B_OK;
    }
    status_t FindString(const char *name, const char **value) const
    {
        const std::map<std::string, std::string>::const_iterator i = strings.find(name);
        if (i == strings.end()) {
            return B_ERROR;
        }
        *value = i->second.c_str();
        return B_OK;
    }
    /* The data isn't terminated, and belongs to the message */
    status_t FindData(const char *name, type_code, const void **value, ssize_t *size) const
    {
        const std::map<std::string, std::shared_ptr<GuardedData> >::const_iterator i = data.find(name);
        if (i == data.end()) {
            return B_ERROR;
        }
        *value = i->second->Data();
        *size = (ssize_t)i->second->Size();
        return B_OK;
    }
    /* Only counts the files */
    status_t GetInfo(const char *name, type_code *, int32 *count) const
    {
        const std::map<std::string, std::vector<entry_ref> >::const_iterator i = refs.find(name);
        *count = (i == refs.end()) ? 0 : (int32)i->second.size();
        return *count ? B_OK : B_ERROR;
    }
    status_t FindRef(const char *name, int32 index, entry_ref *file) const
    {
        int32 count;
        if (GetInfo(name, NULL, &count) != B_OK || index >= count) {
            return B_ERROR;
        }
        *file = refs.find(name)->second[index];
        return B_OK;
    }
    status_t FindRef(const char *name, entry_ref *file) const { return FindRef(name, 0, file); }

    /* Only messages from the system have these */
    status_t FindInt8(const char *, int32, int8 *) const { return B_ERROR; }
    status_t FindFloat(const char *, float *) const { return B_ERROR; }
    status_t FindPoint(const char *, BPoint *) const { return B_ERROR; }

    /* Not a part of the Haiku API */
    void SetDataReadable(bool readable)
    {
        std::map<std::string, std::shared_ptr<GuardedData> >::iterator i;
        for (i = data.begin(); i != data.end(); ++i) {
            i->second->SetReadable(readable);
        }
    }

  private:
    template<class T> status_t Add(std::map<std::string, T> &values, const char *name, const T &value)
    {
        values[name] = value;
        return B_OK;
    }

    std::map<std::string, int32> numbers;
    std::map<std::string, std::string> strings;
    std::map<std::string, std::vector<entry_ref> > refs;
    std::map<std::string, std::shared_ptr<GuardedData> > data;
};

/* Other threads can change the data as soon as the clipboard is unlocked, so nobody can read it then */
class BClipboard
{
  public:
    bool Lock()
    {
        contents.SetDataReadable(true);
        return true;
    }
    void Unlock() { contents.SetDataReadable(false); }
    status_t Clear()
    {
        contents = BMessage();
        return B_OK;
    }
    status_t Commit() { return B_OK; }
    BMessage *Data() { return &contents; }

  private:
    BMessage contents;
};

extern BClipboard *be_clipboard;

class BMessageQueue
{
  public:
    BMessage *FindMessage(uint32, int32) { return NULL; }
    void RemoveMessage(BMessage *) {}
};

class BLocker
{
  public:
    bool Lock() { return true; }
    void Unlock() {}
};

class BHandler
{
  public:
    virtual ~BHandler() {}
    virtual void MessageReceived(BMessage *) {}
};

class BLooper : public BHandler
{
  public:
    BLooper(const char * = NULL) {}

    bool Lock() { return true; }
    void Unlock() {}
    bool LockLooper() { return true; }
    BMessageQueue *MessageQueue() { return &queue; }
    int32 Run() { return 1; }
    virtual void Quit() {}
    virtual void DispatchMessage(BMessage *message, BHandler *target) { target->MessageReceived(message); }
    status_t PostMessage(BMessage *message)
    {
        DispatchMessage(message, this);
        return B_OK;
    }
    status_t PostMessage(uint32 command)
    {
        BMessage message(command);
        return PostMessage(&message);
    }

  private:
    BMessageQueue queue;
};

class BMessenger
{
  public:
    BMessenger(const BHandler *, BLooper *target) : looper(target) {}

    status_t SendMessage(BMessage *message) { return looper->PostMessage(message); }

  private:
    BLooper *looper;
};

class BApplication : public BLooper
{
  public:
    BApplication(const char *) {}

    bool IsCursorHidden() const { return false; }
    void HideCursor() {}
    void ShowCursor() {}
};

extern BApplication *be_app;

inline void set_mouse_position(int32, int32) {}

class BBitmap
{
};

typedef struct
{
    uint8 red;
    uint8 green;
    uint8 blue;
    uint8 alpha;
} rgb_color;

class BView : public BHandler
{
  public:
    BView(BRect, const char *, uint32, uint32) {}

    void DrawBitmap(const BBitmap *, BPoint) {}
    void SetViewColor(rgb_color) {}
    void SetLowColor(rgb_color) {}
    void SetHighColor(rgb_color) {}
};

class BGLView : public BView
{
  public:
    BGLView(BRect frame, const char *name, uint32 resizing, uint32 flags, uint32) : BView(frame, name, resizing, flags) {}

    void LockGL() {}
    void UnlockGL() {}
    void SwapBuffers() {}
    status_t CopyPixelsIn(BBitmap *, BPoint) { return B_OK; }
};

class BWindow : public BLooper
{
  public:
    BWindow(BRect bounds, const char *, window_look l, window_feel, uint32 f)
        : frame(bounds), look(l), flags(f), hidden(true), minimized(false),
          min_width(0.0f), max_width(32768.0f), min_height(0.0f), max_height(32768.0f)
    {
    }

    virtual void Quit() { delete this; }

    virtual void Show() { hidden = false; }
    virtual void Hide() { hidden = true; }
    bool IsHidden() const { return hidden; }
    virtual void Minimize(bool minimize) { minimized = minimize; }
    bool IsMinimized() const { return minimized; }
    void Zoom() { Zoom(BPoint(0.0f, 0.0f), 0.0f, 0.0f); }
    virtual void Zoom(BPoint, float, float) {}

    BRect Frame() const { return frame; }
    BRect Bounds() const { return BRect(0.0f, 0.0f, frame.Width(), frame.Height()); }
    void MoveTo(float x, float y)
    {
        frame.OffsetTo(x, y);
        FrameMoved(BPoint(x, y));
    }
    /* Keeps to the limits, just like the user can't drag the window border beyond them */
    void ResizeTo(float width, float height)
    {
        width = (width < min_width) ? min_width : (width > max_width) ? max_width : width;
        height = (height < min_height) ? min_height : (height > max_height) ? max_height : height;
        if (width != frame.Width() || height != frame.Height()) {
            frame.right = frame.left + width;
            frame.bottom = frame.top + height;
            FrameResized(width, height);
        }
    }
    void SetSizeLimits(float min_w, float max_w, float min_h, float max_h)
    {
        if (min_w > max_w || min_h > max_h) {
            return;
        }
        min_width = min_w;
        max_width = max_w;
        min_height = min_h;
        max_height = max_h;
        ResizeTo(frame.Width(), frame.Height());
    }
    void GetSizeLimits(float *min_w, float *max_w, float *min_h, float *max_h) const
    {
        *min_w = min_width;
        *max_w = max_width;
        *min_h = min_height;
        *max_h = max_height;
    }
    void UpdateSizeLimits() {}
    virtual void FrameMoved(BPoint) {}
    virtual void FrameResized(float, float) {}

    void SetTitle(const char *) {}
    status_t SetLook(window_look l)
    {
        look = l;
        return B_OK;
    }
    window_look Look() const { return look; }
    status_t SetFeel(window_feel) { return B_OK; }
    status_t SetFlags(uint32 f)
    {
        flags = f;
        return B_OK;
    }
    uint32 Flags() const { return flags; }
    status_t AddToSubset(BWindow *) { return B_OK; }
    status_t RemoveFromSubset(BWindow *) { return B_OK; }
    void AddChild(BView *) {}
    bool RemoveChild(BView *) { return true; }

  private:
    BRect frame;
    window_look look;
    uint32 flags;
    bool hidden;
    bool minimized;
    float min_width, max_width, min_height, max_height;
};

enum color_which
{
    B_PANEL_TEXT_COLOR = 10
};

inline rgb_color ui_color(color_which)
{
    const rgb_color black = { 0, 0, 0, 255 };
    return black;
}

#define max_c(a, b) ((a) > (b) ? (a) : (b))

enum
{
    B_FONT_ALL = 0x1FF
};

class BFont
{
  public:
    float Size() const { return 12.0f; }
};

extern const BFont *be_plain_font;

/* Only for ASCII characters */
class BString
{
  public:
    BString(const char *string) : text(string) {}

    int32 CountChars() const { return (int32)text.size(); }
    const char *CharAt(int32 index) const { return text.c_str() + index; }

  private:
    std::string text;
};

class BSize
{
  public:
    float Width() const { return 100.0f; }
};

class BButton : public BView
{
  public:
    BButton(const char *text) : BView(BRect(), "", 0, 0), label(text) {}

    const char *Label() const { return label.c_str(); }

  private:
    std::string label;
};

class BTextView : public BView
{
  public:
    BTextView() : BView(BRect(), "", 0, 0) {}

    void SetWordWrap(bool) {}
    void SetStylable(bool) {}
    void SetFontAndColor(const BFont *, uint32, const rgb_color *) {}
    void Insert(const char *) {}
    BSize PreferredSize() const { return BSize(); }
};

class BLayout
{
  public:
    BLayout() : view(BRect(), "", 0, 0) {}

    BView *View() { return &view; }

  private:
    BView view;
};

enum button_width
{
    B_WIDTH_FROM_LABEL = 2
};

enum alert_type
{
    B_INFO_ALERT = 1,
    B_WARNING_ALERT = 3,
    B_STOP_ALERT = 4
};

/* The user clicks the button with the label "clicked", or closes the alert if that is NULL */
class BAlert : public BWindow
{
  public:
    BAlert(const char *title, const char *, const char *, const char *, const char *, button_width, alert_type)
        : BWindow(BRect(0.0f, 0.0f, 99.0f, 99.0f), title, B_MODAL_WINDOW_LOOK, B_NORMAL_WINDOW_FEEL, 0), icon(BRect(), "", 0, 0), default_button(NULL)
    {
    }
    ~BAlert()
    {
        for (size_t i = 0; i < buttons.size(); ++i) {
            delete buttons[i];
        }
    }

    void SetType(alert_type) {}
    void AddButton(const char *label) { buttons.push_back(new BButton(label)); }
    int32 CountButtons() const { return (int32)buttons.size(); }
    BButton *ButtonAt(int32 index) const { return buttons[index]; }
    void SetDefaultButton(BButton *button) { default_button = button; }
    BTextView *TextView() { return &text; }
    BLayout *GetLayout() { return &layout; }
    BView *FindView(const char *) { return &icon; }

    /* Returns the index of the button, or -1 if there was no click. This deletes the alert. */
    int32 Go()
    {
        int32 result = -1;
        for (int32 i = 0; i < CountButtons(); ++i) {
            if (clicked && strcmp(ButtonAt(i)->Label(), clicked) == 0) {
                result = i;
            }
        }
        last_default = default_button ? default_button->Label() : "";
        Quit();
        return result;
    }

    static const char *clicked;
    static std::string last_default; /* The default button of the last alert */

  private:
    BTextView text;
    BLayout layout;
    BView icon;
    std::vector<BButton *> buttons;
    BButton *default_button;
};

struct stat_beos;

class BRefFilter
{
  public:
    virtual ~BRefFilter() {}
    virtual bool Filter(const entry_ref *ref, BNode *node, struct stat_beos *stat, const char *mime_type) = 0;
};

enum file_panel_mode
{
    B_OPEN_PANEL,
    B_SAVE_PANEL
};

enum file_panel_button
{
    B_CANCEL_BUTTON,
    B_DEFAULT_BUTTON
};

enum
{
    B_FILE_NODE = 1,
    B_DIRECTORY_NODE = 4
};

/* Lets the test see and choose files */
class BFilePanel
{
  public:
    BFilePanel(file_panel_mode, BMessenger *messenger, const entry_ref *, uint32, bool, BMessage *, BRefFilter *ref_filter, bool)
        : window(new BWindow(BRect(0.0f, 0.0f, 99.0f, 99.0f), "", B_TITLED_WINDOW_LOOK, B_NORMAL_WINDOW_FEEL, 0)), target(messenger), filter(ref_filter), visible(false)
    {
        current = this;
    }
    ~BFilePanel()
    {
        window->Quit();
        current = NULL;
    }

    BWindow *Window() const { return window; }
    void SetButtonLabel(file_panel_button, const char *) {}
    void Show() { visible = true; }

    bool IsShown() const { return visible; }
    bool Shows(const char *path, bool is_directory) const
    {
        entry_ref ref;
        BNode node(is_directory);
        ref.path = path;
        return !filter || filter->Filter(&ref, &node, NULL, "application/octet-stream");
    }
    /* This deletes the panel */
    void Choose(const char *path)
    {
        BMessage chosen(B_REFS_RECEIVED), closed(B_CANCEL);
        entry_ref ref;
        ref.path = path;
        chosen.AddRef("refs", &ref);
        target->SendMessage(&chosen);
        target->SendMessage(&closed);
    }

    static BFilePanel *current;

  private:
    BWindow *window;
    BMessenger *target;
    BRefFilter *filter;
    bool visible;
};

/* What the only screen can do, and what happened to it */
struct FakeScreen
{
    std::vector<display_mode> modes;
    display_mode current;
    std::vector<display_mode> set_modes; /* The parameter of every call of SetMode() */
    std::vector<void *> mode_lists;      /* The results of GetModeList() that weren't released yet */
    bool fail_get_mode_list;
    bool fail_set_mode;
};

extern FakeScreen fake_screen;

class BScreen
{
  public:
    BScreen(BWindow * = NULL) {}

    bool IsValid() const { return true; }
    BRect Frame() const { return BRect(0.0f, 0.0f, fake_screen.current.virtual_width - 1.0f, fake_screen.current.virtual_height - 1.0f); }
    status_t GetMode(display_mode *mode)
    {
        *mode = fake_screen.current;
        return B_OK;
    }
    /* The caller must release the list with free() */
    status_t GetModeList(display_mode **list, uint32 *count)
    {
        const size_t size = fake_screen.modes.size() * sizeof(display_mode);
        if (fake_screen.fail_get_mode_list) {
            return B_ERROR;
        }
        *list = (display_mode *)malloc(size);
        if (!*list) {
            return B_ERROR;
        }
        memcpy(*list, &fake_screen.modes[0], size);
        fake_screen.mode_lists.push_back(*list);
        *count = (uint32)fake_screen.modes.size();
        return B_OK;
    }
    status_t SetMode(display_mode *mode)
    {
        fake_screen.set_modes.push_back(*mode);
        if (fake_screen.fail_set_mode) {
            return B_ERROR;
        }
        for (size_t i = 0; i < fake_screen.modes.size(); ++i) {
            if (memcmp(&fake_screen.modes[i], mode, sizeof(*mode)) == 0) {
                fake_screen.current = *mode;
                return B_OK;
            }
        }
        return B_ERROR;
    }
};

} /* extern "C++" */

#endif /* fakebe_h_ */
