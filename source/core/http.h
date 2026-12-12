/* The few lines of HTTP the upload page needs. Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char method[8];
    char path[16];
    char name[256];  /* ?name=, decoded and safe for a file */
    char code[8];    /* ?code= */
    uint64_t length; /* Content-Length, 0 if none */
    bool hasLength;
} HttpRequest;

/* head is the request up to the empty line. false if it is not understood. */
bool http_parse(const char *head, HttpRequest *out);
