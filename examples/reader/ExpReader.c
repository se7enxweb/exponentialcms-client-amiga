/*
 * ExpReader - a tiny Intuition reader for an Exponential installation.
 *
 *   ExpReader <url> [location]        (Shell; location defaults to 2, the content root)
 *
 * A window lists the children of the location; choosing one opens a second window with its title and text (its
 * string and rich text fields, wrapped to the window). Choosing an item that has children of its own lists those;
 * the Backspace key goes back up. GadTools only, so it runs from AmigaOS 3.0 on, and on AmigaOS 4, MorphOS and AROS.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include <exec/lists.h>
#include <exec/nodes.h>
#include <intuition/intuition.h>
#include <libraries/gadtools.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>

#include "exponential/exp_client.h"

static const char version_tag[] = "$VER: ExpReader " EXP_CLIENT_VERSION " (17.12.2026)";
static const char stack_cookie[] = "$STACK:65536";
#if defined(__mc68000__) && !defined(__AROS__)
unsigned long __stack = 65536;
#endif

#ifdef __amigaos4__
#define EXP_INTUITION_BASE struct Library   /* the AmigaOS 4 SDK declares it so */
#else
#define EXP_INTUITION_BASE struct IntuitionBase
#endif
EXP_INTUITION_BASE *IntuitionBase = NULL;
struct Library *GadToolsBase = NULL;
#ifdef __amigaos4__
struct IntuitionIFace *IIntuition = NULL;
struct GadToolsIFace *IGadTools = NULL;
#endif

#define LIST_WIDTH 360
#define LIST_HEIGHT 180
#define TEXT_WIDTH 480
#define TEXT_HEIGHT 220
#define WRAP 72
#define MAX_LINES 400

/* A listview: an exec List of nodes whose names live in one block. */
typedef struct {
    struct List list;
    struct Node *nodes;
    char *text;
    long count;
} Lines;

typedef struct {
    struct Window *win;
    struct Gadget *glist;
    struct Gadget *view;
} View;

static struct Screen *screen = NULL;
static APTR visual = NULL;

static void lines_init(Lines *l)
{
    l->list.lh_Head = (struct Node *) &l->list.lh_Tail;
    l->list.lh_Tail = NULL;
    l->list.lh_TailPred = (struct Node *) &l->list.lh_Head;
    l->nodes = NULL;
    l->text = NULL;
    l->count = 0;
}

static void lines_free(Lines *l)
{
    free(l->nodes);
    free(l->text);
    lines_init(l);
}

/* Fills l with up to max lines of at most width characters each, from text in ISO-8859-1. */
static void lines_set(Lines *l, char *const *texts, long n, long width)
{
    long i, total = 0, count = 0, len, cut;
    const char *t;
    char *p;

    lines_free(l);
    for (i = 0; i < n; i++) {
        total += (long) strlen(texts[i]) * 2 + 2;
    }
    l->text = (char *) malloc((size_t) total + 1);
    l->nodes = (struct Node *) calloc(MAX_LINES, sizeof(struct Node));
    if (l->text == NULL || l->nodes == NULL) {
        lines_free(l);
        return;
    }
    p = l->text;
    for (i = 0; i < n && count < MAX_LINES; i++) {
        t = texts[i];
        do {
            len = 0;
            while (t[len] != '\0' && t[len] != '\n') {
                len++;
            }
            cut = len;
            if (cut > width) {
                cut = width;
                while (cut > 0 && t[cut] != ' ') {
                    cut--;
                }
                if (cut == 0) {
                    cut = width;
                }
            }
            memcpy(p, t, (size_t) cut);
            p[cut] = '\0';
            l->nodes[count].ln_Name = p;
            AddTail(&l->list, &l->nodes[count]);
            count++;
            p += cut + 1;
            t += cut;
            while (*t == ' ') {
                t++;
            }
            if (*t == '\n') {
                t++;
            }
        } while (*t != '\0' && count < MAX_LINES);
    }
    l->count = count;
}

