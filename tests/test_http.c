/*
 * test_http.c - the library against a mock server: the transport of the host build (exp_net_posix.c: BSD sockets,
 * as the Amiga transport has them through bsdsocket.library) talks HTTP/1.1 to a server this test forks on
 * 127.0.0.1. It checks the request (path, query escaping, comma separated lists, the API key and the siteaccess, a
 * POST with a JSON body, If-None-Match, /resolve with urlAlias and path), and the answers: a plain body with
 * X-Exponential-Schema and an ETag, a chunked body, 304 Not Modified, and RFC 9457 problems for 401, 403 and 404,
 * decoded. With an argument, the path of expcat, it also runs expcat against the server.
 *
 *     make TARGET=host test                  (runs build/host/test_http build/host/expcat from the top of the
 *                                            source tree: it reads tests/fixtures/)
 *
 * The same test as in exponentialcms-client-c, where the canonical copy of the core is.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <signal.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "exponential/exp_client.h"

static int failures = 0;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static char *slurp(const char *path, long *len)
{
    FILE *f = fopen(path, "rb");
    char *data;
    long n;

    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = (char *) malloc((size_t) n + 1);
    if (data == NULL || fread(data, 1, (size_t) n, f) != (size_t) n) {
        fclose(f);
        free(data);
        return NULL;
    }
    data[n] = '\0';
    fclose(f);
    *len = n;
    return data;
}

/* ------------------------------------------------------------------ the mock server (the child process) */

static void send_all(int s, const char *data, long len)
{
    long n;

    while (len > 0 && (n = (long) send(s, data, (size_t) len, 0)) > 0) {
        data += n;
        len -= n;
    }
}

static int has_header(const char *request, const char *line)
{
    const char *p;
    size_t n = strlen(line);

    for (p = strstr(request, "\r\n"); p != NULL; p = strstr(p + 2, "\r\n")) {
        if (strncasecmp(p + 2, line, n) == 0 && (p[2 + n] == '\r')) {
            return 1;
        }
    }
    return 0;
}

static void answer(int s, int status, const char *reason, const char *fixture, const char *problem, int chunked)
{
    char head[512];
    char *body = NULL;
    long len = 0, i, n;

    if (fixture != NULL) {
        body = slurp(fixture, &len);
    }
    if (body == NULL) {
        body = (char *) malloc(512);
        sprintf(body, "{\"type\":\"about:blank\",\"title\":\"%s\",\"status\":%d,\"detail\":\"%s\",\"code\":\"%s\"}",
                reason, status, problem != NULL ? problem : "no fixture",
                status == 401 ? "unauthorized" : status == 403 ? "forbidden" : "not_found");
        len = (long) strlen(body);
    }
    sprintf(head, "HTTP/1.1 %d %s\r\nContent-Type: application/%s\r\nX-Exponential-Schema: %s\r\n%s"
            "Connection: close\r\n", status, reason, status < 300 ? "json" : "problem+json", EXP_SCHEMA_HASH,
            status < 300 ? "ETag: \"v1\"\r\n" : "");
    send_all(s, head, (long) strlen(head));
    if (chunked) {
        send_all(s, "Transfer-Encoding: chunked\r\n\r\n", 30);
        for (i = 0; i < len; i += n) {
            n = len - i < 100 ? len - i : 100;
            sprintf(head, "%lx\r\n", n);
            send_all(s, head, (long) strlen(head));
            send_all(s, body + i, n);
            send_all(s, "\r\n", 2);
        }
        send_all(s, "0\r\n\r\n", 5);
    } else {
        sprintf(head, "Content-Length: %ld\r\n\r\n", len);
        send_all(s, head, (long) strlen(head));
        send_all(s, body, len);
    }
    free(body);
}

static void send_text(int s, const char *json)
{
    char head[512];

    sprintf(head, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %ld\r\nConnection: close\r\n\r\n",
            (long) strlen(json));
    send_all(s, head, (long) strlen(head));
    send_all(s, json, (long) strlen(json));
}

