/*
  Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely.
*/

/* How the X11 driver gets along with the other clients of the X server.
 *
 * The test is the other client too: the peer has its own connection to a real X server. It reacts whenever SDL looks
 * for events, after everything that SDL has sent has arrived, so the order of events is always the same.
 *
 * An X error that SDL doesn't handle ends the process, like it does in an application.
 */
#include "SDL_internal.h"

#include "events/SDL_keyboard_c.h"
#include "video/x11/SDL_x11video.h"
#include <X11/keysym.h>

#include "regression.h"
#include "../../testautomation_memory.h"

static Display *peer;
static Window peer_window;

static SDL_DYNX11FN_XCheckIfEvent real_XCheckIfEvent;
static SDL_DYNX11FN_XGetWindowProperty real_XGetWindowProperty;

static Atom PeerAtom(const char *name)
{
    return X11_XInternAtom(peer, name, False);
}

/* The source of a drag. It owns the selection that the data is transferred with. */
static const char *drag_text;           /* what it delivers, or NULL if it refuses to */
static bool drag_source_quits;          /* it is gone as soon as the data has been delivered */
static int drag_status_count;           /* XdndStatus messages */
static bool drag_status_accepted;
static int drag_finished_count;         /* XdndFinished messages */
static bool drag_finished_accepted;

/* The owner of the clipboard and of the primary selection */
static const char *owner_text;          /* what it delivers, or NULL if it refuses to */
static const char *owner_clipboard_text; /* the same for the clipboard only, if it isn't NULL */
static bool owner_silent;               /* it doesn't answer at all */
static bool owner_omits_target;         /* if it refuses, it doesn't say what, like SDL 2 */
static Atom owner_targets[4];           /* the types that it has the data in */
static int owner_num_targets;
static int owner_targets_format = 32;
static bool owner_holds_targets;        /* it doesn't answer a request for the types until it is asked for the data */
static XSelectionRequestEvent held_request;     /* the last one that it hasn't answered */
static bool answer_held_request;        /* as soon as SDL has handled all events */

/* What the peer got when it asked SDL for a selection */
static int paste_count;
static Atom paste_property;             /* None if SDL refused */

static void DestroyPeerWindow(void)
{
    X11_XDestroyWindow(peer, peer_window);
    peer_window = None;
    X11_XSync(peer, False);
}

static void AnswerRequest(const XSelectionRequestEvent *request)
{
    const char *text = owner_text;
    XEvent reply;

    if (owner_clipboard_text && request->selection == PeerAtom("CLIPBOARD")) {
        text = owner_clipboard_text;
    }
    if (owner_silent) {
        held_request = *request;
        return;
    }
    if (owner_holds_targets) {
        if (request->target != PeerAtom("TARGETS")) {
            owner_holds_targets = false;
            AnswerRequest(&held_request);
            answer_held_request = true;
        }
        held_request = *request;
        return;
    }

    SDL_zero(reply);
    reply.xselection.type = SelectionNotify;
    reply.xselection.requestor = request->requestor;
    reply.xselection.selection = request->selection;
    reply.xselection.target = request->target;
    reply.xselection.property = None;
    reply.xselection.time = request->time;

    if (request->selection == PeerAtom("XdndSelection") && drag_text) {
        X11_XChangeProperty(peer, request->requestor, request->property, request->target, 8, PropModeReplace,
                            (const unsigned char *)drag_text, (int)SDL_strlen(drag_text));
        reply.xselection.property = request->property;
    } else if (request->target == PeerAtom("TARGETS")) {
        const int count = owner_num_targets * (owner_targets_format == 32 ? 1 : sizeof(Atom));
        if (count > 0) {
            X11_XChangeProperty(peer, request->requestor, request->property, XA_ATOM, owner_targets_format, PropModeReplace,
                                (const unsigned char *)owner_targets, count);
            reply.xselection.property = request->property;
        }
    } else if (text) {
        X11_XChangeProperty(peer, request->requestor, request->property, request->target, 8, PropModeReplace,
                            (const unsigned char *)text, (int)SDL_strlen(text));
        reply.xselection.property = request->property;
    } else if (owner_omits_target) {
        reply.xselection.target = None;
    }
    X11_XSendEvent(peer, request->requestor, False, NoEventMask, &reply);

    if (drag_source_quits) {
        DestroyPeerWindow();
    }
}

static void HandlePeerEvent(const XEvent *event)
{
    if (event->type == SelectionRequest) {
        AnswerRequest(&event->xselectionrequest);
    } else if (event->type == SelectionNotify) {
        ++paste_count;
        paste_property = event->xselection.property;
    } else if (event->type == ClientMessage) {
        if (event->xclient.message_type == PeerAtom("XdndStatus")) {
            ++drag_status_count;
            drag_status_accepted = (event->xclient.data.l[1] & 1) != 0;
        } else if (event->xclient.message_type == PeerAtom("XdndFinished")) {
            ++drag_finished_count;
            drag_finished_accepted = (event->xclient.data.l[1] & 1) != 0;
        }
    }
}

static Bool IsAnyEvent(Display *display, XEvent *event, XPointer arg)
{
    return True;
}

static void RunPeer(void)
{
    XEvent event;

    X11_XSync(peer, False);
    while (real_XCheckIfEvent(peer, &event, IsAnyEvent, NULL)) {
        HandlePeerEvent(&event);
    }
    X11_XSync(peer, False);
}

/* What SDL calls to look for events */
static Bool PeerCheckIfEvent(Display *display, XEvent *event, Bool (*predicate)(Display *, XEvent *, XPointer), XPointer arg)
{
    Bool found;

    if (display != peer) {
        X11_XSync(display, False);
        RunPeer();
        X11_XSync(display, False);
    }
    found = real_XCheckIfEvent(display, event, predicate, arg);
    if (!found && answer_held_request) {
        answer_held_request = false;
        AnswerRequest(&held_request);
    }
    return found;
}

/* Xlib returns an array of long if the items of a property have 32 bits, but only one byte per item if they have 8.
 * Zeros behind such a property make the result the same every time if SDL reads too far. */
static int PaddedGetWindowProperty(Display *display, Window w, Atom property, long offset, long length, Bool del, Atom req_type,
                                   Atom *type, int *format, unsigned long *count, unsigned long *bytes_left, unsigned char **data)
{
    const int result = real_XGetWindowProperty(display, w, property, offset, length, del, req_type, type, format, count, bytes_left, data);

    if (result == Success && *data && *format == 8) {
        unsigned char *padded = (unsigned char *)calloc(*count + 1, sizeof(long));
        REQUIRE(padded != NULL);
        memcpy(padded, *data, *count);
        X11_XFree(*data);
        *data = padded;
    }
    return result;
}

