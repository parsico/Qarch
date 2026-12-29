#ifndef QARCH_PUSH_CLIENT_H
#define QARCH_PUSH_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct QPushMessage {
    char id[64];
    char sender_id[48];
    char target_id[48];
    char type[32];      /* "profile" or "subscription" */
    char title[128];
    char payload[8192]; /* Decrypted URI, JSON, or Sub URL */
    int64_t created_at;
} QPushMessage;

/* Encrypt/decrypt payload with key derived from sender_id + target_id */
bool qpush_encrypt_payload(const char *sender_id, const char *target_id, const char *in_plain, char *out_cipher, size_t out_cap);
bool qpush_decrypt_payload(const char *sender_id, const char *target_id, const char *in_cipher, char *out_plain, size_t out_cap);

/* Send an encrypted profile or subscription to target_id via relay PHP */
bool qpush_send(const char *relay_url,
                const char *sender_id,
                const char *target_id,
                const char *type,
                const char *title,
                const char *plain_payload,
                char *out_err,
                size_t err_cap);

/* Fetch and decrypt pending messages for target_id from relay PHP */
int qpush_receive(const char *relay_url,
                  const char *target_id,
                  QPushMessage *out_msgs,
                  int max_msgs,
                  char *out_err,
                  size_t err_cap);

/* Acknowledge and delete message from relay after processing */
bool qpush_ack(const char *relay_url,
               const char *target_id,
               const char *msg_id,
               char *out_err,
               size_t err_cap);

#ifdef __cplusplus
}
#endif

#endif /* QARCH_PUSH_CLIENT_H */
