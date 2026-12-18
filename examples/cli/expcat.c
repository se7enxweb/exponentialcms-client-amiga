/*
 * expcat - read an Exponential installation from the Shell.
 *
 *   expcat <url> version
 *   expcat <url> content <id>
 *   expcat <url> location <id>
 *   expcat <url> children <location id> [limit]
 *   expcat <url> search <text> [limit]
 *   expcat <url> resolve <path>
 *
 * <url> is the site ("https://www.example.com"). The environment variables EXP_API_KEY and EXP_SITEACCESS
 * (SetEnv on AmigaOS) add an API key and a siteaccess. Output is ISO-8859-1 on Amiga systems, UTF-8 elsewhere.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exponential/exp_client.h"

#if defined(__amigaos__) || defined(__AMIGA__) || defined(AMIGA) || defined(__MORPHOS__) || defined(__AROS__) || defined(__amigaos4__)
#define EXP_AMIGA 1
static const char version_tag[] = "$VER: expcat " EXP_CLIENT_VERSION " (17.12.2026)";
static const char stack_cookie[] = "$STACK:65536";
#if defined(__mc68000__) && !defined(__AROS__)
unsigned long __stack = 65536;   /* libnix: the stack the program runs on */
#endif
#endif

/* The text for the console; four buffers in turn, so one printf can show several. */
static char *out(const char *text)
{
    static char buffers[4][2048];
    static int turn = 0;
    char *buffer;

    if (text == NULL) {
        return (char *) "";
    }
    buffer = buffers[turn];
    turn = (turn + 1) % 4;
    strncpy(buffer, text, sizeof(buffers[0]) - 1);
    buffer[sizeof(buffers[0]) - 1] = '\0';
#ifdef EXP_AMIGA
    exp_utf8_to_latin1(buffer);
#endif
    return buffer;
}

static void print_content(const ExpContent *c)
{
    const ExpJson *f;
    const char *text;

    printf("%s\n", out(c->name));
    printf("  id %ld, class %s", c->id, out(c->class_identifier));
    if (c->location != NULL) {
        printf(", location %ld (parent %ld)", c->location->id, c->location->parent_id);
    }
    printf("\n  %s\n", out(c->url));
    if (c->fields == NULL) {
        return;
    }
    for (f = c->fields->child; f != NULL; f = f->next) {
        text = NULL;
        if (f->type == EXP_JSON_STRING) {
            text = f->string;
        } else if (f->type == EXP_JSON_OBJECT) {
            text = exp_json_string(exp_json_get(f, "text"), NULL);   /* a rich text field */
        }
        if (text != NULL && text[0] != '\0') {
            printf("  %s: %s\n", f->key, out(text));
        }
    }
}

static void print_page(const ExpContentPage *page)
{
    long i;

    for (i = 0; i < page->items_count; i++) {
        const ExpContent *c = page->items[i];
        printf("%6ld  %-20.20s %s\n", c->location != NULL ? c->location->id : c->main_location_id,
               out(c->class_identifier), out(c->name));
    }
    printf("%ld of %ld\n", page->items_count, page->total);
}

static int usage(void)
{
    fprintf(stderr, "expcat %s (contract %s)\n"
            "usage: expcat <url> version | content <id> | location <id> | children <id> [limit]\n"
            "                    | search <text> [limit] | resolve <path>\n", EXP_CLIENT_VERSION, EXP_SCHEMA_HASH);
    return 20;
}

int main(int argc, char **argv)
{
    ExpClient *client;
    const char *command;
    int rc = 0;
    void *answer = NULL;

#ifdef EXP_AMIGA
    (void) version_tag;
    (void) stack_cookie;
#endif
    if (argc < 3) {
        return usage();
    }
    if (!exp_net_open()) {
        fprintf(stderr, "expcat: %s\n", exp_net_error());
        return 20;
    }
    client = exp_client_new(argv[1]);
    if (client == NULL) {
        fprintf(stderr, "expcat: not an http:// or https:// address: %s\n", argv[1]);
        return 20;
    }
    if (getenv("EXP_API_KEY") != NULL) {
        exp_client_set_api_key(client, getenv("EXP_API_KEY"));
    }
    if (getenv("EXP_SITEACCESS") != NULL) {
        exp_client_set_siteaccess(client, getenv("EXP_SITEACCESS"));
    }
    command = argv[2];

    if (strcmp(command, "version") == 0) {
        ExpVersion *v = exp_get_version(client, NULL);
        if ((answer = v) != NULL) {
            printf("kernel %s, API %ld, siteaccess %s, %ld classes\n", out(v->kernel), v->api, out(v->siteaccess), v->classes);
            printf("contract %s (this client: %s)\n", out(v->schema_hash), EXP_SCHEMA_HASH);
        }
    } else if ((strcmp(command, "content") == 0 || strcmp(command, "location") == 0) && argc > 3) {
        ExpContent *c = command[0] == 'c' ? exp_get_content(client, atol(argv[3]), NULL, NULL, NULL)
                                          : exp_get_location(client, atol(argv[3]), NULL, NULL, NULL);
        if ((answer = c) != NULL) {
            print_content(c);
        }
    } else if (strcmp(command, "children") == 0 && argc > 3) {
        ExpContentPage *p = exp_list_children(client, atol(argv[3]), NULL, NULL, argc > 4 ? atol(argv[4]) : 25,
                                              EXP_UNSET, NULL, NULL, NULL, NULL, EXP_UNSET, NULL);
        if ((answer = p) != NULL) {
            print_page(p);
        }
    } else if (strcmp(command, "search") == 0 && argc > 3) {
        ExpContentPage *p = exp_search(client, argv[3], NULL, EXP_UNSET, NULL, NULL, argc > 4 ? atol(argv[4]) : 25,
                                       EXP_UNSET, NULL, NULL);
        if ((answer = p) != NULL) {
            print_page(p);
        }
    } else if (strcmp(command, "resolve") == 0 && argc > 3) {
        /* the alias as urlAlias and as path: a kernel before the 6.0.15 contract knows only path */
        ExpContent *c = exp_resolve_path(client, argv[3], argv[3], NULL, NULL, NULL);
        if ((answer = c) != NULL) {
            print_content(c);
        }
    } else {
        exp_client_free(client);
        return usage();
    }

    if (answer == NULL) {
        fprintf(stderr, "expcat: %s\n", exp_client_error(client));
        rc = 10;
    } else if (exp_client_served_schema(client)[0] != '\0'
               && strcmp(exp_client_served_schema(client), EXP_SCHEMA_HASH) != 0) {
        fprintf(stderr, "expcat: note: the site serves contract %s, this client was made from %s\n",
                exp_client_served_schema(client), EXP_SCHEMA_HASH);
    }
    exp_free(answer);
    exp_client_free(client);
    exp_net_close();
    return rc;
}