/* Must run first in every test that needs an X server */
static void StartPeer(void)
{
    Atom type;
    int format;
    unsigned long count, bytes_left;
    unsigned char *data;

    /* Nothing from the environment may change how SDL behaves */
    SDL_setenv_unsafe("SDL_IM_MODULE", "xim", 1);
    SDL_unsetenv_unsafe("XMODIFIERS");
    SDL_unsetenv_unsafe("GDK_SCALE");
    SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "x11", SDL_HINT_OVERRIDE);

    if (!SDL_X11_LoadSymbols()) {
        SKIP("the X11 libraries are missing");
    }
    peer = X11_XOpenDisplay(NULL);
    if (!peer) {
        SKIP("there is no X server");
    }

    /* The tests take the clipboard and send events that would confuse a user or a window manager */
    if (X11_XGetWindowProperty(peer, DefaultRootWindow(peer), PeerAtom("_NET_SUPPORTING_WM_CHECK"), 0, 1, False, XA_WINDOW,
                               &type, &format, &count, &bytes_left, &data) == Success) {
        X11_XFree(data);
        if (format == 32) {
            SKIP("the X server is in use by a desktop, run the test on one of its own");
        }
    }

    peer_window = X11_XCreateWindow(peer, DefaultRootWindow(peer), 0, 0, 1, 1, 0, CopyFromParent, InputOnly, CopyFromParent, 0, NULL);
    X11_XSync(peer, False);

    real_XCheckIfEvent = X11_XCheckIfEvent;
    X11_XCheckIfEvent = PeerCheckIfEvent;
    real_XGetWindowProperty = X11_XGetWindowProperty;
    X11_XGetWindowProperty = PaddedGetWindowProperty;
}

static SDL_Window *window;
static Window xwindow;

/* Shows a window and handles the events that come with it */
static void CreateWindow(void)
{
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    window = SDL_CreateWindow("x11events", 320, 240, 0);
    REQUIRE(window != NULL);
    xwindow = window->internal->xwindow;
    SDL_SyncWindow(window);
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
}

static void SendDragMessage(const char *type, long l1, long l2, long l3, long l4)
{
    XEvent event;

    SDL_zero(event);
    event.xclient.type = ClientMessage;
    event.xclient.window = xwindow;
    event.xclient.message_type = PeerAtom(type);
    event.xclient.format = 32;
    event.xclient.data.l[0] = (long)peer_window;
    event.xclient.data.l[1] = l1;
    event.xclient.data.l[2] = l2;
    event.xclient.data.l[3] = l3;
    event.xclient.data.l[4] = l4;
    X11_XSendEvent(peer, xwindow, False, NoEventMask, &event);
    X11_XSync(peer, False);
}

#define XDND_VERSION (5L << 24)

/* The pointer enters the window with something that has up to three types */
static void DragEnter(const char *mime_type)
{
    X11_XSetSelectionOwner(peer, PeerAtom("XdndSelection"), peer_window, CurrentTime);
    SendDragMessage("XdndEnter", XDND_VERSION, (long)PeerAtom(mime_type), None, None);
}

/* The same if the types are in a property because there are more than three */
static void DragEnterWithList(void)
{
    X11_XSetSelectionOwner(peer, PeerAtom("XdndSelection"), peer_window, CurrentTime);
    SendDragMessage("XdndEnter", XDND_VERSION | 1, None, None, None);
}

static void DragMove(void)
{
    SendDragMessage("XdndPosition", 0, (20L << 16) | 20, CurrentTime, (long)PeerAtom("XdndActionCopy"));
}

static void DragDrop(void)
{
    SendDragMessage("XdndDrop", 0, CurrentTime, 0, 0);
}

/* The events that the application gets about a drag */
static struct
{
    int begin;
    int position;
    int data;
    int complete;
    char text[64];
} drop;

static void GetDropEvents(void)
{
    SDL_Event event;

    SDL_zero(drop);
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
        case SDL_EVENT_DROP_BEGIN:
            ++drop.begin;
            break;
        case SDL_EVENT_DROP_POSITION:
            ++drop.position;
            break;
        case SDL_EVENT_DROP_TEXT:
        case SDL_EVENT_DROP_FILE:
            ++drop.data;
            SDL_strlcpy(drop.text, event.drop.data, sizeof(drop.text));
            break;
        case SDL_EVENT_DROP_COMPLETE:
            ++drop.complete;
            break;
        default:
            break;
        }
    }
}

/* A drag from a new source works, so nothing is left of the one before */
static void CheckNextDrag(void)
{
    if (peer_window == None) {
        peer_window = X11_XCreateWindow(peer, DefaultRootWindow(peer), 0, 0, 1, 1, 0, CopyFromParent, InputOnly, CopyFromParent, 0, NULL);
    }
    drag_text = "next";
    drag_source_quits = false;
    drag_status_count = 0;
    drag_finished_count = 0;

    DragEnter("text/plain;charset=utf-8");
    DragMove();
    GetDropEvents();
    CHECK_INT(drop.begin, 1);
    CHECK_INT(drop.position, 1);
    CHECK_INT(drop.complete, 0);
    CHECK_INT(drag_status_count, 1);
    CHECK(drag_status_accepted);

    DragDrop();
    GetDropEvents();
    CHECK_INT(drop.begin, 0);
    CHECK_INT(drop.data, 1);
    CHECK(SDL_strcmp(drop.text, "next") == 0);
    CHECK_INT(drop.complete, 1);
    CHECK_INT(drag_finished_count, 1);
    CHECK(drag_finished_accepted);
}

static void drag_source_gone_on_enter(void)
{
    const char *names[] = { "application/x-test", "text/uri-list", "text/plain", "UTF8_STRING" };
    Atom types[SDL_arraysize(names)];
    int i;

    StartPeer();
    CreateWindow();

    for (i = 0; i < SDL_arraysize(names); ++i) {
        types[i] = PeerAtom(names[i]);
    }
    X11_XChangeProperty(peer, peer_window, PeerAtom("XdndTypeList"), XA_ATOM, 32, PropModeReplace, (unsigned char *)types, SDL_arraysize(types));
    DragEnterWithList();
    DestroyPeerWindow();
    GetDropEvents();
    CHECK_INT(drop.begin, 0);

    CheckNextDrag();
    SDL_Quit();
}

static void drag_source_gone_on_position(void)
{
    StartPeer();
    CreateWindow();

    DragEnter("text/plain;charset=utf-8");
    DragMove();
    DragDrop();
    DestroyPeerWindow();
    GetDropEvents();
    CHECK_INT(drop.begin, 1);
    CHECK_INT(drop.data, 0);
    CHECK_INT(drop.complete, 1);

    CheckNextDrag();
    SDL_Quit();
}

static void drag_source_gone_on_refusal(void)
{
    StartPeer();
    CreateWindow();

    DragEnter("application/x-test");
    DragMove();
    GetDropEvents();
    CHECK_INT(drag_status_count, 1);
    CHECK(!drag_status_accepted);

    DragDrop();
    DestroyPeerWindow();
    GetDropEvents();
    CHECK_INT(drop.data, 0);
    SDL_Quit();
}

