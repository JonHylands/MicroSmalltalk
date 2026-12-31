/* Encrypted connections, see net.h. The other side must have a certificate for its name
 * from one of the authorities in ESP-IDF's bundle. The dates of certificates are not
 * checked, because the board may not know what day it is. */
#include "net.h"

#include "esp_crt_bundle.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "esp_timer.h"

#include <stdlib.h>
#include <sys/select.h>

#define PATIENCE 15000000 /* microseconds */

typedef struct {
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_ctr_drbg_context random;
    mbedtls_entropy_context entropy;
} Tls;

void tls_close(void *tls)
{
    Tls *t = tls;
    mbedtls_ssl_close_notify(&t->ssl);
    mbedtls_ssl_free(&t->ssl);
    mbedtls_ssl_config_free(&t->conf);
    mbedtls_ctr_drbg_free(&t->random);
    mbedtls_entropy_free(&t->entropy);
    free(t);
}

void *tls_open(int fd, const char *host, const char **error)
{
    Tls *t = calloc(1, sizeof *t);
    *error = "there is no memory for encryption";
    if (!t) return NULL;
    t->net.fd = fd;
    mbedtls_ssl_init(&t->ssl);
    mbedtls_ssl_config_init(&t->conf);
    mbedtls_ctr_drbg_init(&t->random);
    mbedtls_entropy_init(&t->entropy);
    int e = mbedtls_ctr_drbg_seed(&t->random, mbedtls_entropy_func, &t->entropy, NULL, 0);
    if (!e) e = mbedtls_ssl_config_defaults(&t->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (!e) {
        mbedtls_ssl_conf_rng(&t->conf, mbedtls_ctr_drbg_random, &t->random);
        mbedtls_ssl_conf_authmode(&t->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
        e = esp_crt_bundle_attach(&t->conf);
    }
    if (!e) e = mbedtls_ssl_setup(&t->ssl, &t->conf);
    if (!e) e = mbedtls_ssl_set_hostname(&t->ssl, host);
    if (!e) {
        int64_t end = esp_timer_get_time() + PATIENCE;
        mbedtls_ssl_set_bio(&t->ssl, &t->net, mbedtls_net_send, mbedtls_net_recv, NULL);
        while ((e = mbedtls_ssl_handshake(&t->ssl)) == MBEDTLS_ERR_SSL_WANT_READ || e == MBEDTLS_ERR_SSL_WANT_WRITE) {
            fd_set set;
            struct timeval wait = {.tv_sec = 1};
            FD_ZERO(&set);
            FD_SET(fd, &set);
            if (e == MBEDTLS_ERR_SSL_WANT_READ) select(fd + 1, &set, NULL, NULL, &wait);
            else select(fd + 1, NULL, &set, NULL, &wait);
            if (esp_timer_get_time() > end) break;
        }
        uint32_t wrong = mbedtls_ssl_get_verify_result(&t->ssl);
        if ((wrong && wrong != UINT32_MAX) || e == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED || e == MBEDTLS_ERR_X509_FATAL_ERROR)
            *error = "the certificate is not for this host, or nobody known has signed it";
        else if (e == MBEDTLS_ERR_SSL_WANT_READ || e == MBEDTLS_ERR_SSL_WANT_WRITE) *error = "the other side does not answer";
        else if (e && e != MBEDTLS_ERR_SSL_ALLOC_FAILED) *error = "the encryption could not be agreed on";
    }
    if (!e) {
        *error = NULL;
        return t;
    }
    tls_close(t);
    return NULL;
}

static int32_t answer(int n, const char **error)
{
    if (n >= 0) return n;
    if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE || n == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) return NET_WAIT;
    if (n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || n == MBEDTLS_ERR_SSL_CONN_EOF) return 0;
    *error = "the connection was lost";
    return NET_ERROR;
}
int32_t tls_read(void *tls, void *bytes, size_t n, const char **error)
{
    int got;
    do got = mbedtls_ssl_read(&((Tls *)tls)->ssl, bytes, n);
    while (got == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET);
    return answer(got, error);
}
/* When this answers NET_WAIT, the same bytes have to come again, and they do: see Socket>>write: */
int32_t tls_write(void *tls, const void *bytes, size_t n, const char **error)
{
    return answer(mbedtls_ssl_write(&((Tls *)tls)->ssl, bytes, n), error);
}
