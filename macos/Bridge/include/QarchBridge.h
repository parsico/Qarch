#ifndef QARCH_BRIDGE_H
#define QARCH_BRIDGE_H
int qm_is_subscription(const char *text);
/* Returned UTF-8 JSON is owned by the caller. */
char *qm_import(const char *text);
void qm_free(char *text);
#endif