static void drag_source_gone_after_drop(void)
{
    StartPeer();
    CreateWindow();

    drag_text = "dropped text";
    drag_source_quits = true;
    DragEnter("text/plain;charset=utf-8");
    DragMove();
    DragDrop();
    GetDropEvents();
    CHECK(peer_window == None);
    CHECK_INT(drop.begin, 1);
    CHECK_INT(drop.data, 1);
    CHECK(SDL_strcmp(drop.text, "dropped text") == 0);
    CHECK_INT(drop.complete, 1);

    CheckNextDrag();
    SDL_Quit();
}

/* The list has to be an array of atoms, which are 32-bit items */
static void drag_types_with_format_8(void)
{
    Atom types[4];
    int i;

    StartPeer();
    CreateWindow();

    for (i = 0; i < SDL_arraysize(types); ++i) {
        types[i] = PeerAtom("text/plain;charset=utf-8");
    }
    X11_XChangeProperty(peer, peer_window, PeerAtom("XdndTypeList"), XA_ATOM, 8, PropModeReplace, (unsigned char *)types, sizeof(types));
    DragEnterWithList();
    DragMove();
    GetDropEvents();
    CHECK_INT(drag_status_count, 1);
    CHECK(!drag_status_accepted);
    SendDragMessage("XdndLeave", 0, 0, 0, 0);
    GetDropEvents();

    CheckNextDrag();
    SDL_Quit();
}

/* An atom that doesn't exist is skipped, the types around it can still be used */
static void drag_types_that_are_no_atoms(void)
{
    const Atom no_atom = 0x1ffffff0;
    Atom types[3];

    StartPeer();
    CreateWindow();

    types[0] = no_atom;
    types[1] = PeerAtom("text/plain;charset=utf-8");
    types[2] = no_atom;
    X11_XChangeProperty(peer, peer_window, PeerAtom("XdndTypeList"), XA_ATOM, 32, PropModeReplace, (unsigned char *)types, SDL_arraysize(types));
    DragEnterWithList();
    DragMove();
    GetDropEvents();
    CHECK_INT(drag_status_count, 1);
    CHECK(drag_status_accepted);
    SendDragMessage("XdndLeave", 0, 0, 0, 0);
    GetDropEvents();

    SendDragMessage("XdndEnter", XDND_VERSION, (long)types[0], (long)types[1], (long)types[2]);
    DragMove();
    GetDropEvents();
    CHECK_INT(drag_status_count, 2);
    CHECK(drag_status_accepted);
    SendDragMessage("XdndLeave", 0, 0, 0, 0);
    GetDropEvents();

    CheckNextDrag();
    SDL_Quit();
}

static void CheckRefusedDrop(void)
{
    drag_text = NULL;
    drag_finished_count = 0;
    DragEnter("text/plain;charset=utf-8");
    DragMove();
    DragDrop();
    GetDropEvents();
    CHECK_INT(drop.begin, 1);
    CHECK_INT(drop.data, 0);
    CHECK_INT(drop.complete, 1);
    CHECK_INT(drag_finished_count, 1);
    CHECK(!drag_finished_accepted);
}

static void drag_data_refused(void)
{
    StartPeer();
    CreateWindow();
    CheckRefusedDrop();
    CheckNextDrag();
    SDL_Quit();
}

static void drag_data_refused_after_a_drop(void)
{
    StartPeer();
    CreateWindow();
    CheckNextDrag();
    CheckRefusedDrop();
    CheckNextDrag();
    SDL_Quit();
}

/* A source should send XdndLeave in this case, but some just go on */
static void drag_dropped_without_usable_type(void)
{
    StartPeer();
    CreateWindow();

    DragEnter("application/x-test");
    DragMove();
    DragDrop();
    GetDropEvents();
    CHECK_INT(drop.begin, 1);
    CHECK_INT(drop.data, 0);
    CHECK_INT(drop.complete, 1);
    CHECK_INT(drag_finished_count, 1);
    CHECK(!drag_finished_accepted);

    CheckNextDrag();
    SDL_Quit();
}

/* Copies something in the other application */
static void PeerOwnSelection(Atom selection)
{
    X11_XSetSelectionOwner(peer, selection, peer_window, CurrentTime);
    X11_XSync(peer, False);
}

/* The list has to be an array of atoms, which are 32-bit items */
static void clipboard_targets_with_format_8(void)
{
    size_t count = 1;

    StartPeer();
    owner_targets[0] = PeerAtom("text/plain");
    owner_targets[1] = PeerAtom("text/plain;charset=utf-8");
    owner_num_targets = 2;
    owner_targets_format = 8;
    PeerOwnSelection(PeerAtom("CLIPBOARD"));

    /* SDL asks for the types when it starts */
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_PumpEvents();
    SDL_free(SDL_GetClipboardMimeTypes(&count));
    CHECK_INT(count, 0);
    SDL_Quit();
}

/* An atom that doesn't exist is skipped, the types around it can still be used */
static void clipboard_targets_that_are_no_atoms(void)
{
    const Atom no_atom = 0x1ffffff0;
    char **types;
    size_t count = 0;

    StartPeer();
    owner_targets[0] = no_atom;
    owner_targets[1] = PeerAtom("text/plain");
    owner_targets[2] = no_atom;
    owner_targets[3] = PeerAtom("text/plain;charset=utf-8");
    owner_num_targets = 4;
    PeerOwnSelection(PeerAtom("CLIPBOARD"));

    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_PumpEvents();
    types = SDL_GetClipboardMimeTypes(&count);
    CHECK_INT(count, 2);
    REQUIRE(types && count == 2);
    CHECK(SDL_strcmp(types[0], "text/plain") == 0);
    CHECK(SDL_strcmp(types[1], "text/plain;charset=utf-8") == 0);
    CHECK(types[2] == NULL);
    SDL_free(types);
    SDL_Quit();
}

/* Asks SDL for what it has copied. The answer is in a property of the peer window. */
static void PeerPaste(Atom selection, const char *target)
{
    paste_count = 0;
    paste_property = None;
    X11_XDeleteProperty(peer, peer_window, PeerAtom("PASTED"));
    X11_XConvertSelection(peer, selection, PeerAtom(target), PeerAtom("PASTED"), peer_window, CurrentTime);
    X11_XSync(peer, False);
    SDL_PumpEvents();
}

static char *GetPastedText(void)
{
    Atom type;
    int format;
    unsigned long count, bytes_left;
    unsigned char *data = NULL;
    char *text = NULL;

    if (paste_property != None &&
        X11_XGetWindowProperty(peer, peer_window, paste_property, 0, 1000, False, AnyPropertyType,
                               &type, &format, &count, &bytes_left, &data) == Success) {
        text = SDL_strdup((const char *)data);
        X11_XFree(data);
    }
    return text;
}

