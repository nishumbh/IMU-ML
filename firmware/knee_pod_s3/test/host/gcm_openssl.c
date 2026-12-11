/* Host-only AES-256-GCM ops for pod_wsync (OpenSSL EVP). The pod uses mbedTLS instead
 * (src/wifi_sync.cpp); both must pass pod_ws_gcm_selftest and the Python vectors. */
#include <openssl/hmac.h>
#include <string.h>
#include "gcm_openssl.h"

#include <openssl/evp.h>

static int o_start(void *ctx, const uint8_t key[32], const uint8_t iv[12], const uint8_t *aad,
                   size_t aad_len) {
    EVP_CIPHER_CTX *c = (EVP_CIPHER_CTX *)ctx;
    int out = 0;
    if (EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) return -1;
    if (EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) != 1) return -1;
    if (EVP_EncryptInit_ex(c, NULL, NULL, key, iv) != 1) return -1;
    if (aad_len && EVP_EncryptUpdate(c, NULL, &out, aad, (int)aad_len) != 1) return -1;
    return 0;
}

static int o_update(void *ctx, const uint8_t *in, size_t n, uint8_t *out, size_t out_cap,
                    size_t *out_len) {
    int w = 0;
    if (out_cap < n) return -1;
    if (EVP_EncryptUpdate((EVP_CIPHER_CTX *)ctx, out, &w, in, (int)n) != 1) return -1;
    *out_len = (size_t)w;
    return 0;
}

static int o_finish(void *ctx, uint8_t *out, size_t out_cap, size_t *out_len, uint8_t tag[16]) {
    int w = 0;
    (void)out_cap;
    if (EVP_EncryptFinal_ex((EVP_CIPHER_CTX *)ctx, out, &w) != 1) return -1;
    if (EVP_CIPHER_CTX_ctrl((EVP_CIPHER_CTX *)ctx, EVP_CTRL_GCM_GET_TAG, 16, tag) != 1) return -1;
    *out_len = (size_t)w;
    return 0;
}

int gcm_openssl_ops(pod_gcm_ops_t *ops) {
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    if (!c) return -1;
    ops->ctx = c;
    ops->start = o_start;
    ops->update = o_update;
    ops->finish = o_finish;
    return 0;
}

void gcm_openssl_free(pod_gcm_ops_t *ops) {
    if (ops->ctx) EVP_CIPHER_CTX_free((EVP_CIPHER_CTX *)ops->ctx);
    ops->ctx = NULL;
}

void hmac_openssl(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t n,
                  uint8_t out[32]) {
    unsigned int len = 32;
    if (!HMAC(EVP_sha256(), key, (int)key_len, msg, n, out, &len) || len != 32) memset(out, 0, 32);
}