static int view_open(View *v, const char *title, Lines *lines, WORD left, WORD top, WORD width, WORD height)
{
    struct NewGadget ng;
    struct Gadget *gad;

    memset(&ng, 0, sizeof(ng));
    gad = CreateContext(&v->glist);
    ng.ng_TextAttr = screen->Font;
    ng.ng_VisualInfo = visual;
    ng.ng_LeftEdge = screen->WBorLeft + 4;
    ng.ng_TopEdge = screen->WBorTop + screen->Font->ta_YSize + 1 + 4;
    ng.ng_Width = width;
    ng.ng_Height = height;
    ng.ng_GadgetID = 1;
    v->view = gad = CreateGadget(LISTVIEW_KIND, gad, &ng, GTLV_Labels, (ULONG) &lines->list, TAG_DONE);
    if (gad == NULL) {
        FreeGadgets(v->glist);
        v->glist = NULL;
        return 0;
    }
    v->win = OpenWindowTags(NULL,
                            WA_Title, (ULONG) title,
                            WA_Left, left, WA_Top, top,
                            WA_InnerWidth, width + 8, WA_InnerHeight, height + 8,
                            WA_PubScreen, (ULONG) screen,
                            WA_Gadgets, (ULONG) v->glist,
                            WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_VANILLAKEY | LISTVIEWIDCMP,
                            WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE, WA_Activate, TRUE,
                            TAG_DONE);
    if (v->win == NULL) {
        FreeGadgets(v->glist);
        v->glist = NULL;
        return 0;
    }
    GT_RefreshWindow(v->win, NULL);
    return 1;
}

static void view_close(View *v)
{
    if (v->win != NULL) {
        CloseWindow(v->win);
        v->win = NULL;
    }
    if (v->glist != NULL) {
        FreeGadgets(v->glist);
        v->glist = NULL;
    }
}

/* Detaches the list of a view (lines NULL) or attaches lines to it. */
static void view_set(View *v, Lines *lines, const char *title)
{
    if (lines == NULL) {
        GT_SetGadgetAttrs(v->view, v->win, NULL, GTLV_Labels, (ULONG) ~0UL, TAG_DONE);
        return;
    }
    GT_SetGadgetAttrs(v->view, v->win, NULL, GTLV_Labels, (ULONG) &lines->list, GTLV_Top, 0, TAG_DONE);
    if (title != NULL) {
        SetWindowTitles(v->win, (CONST_STRPTR) title, (CONST_STRPTR) ~0UL);
    }
}

static char *latin1(const char *utf8)
{
    char *copy = (char *) malloc(strlen(utf8 != NULL ? utf8 : "") + 1);

    if (copy != NULL) {
        strcpy(copy, utf8 != NULL ? utf8 : "");
        exp_utf8_to_latin1(copy);
    }
    return copy;
}

/* The children of a location as lines, and the page they came from (kept for the ids). */
static ExpContentPage *load_children(ExpClient *client, long location, Lines *lines)
{
    ExpContentPage *page = exp_list_children(client, location, NULL, NULL, 100, EXP_UNSET, NULL, NULL, NULL, NULL, EXP_UNSET, NULL);
    char **names;
    long i;

    if (page == NULL) {
        return NULL;
    }
    names = (char **) calloc((size_t) page->items_count + 1, sizeof(char *));
    if (names == NULL) {
        return page;
    }
    for (i = 0; i < page->items_count; i++) {
        names[i] = latin1(page->items[i]->name);
        if (names[i] == NULL) {
            break;
        }
    }
    lines_set(lines, names, i, 120);
    while (i > 0) {
        free(names[--i]);
    }
    free(names);
    return page;
}

/* The title and text of a content as lines: its name, then each string and rich text field. */
static void load_text(const ExpContent *c, Lines *lines)
{
    char *texts[64];
    long n = 0;
    const ExpJson *f;
    const char *text;

    texts[n++] = latin1(c->name);
    texts[n++] = latin1("");
    for (f = c->fields != NULL ? c->fields->child : NULL; f != NULL && n < 62; f = f->next) {
        text = NULL;
        if (f->type == EXP_JSON_STRING) {
            text = f->string;
        } else if (f->type == EXP_JSON_OBJECT) {
            text = exp_json_string(exp_json_get(f, "text"), NULL);
        }
        if (text != NULL && text[0] != '\0' && (c->name == NULL || strcmp(text, c->name) != 0)) {
            texts[n++] = latin1(text);
            texts[n++] = latin1("");
        }
    }
    lines_set(lines, texts, n, WRAP);
    while (n > 0) {
        free(texts[--n]);
    }
}