static void clipboard_targets_out_of_memory(void)
{
    int refused = 0;
    int i;
    bool failed = true;

    StartPeer();
    CreateWindow();
    CHECK(SDL_SetClipboardText("text"));
    SDL_PumpEvents();

    for (i = 0; failed; ++i) {
        REQUIRE(i < 100);
        FailAllocation(i);
        PeerPaste(PeerAtom("CLIPBOARD"), "TARGETS");
        failed = RestoreAllocations();
        CHECK_INT(paste_count, 1);
        if (paste_property == None) {
            ++refused;
        }
    }
    CHECK_INT(refused, 1);
    CHECK(paste_property == PeerAtom("PASTED"));
    SDL_Quit();
}

static void CheckText(const char *what, char *text, const char *expected, int line)
{
    if (!text || SDL_strcmp(text, expected) != 0) {
        ++regression_failures;
        printf("%s:%d: %s is \"%s\", expected \"%s\"\n", __FILE__, line, what, text ? text : "(null)", expected);
        fflush(stdout);
    }
    SDL_free(text);
}

#define CHECK_CLIPBOARD(expected) CheckText("the clipboard", SDL_GetClipboardText(), expected, __LINE__)
#define CHECK_PRIMARY(expected)   CheckText("the primary selection", SDL_GetPrimarySelectionText(), expected, __LINE__)

/* The peer has text in both selections and SDL starts */
static void StartWithText(const char *text)
{
    StartPeer();
    owner_text = text;
    owner_targets[0] = PeerAtom("UTF8_STRING");
    owner_num_targets = 1;
    PeerOwnSelection(PeerAtom("CLIPBOARD"));
    PeerOwnSelection(XA_PRIMARY);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_PumpEvents();
}

static void clipboard_refused_after_paste(void)
{
    StartWithText("first");
    CHECK_CLIPBOARD("first");

    owner_text = NULL;
    CHECK_CLIPBOARD("");
    CHECK(!SDL_HasClipboardText());
    CHECK_PRIMARY("");
    CHECK(!SDL_HasPrimarySelectionText());

    owner_text = "second";
    CHECK_PRIMARY("second");
    CHECK_CLIPBOARD("second");

    /* If SDL doesn't take this for an answer, it takes the selection away from the owner after a second */
    owner_text = NULL;
    owner_omits_target = true;
    CHECK_CLIPBOARD("");
    CHECK_PRIMARY("");
    CHECK(X11_XGetSelectionOwner(peer, PeerAtom("CLIPBOARD")) == peer_window);
    CHECK(X11_XGetSelectionOwner(peer, XA_PRIMARY) == peer_window);
    SDL_Quit();
}

static void clipboard_unanswered_after_paste(void)
{
    StartWithText("first");
    CHECK_PRIMARY("first");

    /* SDL gives up after a second */
    owner_silent = true;
    CHECK_PRIMARY("");
    SDL_Quit();
}

#define CHECK_PASTED(expected) CheckText("the text that the peer got", GetPastedText(), expected, __LINE__)

/* The other application copies something, and SDL does too before it looks for events. The last one wins. */
static void clipboard_set_before_loss_is_noticed(void)
{
    const char *type = "UTF8_STRING";

    StartPeer();
    CreateWindow();
    CHECK(SDL_SetClipboardText("one"));
    SDL_PumpEvents();
    PeerOwnSelection(PeerAtom("CLIPBOARD"));
    CHECK(SDL_SetClipboardText("two"));
    SDL_PumpEvents();
    CHECK_CLIPBOARD("two");
    PeerPaste(PeerAtom("CLIPBOARD"), type);
    CHECK_PASTED("two");

    /* This time it isn't taken back */
    PeerOwnSelection(PeerAtom("CLIPBOARD"));
    SDL_PumpEvents();
    CHECK_CLIPBOARD("");
    SDL_Quit();
}

static void primary_selection_set_before_loss_is_noticed(void)
{
    const char *type = "UTF8_STRING";

    StartPeer();
    CreateWindow();
    owner_text = "theirs";
    CHECK(SDL_SetPrimarySelectionText("one"));
    SDL_PumpEvents();
    PeerOwnSelection(XA_PRIMARY);
    CHECK(SDL_SetPrimarySelectionText("two"));
    SDL_PumpEvents();
    CHECK_PRIMARY("two");
    PeerPaste(XA_PRIMARY, type);
    CHECK_PASTED("two");

    PeerOwnSelection(XA_PRIMARY);
    SDL_PumpEvents();
    CHECK_PRIMARY("theirs");
    SDL_Quit();
}

/* SDL asks for the types on the clipboard when it starts. The answer comes after the application has set its own data. */
static void clipboard_set_before_targets_arrive(void)
{
    owner_holds_targets = true;
    StartWithText("theirs");
    REQUIRE(held_request.type == SelectionRequest);
    CHECK(SDL_SetClipboardText("ours"));
    SDL_PumpEvents();

    owner_holds_targets = false;
    AnswerRequest(&held_request);
    SDL_PumpEvents();
    CHECK_CLIPBOARD("ours");
    PeerPaste(PeerAtom("CLIPBOARD"), "UTF8_STRING");
    CHECK_PASTED("ours");
    SDL_Quit();
}

/* SDL waits for the primary selection and first gets the answer to the request for the types on the clipboard */
static void primary_selection_after_late_targets(void)
{
    owner_holds_targets = true;
    StartWithText("theirs");
    REQUIRE(held_request.type == SelectionRequest);
    CHECK_PRIMARY("theirs");
    CHECK(!owner_holds_targets);
    CHECK_CLIPBOARD("theirs");
    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    /* The same with an owner that can't tell its types and refuses */
    owner_num_targets = 0;
    owner_holds_targets = true;
    SDL_zero(held_request);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_VIDEO));
    SDL_PumpEvents();
    REQUIRE(held_request.type == SelectionRequest);
    CHECK_PRIMARY("theirs");
    CHECK(!owner_holds_targets);
    SDL_Quit();
}

/* SDL waits for the primary selection and first gets the text on the clipboard, for which it has stopped waiting */
static void primary_selection_after_late_clipboard(void)
{
    StartWithText("primary");
    owner_clipboard_text = "clipboard";
    owner_silent = true;
    CHECK_CLIPBOARD("");
    REQUIRE(held_request.selection == PeerAtom("CLIPBOARD"));

    owner_silent = false;
    owner_holds_targets = true;
    CHECK_PRIMARY("primary");
    CHECK(!owner_holds_targets);
    SDL_Quit();
}

/* The text that the input method has for the next lookup */
static const char *committed_text;

static int FakeUtf8LookupString(XIC ic, XKeyPressedEvent *event, char *buffer, int size, KeySym *keysym, Status *status)
{
    const int length = committed_text ? (int)SDL_strlen(committed_text) : 0;

    if (length > size) {
        *status = XBufferOverflow;
        return length;
    }
    *status = length ? XLookupChars : XLookupNone;
    if (length) {
        SDL_memcpy(buffer, committed_text, length);
        committed_text = NULL;
    }
    return length;
}

