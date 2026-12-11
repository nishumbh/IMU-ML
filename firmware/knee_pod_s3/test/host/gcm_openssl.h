#ifndef GCM_OPENSSL_H
#define GCM_OPENSSL_H
#include "pod_wsync.h"
int gcm_openssl_ops(pod_gcm_ops_t *ops);
void gcm_openssl_free(pod_gcm_ops_t *ops);
/* HMAC-SHA256 through OpenSSL: the stand-in for the pod's mbedTLS backend (pod_ws_set_hmac). */
void hmac_openssl(const uint8_t *key, size_t key_len, const uint8_t *msg, size_t n,
                  uint8_t out[32]);
#endif
