/*
 * exp_net_posix.c - the transport on POSIX systems (BSD sockets, TLS through OpenSSL unless EXP_NO_TLS). It lets the
 * library and the CLI example be built and checked on a development host; on Amiga systems exp_net_amiga.c is used.
 *
 * SPDX-FileCopyrightText: 2026 7x (se7enx.com), Exponential Foundation and 7x
 * SPDX-License-Identifier: MIT OR LGPL-2.1-or-later OR GPL-2.0-or-later
 */
#define _POSIX_C_SOURCE 200112L
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <netdb.h>

#ifndef EXP_NO_TLS
#include <openssl/ssl.h>
#include <openssl/err.h>
#endif

#include "exp_internal.h"

struct ExpConn {
    int sock;
#ifndef EXP_NO_TLS
    SSL *ssl;
    SSL_CTX *ctx;
#endif
};

static char *ca_path = NULL;   /* exp_net_set_ca_file(); NULL: the system's store */

int exp_net_open(void)
{
    return 1;
}

void exp_net_close(void)
{
    free(ca_path);
    ca_path = NULL;
}

const char *exp_net_error(void)
{
    return "";
}

const char *exp_net_transport(void)
{
#ifdef EXP_NO_TLS
    return "plain";
#else
    return "openssl";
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
    return 1;
#endif
}

int exp_net_set_ca_pem(const char *pem)
{
    (void) pem;
    return 0;   /* OpenSSL here, AmiSSL on the Amiga: root certificates come from files */
}

ExpConn *exp__conn_open(const char *host, unsigned short port, int tls, int verify, int timeout,
                        char *error, int error_size)
{
    ExpConn *conn;
    struct addrinfo hints, *res, *ai;
    char service[8];
    struct timeval tv;

    error[0] = '\0';
#ifdef EXP_NO_TLS
    if (tls) {
        strncpy(error, "this build has no TLS: use an http:// address", (size_t) error_size - 1);
        return NULL;
    }
#endif
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    sprintf(service, "%u", (unsigned) port);
    if (getaddrinfo(host, service, &hints, &res) != 0) {
        sprintf(error, "the host %.100s is not known", host);
        return NULL;
    }
    conn = (ExpConn *) calloc(1, sizeof(ExpConn));
    if (conn == NULL) {
        freeaddrinfo(res);
        strncpy(error, "out of memory", (size_t) error_size - 1);
        return NULL;
    }
    conn->sock = -1;
    for (ai = res; ai != NULL; ai = ai->ai_next) {
        conn->sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (conn->sock < 0) {
            continue;
        }
        tv.tv_sec = timeout;
        tv.tv_usec = 0;
        setsockopt(conn->sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(conn->sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(conn->sock, ai->ai_addr, ai->ai_addrlen) == 0) {
            break;
        }
        close(conn->sock);
        conn->sock = -1;
    }
    freeaddrinfo(res);
    if (conn->sock < 0) {
        sprintf(error, "could not connect to %.100s:%u", host, (unsigned) port);
        free(conn);
        return NULL;
    }
#ifndef EXP_NO_TLS
    if (tls) {
        conn->ctx = SSL_CTX_new(TLS_client_method());
        if (conn->ctx == NULL || (conn->ssl = SSL_new(conn->ctx)) == NULL) {
            strncpy(error, "TLS: no session", (size_t) error_size - 1);
            exp__conn_close(conn);
            return NULL;
        }
        if (verify) {
            if (ca_path != NULL) {
                SSL_CTX_load_verify_locations(conn->ctx, ca_path, NULL);
            } else {
                SSL_CTX_set_default_verify_paths(conn->ctx);
            }
            SSL_set_verify(conn->ssl, SSL_VERIFY_PEER, NULL);
            SSL_set1_host(conn->ssl, host);
        }
        SSL_set_fd(conn->ssl, conn->sock);
        SSL_set_tlsext_host_name(conn->ssl, host);
        if (SSL_connect(conn->ssl) != 1) {
            sprintf(error, "TLS with %.80s failed", host);
            exp__conn_close(conn);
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
            n = (long) send(conn->sock, data + done, (size_t) (len - done), 0);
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
    n = (long) recv(conn->sock, buffer, (size_t) size, 0);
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
    if (conn->ctx != NULL) {
        SSL_CTX_free(conn->ctx);
    }
#endif
    if (conn->sock >= 0) {
        close(conn->sock);
    }
    free(conn);
}