static void long_text_from_input_method(void)
{
    /* The number of characters with three bytes. 21 of them fit into the buffer that SDL tries first. */
    const int lengths[] = { 1, 21, 22, 1000 };
    const char *character = "\xE3\x81\x82";
    char text[3001];
    XEvent xevent;
    XIC ic;
    int i, j;

    StartPeer();
    CreateWindow();
    SDL_SetKeyboardFocus(window);
    REQUIRE(SDL_StartTextInput(window));
    X11_Xutf8LookupString = FakeUtf8LookupString;

    for (i = 0; i < SDL_arraysize(lengths); ++i) {
        SDL_Event event;
        int count = 0;

        text[0] = '\0';
        for (j = 0; j < lengths[i]; ++j) {
            SDL_memcpy(&text[j * 3], character, 4);
        }

        /* An input method commits text with a key press that has no key */
        SDL_zero(xevent);
        xevent.xkey.type = KeyPress;
        xevent.xkey.display = window->internal->videodata->display;
        xevent.xkey.window = xwindow;
        committed_text = text;
        ic = window->internal->ic;
        window->internal->ic = (XIC)&committed_text;
        X11_HandleKeyEvent(SDL_GetVideoDevice(), window->internal, SDL_DEFAULT_KEYBOARD_ID, &xevent);
        window->internal->ic = ic;
        CHECK(committed_text == NULL);

        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_TEXT_INPUT) {
                ++count;
                CHECK(SDL_strcmp(event.text.text, text) == 0);
            }
        }
        CHECK_INT(count, 1);
    }
    SDL_Quit();
}

/* The properties that a window manager sets consist of 32-bit items */
static void window_state_with_format_8(void)
{
    const unsigned char bytes[] = { IconicState };
    const long state[] = { IconicState, None };
    Atom WM_STATE;

    StartPeer();
    CreateWindow();
    WM_STATE = PeerAtom("WM_STATE");

    X11_XChangeProperty(peer, xwindow, WM_STATE, WM_STATE, 8, PropModeReplace, bytes, SDL_arraysize(bytes));
    SDL_PumpEvents();
    CHECK(!(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED));

    X11_XChangeProperty(peer, xwindow, WM_STATE, WM_STATE, 32, PropModeReplace, (const unsigned char *)state, SDL_arraysize(state));
    SDL_PumpEvents();
    CHECK(SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED);
    SDL_Quit();
}

static void frame_extents_with_format_8(void)
{
    const unsigned char bytes[] = { 1, 2, 3, 4 };
    const long extents[] = { 5, 6, 7, 8 };
    Atom _NET_FRAME_EXTENTS;

    StartPeer();
    CreateWindow();
    _NET_FRAME_EXTENTS = PeerAtom("_NET_FRAME_EXTENTS");

    X11_XChangeProperty(peer, xwindow, _NET_FRAME_EXTENTS, XA_CARDINAL, 8, PropModeReplace, bytes, SDL_arraysize(bytes));
    SDL_PumpEvents();
    CHECK_INT(window->internal->border_left, 0);
    CHECK_INT(window->internal->border_right, 0);
    CHECK_INT(window->internal->border_top, 0);
    CHECK_INT(window->internal->border_bottom, 0);

    X11_XChangeProperty(peer, xwindow, _NET_FRAME_EXTENTS, XA_CARDINAL, 32, PropModeReplace, (const unsigned char *)extents, SDL_arraysize(extents));
    SDL_PumpEvents();
    CHECK_INT(window->internal->border_left, 5);
    CHECK_INT(window->internal->border_right, 6);
    CHECK_INT(window->internal->border_top, 7);
    CHECK_INT(window->internal->border_bottom, 8);
    SDL_Quit();
}

static void window_manager_check_with_format_8(void)
{
    Uint32 bytes;
    Atom _NET_SUPPORTING_WM_CHECK;
    Window root;

    StartPeer();
    root = DefaultRootWindow(peer);
    _NET_SUPPORTING_WM_CHECK = PeerAtom("_NET_SUPPORTING_WM_CHECK");

    /* The window manager has a window that this property points to, on the root window and on that window itself */
    bytes = (Uint32)peer_window;
    X11_XChangeProperty(peer, root, _NET_SUPPORTING_WM_CHECK, XA_WINDOW, 8, PropModeReplace, (const unsigned char *)&bytes, sizeof(bytes));
    X11_XChangeProperty(peer, peer_window, _NET_SUPPORTING_WM_CHECK, XA_WINDOW, 8, PropModeReplace, (const unsigned char *)&bytes, sizeof(bytes));
    X11_XSync(peer, False);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_VIDEO));
    CHECK(!SDL_GetVideoDevice()->internal->net_wm);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    X11_XChangeProperty(peer, root, _NET_SUPPORTING_WM_CHECK, XA_WINDOW, 32, PropModeReplace, (const unsigned char *)&peer_window, 1);
    X11_XSync(peer, False);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_VIDEO));
    CHECK(!SDL_GetVideoDevice()->internal->net_wm);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    X11_XChangeProperty(peer, peer_window, _NET_SUPPORTING_WM_CHECK, XA_WINDOW, 32, PropModeReplace, (const unsigned char *)&peer_window, 1);
    X11_XSync(peer, False);
    REQUIRE(SDL_InitSubSystem(SDL_INIT_VIDEO));
    CHECK(SDL_GetVideoDevice()->internal->net_wm);
    SDL_Quit();

    X11_XDeleteProperty(peer, root, _NET_SUPPORTING_WM_CHECK);
    X11_XSync(peer, False);
}

/* Changes what a key has without and with Shift */
static void SetKeySyms(int keycode, KeySym keysym, KeySym shifted_keysym)
{
    KeySym keysyms[2];

    keysyms[0] = keysym;
    keysyms[1] = shifted_keysym;
#ifdef SDL_VIDEO_DRIVER_X11_DYNAMIC
    {
        typedef int (*ChangeKeyboardMappingFunc)(Display *, int, int, KeySym *, int);
        SDL_SharedObject *lib = SDL_LoadObject(SDL_VIDEO_DRIVER_X11_DYNAMIC);
        ChangeKeyboardMappingFunc func = (ChangeKeyboardMappingFunc)SDL_LoadFunction(lib, "XChangeKeyboardMapping");
        REQUIRE(func != NULL);
        func(peer, keycode, 2, keysyms, 1);
        SDL_UnloadObject(lib);
    }
#else
    XChangeKeyboardMapping(peer, keycode, 2, keysyms, 1);
#endif
    X11_XSync(peer, False);
}

#ifdef SDL_VIDEO_DRIVER_X11_HAS_XKBLIB
static Bool NoXkbQueryExtension(Display *display, int *opcode, int *event, int *error, int *major, int *minor)
{
    return False;
}
#endif

static SDL_DYNX11FN_XGetKeyboardMapping real_XGetKeyboardMapping;

