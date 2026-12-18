/*
 * exp_net_amiga.c - the transport on Amiga systems: TCP through bsdsocket.library (Roadshow, AmiTCP, Miami, the
 * AmigaOS 4 and MorphOS stacks, AROSTCP), TLS through AmiSSL (amisslmaster.library) when the build has it.
 *
 * Build with -DEXP_NO_TLS for a system without AmiSSL: the client then speaks plain http:// only.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>

#include <exec/types.h>
#include <exec/libraries.h>
#include <proto/exec.h>

#include <sys/types.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netdb.h>
#include <proto/socket.h>

#ifndef EXP_NO_TLS
#include <libraries/amisslmaster.h>
#include <libraries/amissl.h>
#include <amissl/amissl.h>
#include <proto/amisslmaster.h>
#include <proto/amissl.h>
#include <openssl/ssl.h>
#include <openssl/err.h>
#endif

#include "exp_internal.h"

struct Library *SocketBase = NULL;
#ifdef __amigaos4__
struct SocketIFace *ISocket = NULL;
#endif

#ifndef EXP_NO_TLS
struct Library *AmiSSLMasterBase = NULL;
struct Library *AmiSSLBase = NULL;
struct Library *AmiSSLExtBase = NULL;
#ifdef __amigaos4__
struct AmiSSLMasterIFace *IAmiSSLMaster = NULL;
struct AmiSSLIFace *IAmiSSL = NULL;
#endif
static int tls_open = 0;
static SSL_CTX *tls_ctx = NULL;
static SSL_CTX *tls_ctx_noverify = NULL;
#endif

static char net_error[160];
static int net_registered = 0;
static char *ca_path = NULL;   /* exp_net_set_ca_file(); NULL: AmiSSL:Certs */

struct ExpConn {
    long sock;
#ifndef EXP_NO_TLS
    SSL *ssl;
#endif
};

const char *exp_net_error(void)
{
    return net_error;
}

const char *exp_net_transport(void)
{
#ifdef EXP_NO_TLS
    return "plain";
#else
    return "amissl";
#endif
}

int exp_net_set_ca_file(const char *path)
{
#ifdef EXP_NO_TLS
    (void) path;
    return 0;
#else
    char *copy = NULL;

    if (path != NULL) {
        copy = (char *) malloc(strlen(path) + 1);
        if (copy == NULL) {
            return 0;
        }
        strcpy(copy, path);
    }
    free(ca_path);
    ca_path = copy;
    if (tls_ctx != NULL) {
        /* the next https:// connection reads the new certificates */
        SSL_CTX_free(tls_ctx);
        tls_ctx = NULL;
    }
    return 1;
#endif
}

int exp_net_set_ca_pem(const char *pem)
{
    (void) pem;
    return 0;   /* AmiSSL takes its root certificates from files (AmiSSL:Certs, or exp_net_set_ca_file()) */
}

void exp_net_close(void)
{
#ifndef EXP_NO_TLS
    if (tls_ctx != NULL) {
        SSL_CTX_free(tls_ctx);
        tls_ctx = NULL;
    }
    if (tls_ctx_noverify != NULL) {
        SSL_CTX_free(tls_ctx_noverify);
        tls_ctx_noverify = NULL;
    }
    if (tls_open) {
        CloseAmiSSL();
        tls_open = 0;
    }
#ifdef __amigaos4__
    if (IAmiSSLMaster != NULL) {
        DropInterface((struct Interface *) IAmiSSLMaster);
        IAmiSSLMaster = NULL;
    }
#endif
    if (AmiSSLMasterBase != NULL) {
        CloseLibrary(AmiSSLMasterBase);
        AmiSSLMasterBase = NULL;
    }
#endif
#ifdef __amigaos4__
    if (ISocket != NULL) {
        DropInterface((struct Interface *) ISocket);
        ISocket = NULL;
    }
#endif
    if (SocketBase != NULL) {
        CloseLibrary(SocketBase);
        SocketBase = NULL;
    }
    free(ca_path);
    ca_path = NULL;
}