static void say(const char *what, const char *why)
{
    struct EasyStruct es;

    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (void *) "ExpReader";   /* UBYTE * or CONST_STRPTR, by SDK */
    es.es_TextFormat = (void *) "%s\n%s";
    es.es_GadgetFormat = (void *) "OK";
    EasyRequest(NULL, &es, NULL, (ULONG) what, (ULONG) why);
}

static int open_libraries(void)
{
    IntuitionBase = (EXP_INTUITION_BASE *) OpenLibrary((CONST_STRPTR) "intuition.library", 37);
    GadToolsBase = OpenLibrary((CONST_STRPTR) "gadtools.library", 37);
    if (IntuitionBase == NULL || GadToolsBase == NULL) {
        return 0;
    }
#ifdef __amigaos4__
    IIntuition = (struct IntuitionIFace *) GetInterface((struct Library *) IntuitionBase, (CONST_STRPTR) "main", 1, NULL);
    IGadTools = (struct GadToolsIFace *) GetInterface(GadToolsBase, (CONST_STRPTR) "main", 1, NULL);
    if (IIntuition == NULL || IGadTools == NULL) {
        return 0;
    }
#endif
    return 1;
}

static void close_libraries(void)
{
#ifdef __amigaos4__
    if (IGadTools != NULL) {
        DropInterface((struct Interface *) IGadTools);
    }
    if (IIntuition != NULL) {
        DropInterface((struct Interface *) IIntuition);
    }
#endif
    if (GadToolsBase != NULL) {
        CloseLibrary(GadToolsBase);
    }
    if (IntuitionBase != NULL) {
        CloseLibrary((struct Library *) IntuitionBase);
    }
}