/* Empty keys behind the ones that have been asked for make the result the same every time if SDL reads too far. */
static KeySym *PaddedGetKeyboardMapping(Display *display, KeyCode first, int count, int *keysyms_per_keycode)
{
    KeySym *keysyms = real_XGetKeyboardMapping(display, first, count, keysyms_per_keycode);
    KeySym *padded;

    REQUIRE(keysyms != NULL);
    padded = (KeySym *)calloc((size_t)(count + 1) * *keysyms_per_keycode, sizeof(KeySym));
    REQUIRE(padded != NULL);
    memcpy(padded, keysyms, (size_t)count * *keysyms_per_keycode * sizeof(KeySym));
    X11_XFree(keysyms);
    return padded;
}

static void last_keycode_without_xkb(void)
{
    int min_keycode, max_keycode;

    StartPeer();
#ifdef SDL_VIDEO_DRIVER_X11_HAS_XKBLIB
    X11_XkbQueryExtension = NoXkbQueryExtension;
#endif
    real_XGetKeyboardMapping = X11_XGetKeyboardMapping;
    X11_XGetKeyboardMapping = PaddedGetKeyboardMapping;

    X11_XDisplayKeycodes(peer, &min_keycode, &max_keycode);
    SetKeySyms(max_keycode - 1, XK_F19, NoSymbol);
    SetKeySyms(max_keycode, XK_F20, NoSymbol);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CHECK_INT(SDL_GetVideoDevice()->internal->keyboard.key_layout[max_keycode - 1], SDL_SCANCODE_F19);
    CHECK_INT(SDL_GetVideoDevice()->internal->keyboard.key_layout[max_keycode], SDL_SCANCODE_F20);

    /* The keys have other symbols in the new layout */
    SetKeySyms(max_keycode - 1, XK_a, NoSymbol);
    SetKeySyms(max_keycode, XK_b, NoSymbol);
    SDL_PumpEvents();
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_F19, SDL_KMOD_NONE, false), SDLK_A);
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_F20, SDL_KMOD_NONE, false), SDLK_B);
    SDL_Quit();

    SetKeySyms(max_keycode - 1, NoSymbol, NoSymbol);
    SetKeySyms(max_keycode, NoSymbol, NoSymbol);
}

static void last_keycode_with_xkb(void)
{
    int min_keycode, max_keycode;

    StartPeer();
    X11_XDisplayKeycodes(peer, &min_keycode, &max_keycode);
    SetKeySyms(max_keycode - 1, XK_F19, XK_a);
    SetKeySyms(max_keycode, XK_F20, XK_b);
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    if (!SDL_GetVideoDevice()->internal->keyboard.xkb_enabled) {
        SKIP("the X server has no XKB extension");
    }
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_F19, SDL_KMOD_NONE, false), SDLK_F19);
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_F19, SDL_KMOD_LSHIFT, false), SDLK_A);
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_F20, SDL_KMOD_NONE, false), SDLK_F20);
    CHECK_INT(SDL_GetKeyFromScancode(SDL_SCANCODE_F20, SDL_KMOD_LSHIFT, false), SDLK_B);
    SDL_Quit();

    SetKeySyms(max_keycode - 1, NoSymbol, NoSymbol);
    SetKeySyms(max_keycode, NoSymbol, NoSymbol);
}

/* Creates a window with the focus of the X server. SDL sees a window manager, so it doesn't move the focus by itself. */
static void CreateFocusedWindow(void)
{
    const Atom _NET_SUPPORTING_WM_CHECK = PeerAtom("_NET_SUPPORTING_WM_CHECK");

    X11_XChangeProperty(peer, DefaultRootWindow(peer), _NET_SUPPORTING_WM_CHECK, XA_WINDOW, 32, PropModeReplace, (const unsigned char *)&peer_window, 1);
    X11_XChangeProperty(peer, peer_window, _NET_SUPPORTING_WM_CHECK, XA_WINDOW, 32, PropModeReplace, (const unsigned char *)&peer_window, 1);
    X11_XSync(peer, False);
    CreateWindow();
    CHECK(SDL_GetVideoDevice()->internal->net_wm);
    X11_XSetInputFocus(peer, xwindow, RevertToNone, CurrentTime);
    X11_XSync(peer, False);
    SDL_PumpEvents();
    X11_XDeleteProperty(peer, DefaultRootWindow(peer), _NET_SUPPORTING_WM_CHECK);
}

/* The X server sends the events of a key to the toplevel window, because popup windows don't get its focus. */
static void PressKey(int keycode)
{
    XEvent xevent;
    int i;

    for (i = 0; i < 2; ++i) {
        SDL_zero(xevent);
        xevent.xkey.type = i ? KeyRelease : KeyPress;
        xevent.xkey.window = xwindow;
        xevent.xkey.root = DefaultRootWindow(peer);
        xevent.xkey.same_screen = True;
        xevent.xkey.keycode = (unsigned int)keycode;
        X11_XSendEvent(peer, InputFocus, True, i ? KeyReleaseMask : KeyPressMask, &xevent);
    }
    X11_XSync(peer, False);
    SDL_PumpEvents();
}

/* Presses a key, and checks that the window with the keyboard focus gets the text, or no text if it is NULL. */
static void CheckKey(int keycode, SDL_Window *focus, const char *text, int line)
{
    const int failures = regression_failures;
    SDL_Event event;
    int texts = 0;

    CHECK(SDL_GetKeyboardFocus() == focus);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    PressKey(keycode);
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_KEY_DOWN) {
            CHECK_INT(event.key.windowID, SDL_GetWindowID(focus));
        } else if (event.type == SDL_EVENT_TEXT_INPUT) {
            ++texts;
            CHECK_INT(event.text.windowID, SDL_GetWindowID(focus));
            CHECK(text && SDL_strcmp(event.text.text, text) == 0);
        }
    }
    CHECK_INT(texts, text ? 1 : 0);
    if (regression_failures != failures) {
        printf("  with the key pressed in line %d\n", line);
    }
}