static void serve(int listener)
{
    char request[8192];
    char method[16], path[1024];
    const char *head_end, *body, *cl;
    long got, n, want;
    int s;

    for (;;) {
        s = accept(listener, NULL, NULL);
        if (s < 0) {
            continue;
        }
        got = 0;
        want = -1;
        while (got < (long) sizeof(request) - 1 && (n = (long) recv(s, request + got, sizeof(request) - 1 - (size_t) got, 0)) > 0) {
            got += n;
            request[got] = '\0';
            head_end = strstr(request, "\r\n\r\n");
            if (head_end != NULL && want < 0) {
                /* the body follows the head: Content-Length bytes of it */
                cl = strstr(request, "Content-Length: ");
                want = (long) (head_end + 4 - request) + (cl != NULL && cl < head_end ? atol(cl + 16) : 0);
            }
            if (want >= 0 && got >= want) {
                break;
            }
        }
        request[got] = '\0';
        head_end = strstr(request, "\r\n\r\n");
        body = head_end != NULL ? head_end + 4 : "";
        method[0] = '\0';
        path[0] = '\0';
        sscanf(request, "%15s %1000s HTTP/1.1", method, path);
        if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/version") == 0
            && has_header(request, "If-None-Match: \"v1\"")) {
            send_all(s, "HTTP/1.1 304 Not Modified\r\nETag: \"v1\"\r\nConnection: close\r\n\r\n", 60);
        } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/version") == 0
                   && has_header(request, "Accept: application/json")) {
            answer(s, 200, "OK", "tests/fixtures/version.json", NULL, 0);
        } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/locations/2/children?limit=2") == 0) {
            answer(s, 200, "OK", "tests/fixtures/children.json", NULL, 1);
        } else if (strcmp(method, "GET") == 0
                   && strcmp(path, "/api/content/v1/search?q=caf%C3%A9%20%26%20tea&limit=5") == 0) {
            answer(s, 200, "OK", "tests/fixtures/children.json", NULL, 0);
        } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/resolve?urlAlias=%2FAbout&path=%2FAbout") == 0) {
            /* urlAlias for a current kernel and path for an older one, both sent */
            answer(s, 200, "OK", "tests/fixtures/content.json", NULL, 0);
        } else if (strcmp(method, "GET") == 0
                   && strcmp(path, "/api/content/v1/access/check?functions=content%2Fread,content%2Fedit") == 0) {
            answer(s, 403, "Forbidden", NULL, "not allowed for this user", 0);
        } else if (strcmp(method, "POST") == 0 && strcmp(path, "/api/content/v1/editorial/objects/90/drafts") == 0
                   && has_header(request, "Content-Type: application/json")
                   && strcmp(body, "{\"fromVersion\":3,\"language\":\"eng-GB\"}") == 0) {
            send_text(s, "{\"objectId\":90,\"version\":4,\"status\":\"draft\",\"mine\":true,\"languages\":[\"eng-GB\"]}");
        } else if (strcmp(method, "POST") == 0
                   && strcmp(path, "/api/content/v1/editorial/objects/90/versions/4/publish") == 0
                   && has_header(request, "Content-Length: 0")) {
            send_text(s, "{\"objectId\":90,\"version\":4,\"status\":\"published\"}");
        } else if (strcmp(method, "GET") == 0 && strcmp(path, "/api/content/v1/content/90") == 0) {
            if (has_header(request, "Authorization: Bearer expk_test") && has_header(request, "X-Siteaccess: site")) {
                answer(s, 200, "OK", "tests/fixtures/content.json", NULL, 1);
            } else {
                answer(s, 401, "Unauthorized", NULL, "an API key is needed", 0);
            }
        } else {
            answer(s, 404, "Not Found", NULL, "no such path", 0);
        }
        close(s);
    }
}