int exp_net_open(void)
{
    if (SocketBase != NULL) {
        return 1;
    }
    net_error[0] = '\0';
    SocketBase = OpenLibrary((CONST_STRPTR) "bsdsocket.library", 4);
    if (SocketBase == NULL) {
        strcpy(net_error, "no bsdsocket.library: start the TCP/IP stack (Roadshow, AmiTCP, Miami ...)");
        return 0;
    }
#ifdef __amigaos4__
    ISocket = (struct SocketIFace *) GetInterface(SocketBase, (CONST_STRPTR) "main", 1, NULL);
    if (ISocket == NULL) {
        strcpy(net_error, "no interface of bsdsocket.library");
        exp_net_close();
        return 0;
    }
#endif
    if (!net_registered) {
        net_registered = 1;
        atexit(exp_net_close);
    }
    return 1;
}

#ifndef EXP_NO_TLS
/* AmiSSL is opened at the first https connection, so a program that speaks plain http does not need it. */
static int tls_init(char *error, int error_size)
{
    if (tls_open) {
        return 1;
    }
    AmiSSLMasterBase = OpenLibrary((CONST_STRPTR) "amisslmaster.library", AMISSLMASTER_MIN_VERSION);
    if (AmiSSLMasterBase == NULL) {
        strncpy(error, "no amisslmaster.library: install AmiSSL 5.x or later", (size_t) error_size - 1);
        return 0;
    }
#ifdef __amigaos4__
    IAmiSSLMaster = (struct AmiSSLMasterIFace *) GetInterface(AmiSSLMasterBase, (CONST_STRPTR) "main", 1, NULL);
    if (IAmiSSLMaster == NULL) {
        strncpy(error, "no interface of amisslmaster.library", (size_t) error_size - 1);
        return 0;
    }
    if (OpenAmiSSLTags(AMISSL_CURRENT_VERSION,
                       AmiSSL_UsesOpenSSLStructs, FALSE,
                       AmiSSL_InitAmiSSL, TRUE,
                       AmiSSL_GetIAmiSSL, (ULONG) &IAmiSSL,
                       AmiSSL_ISocket, (ULONG) ISocket,
                       AmiSSL_ErrNoPtr, (ULONG) &errno,
                       TAG_DONE) != 0) {
#else
    if (OpenAmiSSLTags(AMISSL_CURRENT_VERSION,
                       AmiSSL_UsesOpenSSLStructs, FALSE,
                       AmiSSL_InitAmiSSL, TRUE,
                       AmiSSL_GetAmiSSLBase, (ULONG) &AmiSSLBase,
                       AmiSSL_GetAmiSSLExtBase, (ULONG) &AmiSSLExtBase,
                       AmiSSL_SocketBase, (ULONG) SocketBase,
                       AmiSSL_ErrNoPtr, (ULONG) &errno,
                       TAG_DONE) != 0) {
#endif
        strncpy(error, "AmiSSL could not be opened: install or update AmiSSL", (size_t) error_size - 1);
        return 0;
    }
    tls_open = 1;
    return 1;
}

static SSL_CTX *tls_context(int verify, char *error, int error_size)
{
    SSL_CTX **slot = verify ? &tls_ctx : &tls_ctx_noverify;

    if (*slot != NULL) {
        return *slot;
    }
    *slot = SSL_CTX_new(TLS_client_method());
    if (*slot == NULL) {
        strncpy(error, "TLS: no context", (size_t) error_size - 1);
        return NULL;
    }
    SSL_CTX_set_min_proto_version(*slot, TLS1_2_VERSION);
    if (verify) {
        if (ca_path != NULL) {
            SSL_CTX_load_verify_locations(*slot, ca_path, NULL);
        } else {
            SSL_CTX_set_default_verify_paths(*slot);   /* AmiSSL:Certs */
        }
        SSL_CTX_set_verify(*slot, SSL_VERIFY_PEER, NULL);
    } else {
        SSL_CTX_set_verify(*slot, SSL_VERIFY_NONE, NULL);
    }
    return *slot;
}
#endif

ExpConn *exp__conn_open(const char *host, unsigned short port, int tls, int verify, int timeout,
                        char *error, int error_size)
{
    ExpConn *conn;
    struct hostent *he;
    struct sockaddr_in addr;
    struct timeval tv;
#ifndef EXP_NO_TLS
    SSL_CTX *ctx;
    char reason[120];
#endif

    error[0] = '\0';
    if (!exp_net_open()) {
        strncpy(error, net_error, (size_t) error_size - 1);
        return NULL;
    }
#ifdef EXP_NO_TLS
    if (tls) {
        strncpy(error, "this build has no TLS (built without AmiSSL): use an http:// address", (size_t) error_size - 1);
        return NULL;
    }
#else
    if (tls && !tls_init(error, error_size)) {
        return NULL;
    }
#endif
    he = gethostbyname((void *) host);   /* STRPTR or const UBYTE *, by SDK */
    if (he == NULL || he->h_addrtype != AF_INET) {
        sprintf(error, "the host %.100s is not known", host);
        return NULL;
    }
    conn = (ExpConn *) calloc(1, sizeof(ExpConn));
    if (conn == NULL) {
        strncpy(error, "out of memory", (size_t) error_size - 1);
        return NULL;
    }
    conn->sock = socket(AF_INET, SOCK_STREAM, 0);
    if (conn->sock < 0) {
        strncpy(error, "no socket", (size_t) error_size - 1);
        free(conn);
        return NULL;
    }
    tv.tv_sec = timeout;
    tv.tv_usec = 0;
    setsockopt(conn->sock, SOL_SOCKET, SO_RCVTIMEO, (void *) &tv, sizeof(tv));
    setsockopt(conn->sock, SOL_SOCKET, SO_SNDTIMEO, (void *) &tv, sizeof(tv));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    memcpy(&addr.sin_addr, he->h_addr_list[0], sizeof(addr.sin_addr));
    if (connect(conn->sock, (struct sockaddr *) &addr, sizeof(addr)) != 0) {
        sprintf(error, "could not connect to %.100s:%u", host, (unsigned) port);
        CloseSocket(conn->sock);
        free(conn);
        return NULL;
    }
#ifndef EXP_NO_TLS
    if (tls) {
        ctx = tls_context(verify, error, error_size);
        if (ctx == NULL || (conn->ssl = SSL_new(ctx)) == NULL) {
            if (error[0] == '\0') {
                strncpy(error, "TLS: no session", (size_t) error_size - 1);
            }
            CloseSocket(conn->sock);
            free(conn);
            return NULL;
        }
        SSL_set_fd(conn->ssl, (int) conn->sock);
        SSL_set_tlsext_host_name(conn->ssl, host);
        if (verify) {
            SSL_set1_host(conn->ssl, host);
        }
        if (SSL_connect(conn->ssl) != 1) {
            reason[0] = '\0';
            ERR_error_string_n(ERR_get_error(), reason, sizeof(reason));
            sprintf(error, "TLS with %.80s failed: %.120s", host, reason[0] != '\0' ? reason : "handshake");
            SSL_free(conn->ssl);
            CloseSocket(conn->sock);
            free(conn);
            return NULL;
        }
    }
#else
    (void) verify;
#endif
    return conn;
}

long exp__conn_write(ExpConn *conn, const char *data, long len)
{
    long done = 0, n;

    while (done < len) {
#ifndef EXP_NO_TLS
        if (conn->ssl != NULL) {
            n = SSL_write(conn->ssl, data + done, (int) (len - done));
        } else
#endif
        {
            n = send(conn->sock, (APTR) (data + done), len - done, 0);
        }
        if (n <= 0) {
            return -1;
        }
        done += n;
    }
    return done;
}

long exp__conn_read(ExpConn *conn, char *buffer, long size)
{
    long n;

#ifndef EXP_NO_TLS
    if (conn->ssl != NULL) {
        n = SSL_read(conn->ssl, buffer, (int) size);
        if (n > 0) {
            return n;
        }
        return SSL_get_error(conn->ssl, (int) n) == SSL_ERROR_ZERO_RETURN ? 0 : -1;
    }
#endif
    n = recv(conn->sock, (APTR) buffer, size, 0);
    return n < 0 ? -1 : n;
}

void exp__conn_close(ExpConn *conn)
{
    if (conn == NULL) {
        return;
    }
#ifndef EXP_NO_TLS
    if (conn->ssl != NULL) {
        SSL_shutdown(conn->ssl);
        SSL_free(conn->ssl);
    }
#endif
    CloseSocket(conn->sock);
    free(conn);
}