/* The toplevel parent gets the keys for a popup menu that has the keyboard focus */
static void text_input_in_popup_menu(void)
{
    SDL_Window *menu, *submenu;
    int min_keycode, keycode;

    StartPeer();
    X11_XDisplayKeycodes(peer, &min_keycode, &keycode);
    SetKeySyms(keycode, XK_a, NoSymbol);
    CreateFocusedWindow();
    CheckKey(keycode, window, NULL, __LINE__);

    menu = SDL_CreatePopupWindow(window, 10, 10, 100, 100, SDL_WINDOW_POPUP_MENU);
    REQUIRE(menu != NULL);
    CheckKey(keycode, menu, NULL, __LINE__);
    CHECK(SDL_StartTextInput(menu));
    CheckKey(keycode, menu, "a", __LINE__);

    submenu = SDL_CreatePopupWindow(menu, 10, 10, 50, 50, SDL_WINDOW_POPUP_MENU);
    REQUIRE(submenu != NULL);
    CheckKey(keycode, submenu, NULL, __LINE__);
    CHECK(SDL_StartTextInput(submenu));
    CheckKey(keycode, submenu, "a", __LINE__);
    CHECK(SDL_StopTextInput(submenu));
    CheckKey(keycode, submenu, NULL, __LINE__);

    /* Its parents get the focus back, and only one of them wants text */
    CHECK(SDL_HideWindow(submenu));
    CheckKey(keycode, menu, "a", __LINE__);
    CHECK(SDL_HideWindow(menu));
    CheckKey(keycode, window, NULL, __LINE__);
    CHECK(SDL_StartTextInput(window));
    CheckKey(keycode, window, "a", __LINE__);

    /* The menu wants no text, although its parent does */
    CHECK(SDL_StopTextInput(menu));
    CHECK(SDL_ShowWindow(menu));
    CheckKey(keycode, menu, NULL, __LINE__);

    SDL_Quit();
    SetKeySyms(keycode, NoSymbol, NoSymbol);
}

/* An accent that was typed before the text input has stopped doesn't belong to the next text. */
static void dead_key_in_popup_menu(void)
{
    static const char e_acute[] = "\xC3\xA9";
    SDL_Window *menu;
    SDL_Window *windows[2];
    SDL_Event event;
    int min_keycode, keycode;
    int i;

    SDL_setenv_unsafe("LC_ALL", "C.UTF-8", 1);
    StartPeer();
    X11_XDisplayKeycodes(peer, &min_keycode, &keycode);
    SetKeySyms(keycode, XK_e, NoSymbol);
    SetKeySyms(keycode - 1, XK_dead_acute, NoSymbol);
    CreateFocusedWindow();

    CHECK(SDL_StartTextInput(window));
    PressKey(keycode - 1);
    PressKey(keycode);
    if (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_TEXT_INPUT, SDL_EVENT_TEXT_INPUT) != 1 || SDL_strcmp(event.text.text, e_acute) != 0) {
        SKIP("the X11 libraries have no data for dead keys");
    }
    CHECK(SDL_StopTextInput(window));

    menu = SDL_CreatePopupWindow(window, 10, 10, 100, 100, SDL_WINDOW_POPUP_MENU);
    REQUIRE(menu != NULL);
    CHECK(SDL_HideWindow(menu));
    windows[0] = window;
    windows[1] = menu;

    for (i = 0; i < 2; ++i) {
        CHECK(SDL_ShowWindow(windows[i]));
        CHECK(SDL_StartTextInput(windows[i]));
        CheckKey(keycode, windows[i], "e", __LINE__);
        PressKey(keycode - 1);
        CheckKey(keycode, windows[i], e_acute, __LINE__);
        PressKey(keycode - 1);
        CHECK(SDL_StopTextInput(windows[i]));
        CHECK(SDL_StartTextInput(windows[i]));
        CheckKey(keycode, windows[i], "e", __LINE__);
        CHECK(SDL_StopTextInput(windows[i]));
    }

    /* It's a key like any other for a menu that wants no text, although its parent does */
    CHECK(SDL_StartTextInput(window));
    CHECK(SDL_GetKeyboardFocus() == menu);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    PressKey(keycode - 1);
    CHECK(SDL_HasEvent(SDL_EVENT_KEY_DOWN));

    SDL_Quit();
    SetKeySyms(keycode, NoSymbol, NoSymbol);
    SetKeySyms(keycode - 1, NoSymbol, NoSymbol);
}

static SDL_AtomicInt allocations;

static void *SDLCALL CountingMalloc(size_t size)
{
    SDL_AddAtomicInt(&allocations, 1);
    return malloc(size);
}

static void *SDLCALL CountingCalloc(size_t nmemb, size_t size)
{
    SDL_AddAtomicInt(&allocations, 1);
    return calloc(nmemb, size);
}

static void *SDLCALL CountingRealloc(void *mem, size_t size)
{
    if (!mem) {
        SDL_AddAtomicInt(&allocations, 1);
    }
    return realloc(mem, size);
}

static void SDLCALL CountingFree(void *mem)
{
    if (mem) {
        SDL_AddAtomicInt(&allocations, -1);
    }
    free(mem);
}

/* Whatever fails when the layout changes, nothing is left of it after the next change. */
static void keymap_out_of_memory(void)
{
    SDL_VideoDevice *device;
    int expected;
    int i;
    bool failed = true;

    REQUIRE(SDL_SetMemoryFunctions(CountingMalloc, CountingCalloc, CountingRealloc, CountingFree));
    StartPeer();
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    device = SDL_GetVideoDevice();
    if (!device->internal->keyboard.xkb_enabled) {
        SKIP("the X server has no XKB extension");
    }
    SDL_SetError("The buffer for this message is allocated once");
    X11_UpdateKeymap(device, false);
    expected = SDL_GetAtomicInt(&allocations);

    for (i = 0; failed; ++i) {
        REQUIRE(i < 10000);
        FailAllocation(i);
        X11_UpdateKeymap(device, false);
        failed = RestoreAllocations();
        X11_UpdateKeymap(device, false);
        CHECK_INT(SDL_GetAtomicInt(&allocations), expected);
    }
    CHECK(device->internal->keyboard.xkb.keymaps[0] != NULL);
    SDL_Quit();
}

static SDL_DYNX11FN_XQueryTree real_XQueryTree;
static SDL_DYNX11FN_XFree real_XFree;
static Window *child_list;              /* what XQueryTree has returned last */
static int child_lists;
static int freed_child_lists;

static int CountingQueryTree(Display *display, Window w, Window *root, Window *parent, Window **children, unsigned int *count)
{
    const int result = real_XQueryTree(display, w, root, parent, children, count);

    if (result && *children) {
        ++child_lists;
        child_list = *children;
    }
    return result;
}

static int CountingFreeX(void *data)
{
    if (data && data == child_list) {
        ++freed_child_lists;
        child_list = NULL;
    }
    return real_XFree(data);
}

/* An application can show another library's window inside its own */
static void move_window_with_child_windows(void)
{
    int i;

    StartPeer();
    CreateWindow();
    X11_XCreateWindow(peer, xwindow, 0, 0, 10, 10, 0, CopyFromParent, InputOnly, CopyFromParent, 0, NULL);
    X11_XSync(peer, False);

    real_XQueryTree = X11_XQueryTree;
    X11_XQueryTree = CountingQueryTree;
    real_XFree = X11_XFree;
    X11_XFree = CountingFreeX;
    for (i = 1; i <= 3; ++i) {
        int x = 0, y = 0;
        X11_XMoveWindow(peer, xwindow, 10 * i, 20 * i);
        SDL_PumpEvents();
        CHECK(SDL_GetWindowPosition(window, &x, &y));
        CHECK_INT(x, 10 * i);
        CHECK_INT(y, 20 * i);
    }
    CHECK(child_lists > 0);
    CHECK_INT(freed_child_lists, child_lists);
    SDL_Quit();
}

