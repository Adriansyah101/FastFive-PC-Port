#ifndef FASTFIVE_HTTP_H
#define FASTFIVE_HTTP_H

#define HTTP_OK            200
#define HTTP_NOT_FOUND     404
#define HTTP_CONFLICT      409

typedef struct {
    char *buf;
    int len, cap, max;
    volatile long *got, *cancel;
} http_body;

typedef struct {
    const char *agent;
    int timeout_ms, total_ms;
} http_options;

int http_load(void);
int http_do(const char *method, const char *url, const char *body, http_body *out, const http_options *opt);

#endif