int main(int argc, char **argv)
{
    ExpClient *client = NULL;
    ExpContentPage *page = NULL;
    ExpContent *item = NULL;
    Lines lists[2], text_lines;   /* the shown list and the one being loaded */
    int cur = 0;
    View list_view, text_view;
    long location, history[32];
    int depth = 0, done = 0, rc = 0;
    char title[160];
    struct IntuiMessage *msg;
    ULONG cls, signals;
    UWORD code;

    (void) version_tag;
    (void) stack_cookie;
    memset(&list_view, 0, sizeof(list_view));
    memset(&text_view, 0, sizeof(text_view));
    lines_init(&lists[0]);
    lines_init(&lists[1]);
    lines_init(&text_lines);

    if (argc < 2) {
        printf("usage: ExpReader <url> [location]\n");
        return 20;
    }
    location = argc > 2 ? atol(argv[2]) : 2;
    if (!open_libraries()) {
        close_libraries();
        printf("ExpReader needs intuition.library and gadtools.library 37\n");
        return 20;
    }
    if (!exp_net_open()) {
        say("No network", exp_net_error());
        close_libraries();
        return 20;
    }
    client = exp_client_new(argv[1]);
    if (client == NULL) {
        say("Not an http:// or https:// address", argv[1]);
        close_libraries();
        return 20;
    }
    page = load_children(client, location, &lists[cur]);
    if (page == NULL) {
        say("The site did not answer", exp_client_error(client));
        exp_client_free(client);
        close_libraries();
        return 10;
    }

    screen = LockPubScreen(NULL);
    visual = screen != NULL ? GetVisualInfo(screen, TAG_DONE) : NULL;
    sprintf(title, "Exponential: location %ld", location);
    if (visual == NULL || !view_open(&list_view, title, &lists[cur], 20, 30, LIST_WIDTH, LIST_HEIGHT)) {
        printf("ExpReader: no window\n");
        rc = 20;
        done = 1;
    }

    while (!done) {
        signals = 1UL << list_view.win->UserPort->mp_SigBit;
        if (text_view.win != NULL) {
            signals |= 1UL << text_view.win->UserPort->mp_SigBit;
        }
        Wait(signals);

        /* the text window: close it */
        while (text_view.win != NULL && (msg = GT_GetIMsg(text_view.win->UserPort)) != NULL) {
            cls = msg->Class;
            GT_ReplyIMsg(msg);
            if (cls == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(text_view.win);
                GT_EndRefresh(text_view.win, TRUE);
            } else if (cls == IDCMP_CLOSEWINDOW) {
                view_close(&text_view);
                lines_free(&text_lines);
                exp_free(item);
                item = NULL;
                break;
            }
        }

        /* the list window: choose, go back, close */
        while ((msg = GT_GetIMsg(list_view.win->UserPort)) != NULL) {
            cls = msg->Class;
            code = msg->Code;
            GT_ReplyIMsg(msg);
            if (cls == IDCMP_CLOSEWINDOW) {
                done = 1;
            } else if (cls == IDCMP_REFRESHWINDOW) {
                GT_BeginRefresh(list_view.win);
                GT_EndRefresh(list_view.win, TRUE);
            } else if (cls == IDCMP_VANILLAKEY && code == 8 && depth > 0) {
                /* Backspace: the parent list */
                ExpContentPage *up = load_children(client, history[depth - 1], &lists[1 - cur]);
                if (up != NULL) {
                    view_set(&list_view, NULL, NULL);
                    lines_free(&lists[cur]);
                    cur = 1 - cur;
                    exp_free(page);
                    page = up;
                    location = history[--depth];
                    sprintf(title, "Exponential: location %ld", location);
                    view_set(&list_view, &lists[cur], title);
                } else {
                    say("The list could not be read", exp_client_error(client));
                }
            } else if (cls == IDCMP_GADGETUP && (long) code < page->items_count) {
                ExpContent *chosen = page->items[code];
                long id = chosen->location != NULL ? chosen->location->id : chosen->main_location_id;
                ExpContent *full = exp_get_location(client, id, NULL, NULL, NULL);
                if (full == NULL) {
                    say("The item could not be read", exp_client_error(client));
                    continue;
                }
                if (text_view.win != NULL) {
                    view_set(&text_view, NULL, NULL);
                }
                load_text(full, &text_lines);
                exp_free(item);
                item = full;
                if (text_view.win == NULL) {
                    if (!view_open(&text_view, item->name, &text_lines, 60 + LIST_WIDTH / 2, 50, TEXT_WIDTH, TEXT_HEIGHT)) {
                        say("No window for", item->name);
                    }
                } else {
                    view_set(&text_view, &text_lines, item->name);
                }
                /* an item with children: list them, with Backspace to come back */
                if (depth < 32) {
                    ExpContentPage *below = exp_list_children(client, id, NULL, NULL, 1, EXP_UNSET, NULL, NULL, NULL, NULL, EXP_UNSET, NULL);
                    if (below != NULL && below->total > 0) {
                        ExpContentPage *children = load_children(client, id, &lists[1 - cur]);
                        if (children != NULL) {
                            view_set(&list_view, NULL, NULL);
                            lines_free(&lists[cur]);
                            cur = 1 - cur;
                            history[depth++] = location;
                            location = id;
                            exp_free(page);
                            page = children;
                            sprintf(title, "Exponential: location %ld", location);
                            view_set(&list_view, &lists[cur], title);
                        }
                    }
                    exp_free(below);
                }
            }
        }
    }

    view_close(&text_view);
    view_close(&list_view);
    if (visual != NULL) {
        FreeVisualInfo(visual);
    }
    if (screen != NULL) {
        UnlockPubScreen(NULL, screen);
    }
    lines_free(&text_lines);
    lines_free(&lists[0]);
    lines_free(&lists[1]);
    exp_free(item);
    exp_free(page);
    exp_client_free(client);
    exp_net_close();
    close_libraries();
    return rc;
}