static pid_t start_server(int *port)
{
    struct sockaddr_in addr;
    socklen_t len = sizeof(addr);
    int listener = (int) socket(AF_INET, SOCK_STREAM, 0), on = 1;
    pid_t pid;

    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, (const char *) &on, sizeof(on));
    if (listener < 0 || bind(listener, (struct sockaddr *) &addr, sizeof(addr)) != 0 || listen(listener, 8) != 0
        || getsockname(listener, (struct sockaddr *) &addr, &len) != 0) {
        printf("FAIL the mock server could not listen\n");
        exit(1);
    }
    *port = ntohs(addr.sin_port);
    fflush(stdout);
    pid = fork();
    if (pid == 0) {
        serve(listener);
        _exit(0);
    }
    close(listener);
    return pid;
}

/* ------------------------------------------------------------------ the tests */

int main(int argc, char **argv)
{
    char base[64], command[1200];
    int port, rc;
    pid_t server;
    ExpClient *c;
    ExpVersion *v;
    ExpContentPage *page;
    ExpContent *content;
    ExpEditorialVersion *draft;
    ExpEditorialScheduleResult *published;
    ExpAccessChecks *checks;
    const ExpProblem *problem;
    const char *functions[2];
    char etag[64];

    signal(SIGPIPE, SIG_IGN);
    server = start_server(&port);
    sprintf(base, "http://127.0.0.1:%d", port);
    printf("transport %s, mock server %s\n", exp_net_transport(), base);
    CHECK(exp_net_open());

    c = exp_client_new(base);
    CHECK(c != NULL);

    /* a plain body and the served schema */
    v = exp_get_version(c, NULL);
    CHECK(v != NULL);
    if (v != NULL) {
        CHECK(strcmp(v->kernel, "6.0.15stable") == 0);
        CHECK(v->classes == 95);
    } else {
        printf("  %s\n", exp_client_error(c));
    }
    CHECK(exp_client_status(c) == 200);
    CHECK(strcmp(exp_client_served_schema(c), EXP_SCHEMA_HASH) == 0);
    CHECK(strcmp(exp_client_etag(c), "\"v1\"") == 0 && !exp_client_not_modified(c));
    exp_free(v);

    /* If-None-Match with the ETag: 304, no answer, not modified, and not a problem */
    strcpy(etag, exp_client_etag(c));
    v = exp_get_version(c, etag);
    CHECK(v == NULL);
    CHECK(exp_client_status(c) == 304 && exp_client_not_modified(c));
    CHECK(exp_client_problem(c) == NULL);
    exp_free(v);

    /* a chunked body */
    page = exp_list_children(c, 2, NULL, NULL, 2, EXP_UNSET, NULL, NULL, NULL, NULL, EXP_UNSET, NULL);
    CHECK(page != NULL);
    if (page != NULL) {
        CHECK(page->items_count == 2 && page->total == 3);
        CHECK(strcmp(page->items[1]->name, "Gr\xC3\xBC\xC3\x9F" "e aus K\xC3\xB6ln \xF0\x9F\x98\x80") == 0);
    } else {
        printf("  %s\n", exp_client_error(c));
    }
    exp_free(page);

    /* the query, escaped */
    page = exp_search(c, "caf\xC3\xA9 & tea", NULL, EXP_UNSET, NULL, NULL, 5, EXP_UNSET, NULL, NULL);
    CHECK(page != NULL && page->items_count == 2);
    exp_free(page);

    /* without the API key: a 401 problem with its title and detail */
    content = exp_get_content(c, 90, NULL, NULL, NULL);
    CHECK(content == NULL);
    CHECK(exp_client_status(c) == 401);
    CHECK(strstr(exp_client_error(c), "HTTP 401: Unauthorized - an API key is needed") != NULL);
    problem = exp_client_problem(c);
    CHECK(problem != NULL);
    if (problem != NULL) {
        CHECK(problem->status == 401 && strcmp(problem->code, "unauthorized") == 0);
        CHECK(strcmp(problem->title, "Unauthorized") == 0 && strcmp(problem->detail, "an API key is needed") == 0);
    }

    /* with the API key and the siteaccess */
    exp_client_set_api_key(c, "expk_test");
    exp_client_set_siteaccess(c, "site");
    content = exp_get_content(c, 90, NULL, NULL, NULL);
    CHECK(content != NULL);
    if (content != NULL) {
        CHECK(content->id == 90 && content->location != NULL && content->location->id == 92);
        CHECK(strcmp(exp_json_string(exp_json_get(exp_json_get(content->fields, "body"), "text"), ""), "Hello") == 0);
    } else {
        printf("  %s\n", exp_client_error(c));
    }
    exp_free(content);

    /* /resolve: the alias as urlAlias and as path */
    content = exp_resolve(c, "/About", NULL, NULL);
    CHECK(content != NULL && content->id == 90);
    exp_free(content);

    /* a POST with a JSON body, and a POST without one */
    draft = exp_editorial_drafts_create(c, 90, "{\"fromVersion\":3,\"language\":\"eng-GB\"}");
    CHECK(draft != NULL);
    if (draft != NULL) {
        CHECK(draft->object_id == 90 && draft->version == 4 && strcmp(draft->status, "draft") == 0);
        CHECK(draft->mine == 1 && draft->languages_count == 1);
    } else {
        printf("  %s\n", exp_client_error(c));
    }
    exp_free(draft);
    published = exp_editorial_drafts_publish(c, 90, 4, NULL);
    CHECK(published != NULL);
    if (published == NULL) {
        printf("  %s\n", exp_client_error(c));
    }
    exp_free(published);

    /* a list parameter, comma separated, and a 403 problem */
    functions[0] = "content/read";
    functions[1] = "content/edit";
    checks = exp_access_check(c, functions, 2, NULL);
    CHECK(checks == NULL);
    CHECK(exp_client_status(c) == 403 && !exp_client_not_modified(c));
    problem = exp_client_problem(c);
    CHECK(problem != NULL && problem->status == 403 && strcmp(problem->code, "forbidden") == 0);

    /* a 404 problem, and any path through exp_client_get() */
    CHECK(exp_client_get(c, "/nothing") == NULL);
    CHECK(exp_client_status(c) == 404);
    CHECK(strstr(exp_client_error(c), "Not Found") != NULL);
    CHECK(exp_client_problem(c) != NULL && exp_client_problem(c)->status == 404);
    exp_client_free(c);

    /* nothing listens on port 1: a network error, no status */
    sprintf(command, "http://127.0.0.1:1");
    c = exp_client_new(command);
    exp_client_set_timeout(c, 5);
    CHECK(exp_get_version(c, NULL) == NULL);
    CHECK(exp_client_status(c) == 0 && exp_client_error(c)[0] != '\0');
    exp_client_free(c);

    if (argc > 1) {
        sprintf(command, "\"%.900s\" %s version >/dev/null", argv[1], base);
        rc = system(command);
        CHECK(rc == 0);
        sprintf(command, "\"%.900s\" %s children 2 2 | grep -q \"2 of 3\"", argv[1], base);
        rc = system(command);
        CHECK(rc == 0);
        sprintf(command, "\"%.900s\" %s resolve /About >/dev/null", argv[1], base);
        rc = system(command);
        CHECK(rc == 0);
        sprintf(command, "\"%.900s\" %s content 4711 2>/dev/null", argv[1], base);
        rc = system(command);
        CHECK(rc != 0);
    }

    exp_net_close();
    kill(server, SIGTERM);
    waitpid(server, NULL, 0);
    if (failures != 0) {
        printf("FAIL %d checks\n", failures);
        return 1;
    }
    printf("PASS the %s transport against the mock server\n", exp_net_transport());
    return 0;
}