typedef struct
{
    const char *name;
    Sint32 value;
} XSetting;

/* Makes the peer the XSETTINGS manager, like the settings daemon of a desktop */
static void PublishSettings(const XSetting *settings, int count)
{
    Uint8 data[256];
    const Uint32 header[] = { 0, (Uint32)count };   /* the serial number and the number of settings */
    const Uint32 last_change = 0;
    size_t size = 4;
    int i;

    SDL_zeroa(data);
    data[0] = (SDL_BYTEORDER == SDL_LIL_ENDIAN) ? LSBFirst : MSBFirst;
    SDL_memcpy(&data[size], header, sizeof(header));
    size += sizeof(header);
    for (i = 0; i < count; ++i) {
        const Uint16 length = (Uint16)SDL_strlen(settings[i].name);

        REQUIRE(size + 4 + length + 3 + 8 <= sizeof(data));
        size += 2;      /* type 0 is an integer */
        SDL_memcpy(&data[size], &length, 2);
        size += 2;
        SDL_memcpy(&data[size], settings[i].name, length);
        size += (length + 3) & ~3;
        SDL_memcpy(&data[size], &last_change, 4);
        size += 4;
        SDL_memcpy(&data[size], &settings[i].value, 4);
        size += 4;
    }
    X11_XChangeProperty(peer, peer_window, PeerAtom("_XSETTINGS_SETTINGS"), PeerAtom("_XSETTINGS_SETTINGS"), 8, PropModeReplace, data, (int)size);
    if (X11_XGetSelectionOwner(peer, PeerAtom("_XSETTINGS_S0")) != peer_window) {
        PeerOwnSelection(PeerAtom("_XSETTINGS_S0"));
    }
    X11_XSync(peer, False);
}

/* The unit of this setting is 1/1024 dots per inch, and 96 dots per inch are a scale of 100 percent. */
#define XFT_DPI(percent) { "Xft/DPI", 96 * 1024 * (percent) / 100 }

static int GetScalePercent(void)
{
    return (int)SDL_roundf(SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay()) * 100.0f);
}

static void content_scale_from_xsettings(void)
{
    const XSetting at_startup[] = { { "Net/DoubleClickTime", 400 }, XFT_DPI(200) };
    const XSetting later[] = { { "Net/DoubleClickTime", 400 }, XFT_DPI(300) };

    StartPeer();
    PublishSettings(at_startup, SDL_arraysize(at_startup));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    CHECK_INT(GetScalePercent(), 200);
    SDL_PumpEvents();
    CHECK(!SDL_HasEvent(SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED));

    PublishSettings(later, SDL_arraysize(later));
    SDL_PumpEvents();
    CHECK_INT(GetScalePercent(), 300);
    CHECK(SDL_HasEvent(SDL_EVENT_DISPLAY_CONTENT_SCALE_CHANGED));
    SDL_Quit();
}

static void xsettings_added_and_removed_together(void)
{
    const XSetting dpi[] = { XFT_DPI(300) };
    const XSetting before_dpi[] = { { "Gtk/CanChangeAccels", 1 } };
    const XSetting after_dpi[] = { { "Xft/Hinting", 1 } };
    const XSetting between[] = { { "Gtk/CanChangeAccels", 1 }, XFT_DPI(200), { "Xft/Hinting", 1 } };

    StartPeer();
    PublishSettings(dpi, SDL_arraysize(dpi));
    REQUIRE(SDL_Init(SDL_INIT_VIDEO));
    SDL_PumpEvents();

    PublishSettings(before_dpi, SDL_arraysize(before_dpi));
    SDL_PumpEvents();
    CHECK_INT(GetScalePercent(), 100);
    PublishSettings(dpi, SDL_arraysize(dpi));
    SDL_PumpEvents();
    CHECK_INT(GetScalePercent(), 300);

    PublishSettings(after_dpi, SDL_arraysize(after_dpi));
    SDL_PumpEvents();
    CHECK_INT(GetScalePercent(), 100);
    PublishSettings(dpi, SDL_arraysize(dpi));
    SDL_PumpEvents();
    CHECK_INT(GetScalePercent(), 300);

    PublishSettings(between, SDL_arraysize(between));
    SDL_PumpEvents();
    CHECK_INT(GetScalePercent(), 200);
    SDL_Quit();
}

static const RegressionCase cases[] = {
    { "drag_source_gone_on_enter", drag_source_gone_on_enter },
    { "drag_source_gone_on_position", drag_source_gone_on_position },
    { "drag_source_gone_on_refusal", drag_source_gone_on_refusal },
    { "drag_source_gone_after_drop", drag_source_gone_after_drop },
    { "drag_types_with_format_8", drag_types_with_format_8 },
    { "drag_types_that_are_no_atoms", drag_types_that_are_no_atoms },
    { "drag_data_refused", drag_data_refused },
    { "drag_data_refused_after_a_drop", drag_data_refused_after_a_drop },
    { "drag_dropped_without_usable_type", drag_dropped_without_usable_type },
    { "clipboard_targets_with_format_8", clipboard_targets_with_format_8 },
    { "clipboard_targets_that_are_no_atoms", clipboard_targets_that_are_no_atoms },
    { "clipboard_targets_out_of_memory", clipboard_targets_out_of_memory },
    { "clipboard_refused_after_paste", clipboard_refused_after_paste },
    { "clipboard_unanswered_after_paste", clipboard_unanswered_after_paste },
    { "clipboard_set_before_loss_is_noticed", clipboard_set_before_loss_is_noticed },
    { "primary_selection_set_before_loss_is_noticed", primary_selection_set_before_loss_is_noticed },
    { "clipboard_set_before_targets_arrive", clipboard_set_before_targets_arrive },
    { "primary_selection_after_late_targets", primary_selection_after_late_targets },
    { "primary_selection_after_late_clipboard", primary_selection_after_late_clipboard },
    { "long_text_from_input_method", long_text_from_input_method },
    { "window_state_with_format_8", window_state_with_format_8 },
    { "frame_extents_with_format_8", frame_extents_with_format_8 },
    { "window_manager_check_with_format_8", window_manager_check_with_format_8 },
    { "last_keycode_without_xkb", last_keycode_without_xkb },
    { "last_keycode_with_xkb", last_keycode_with_xkb },
    { "text_input_in_popup_menu", text_input_in_popup_menu },
    { "dead_key_in_popup_menu", dead_key_in_popup_menu },
    { "keymap_out_of_memory", keymap_out_of_memory },
    { "move_window_with_child_windows", move_window_with_child_windows },
    { "content_scale_from_xsettings", content_scale_from_xsettings },
    { "xsettings_added_and_removed_together", xsettings_added_and_removed_together },
    { NULL, NULL }
};

int main(int argc, char *argv[])
{
    return RunRegressionCases(argc, argv, cases);
}
