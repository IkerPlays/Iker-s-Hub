/* The catalog and release JSON formats. Portable. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAX_SHOTS 4

typedef struct {
    char url[768];
    uint64_t size;
} Download;

typedef struct {
    char id[48];
    char name[96];
    char author[64];
    char description[640];
    char version[48]; /* empty when unknown */
    int type;         /* 0 game, 1 app */
    bool official;    /* true = Iker's */
    Download cia;     /* url empty when missing */
    Download dsx;
    uint32_t count;   /* times downloaded */
    uint32_t likes, dislikes;
    char updated[32]; /* ISO date, "" when unknown */
    char slug[72];    /* the name in its web address */
    char category[16];
    bool featured;    /* the pick of the week */
    bool hasRepo;     /* older releases can be asked for */
    char skip[48];    /* set when an older version is chosen on purpose */
    /* on the heap, NULL when there is none */
    char *icon;
    char *shots[MAX_SHOTS];
    char *notes;      /* what is new in this version */
} Item;

typedef struct {
    Item *items;
    int count;
} Catalog;

bool catalog_parse(const char *json, Catalog *out);
void catalog_free(Catalog *catalog);

/* The list of /api/versions: every release with something to install. */
#define MAX_VERSIONS 30

typedef struct {
    char version[48];
    char date[12]; /* 2026-01-31 */
    Download cia, dsx;
} Version;

/* how many were read; -1 if it is not such a list */
int versions_parse(const char *json, Version *out, int max);
/* A GitHub release, or a list of releases (the newest version wins):
   its tag plus the .cia and .3dsx assets. */
bool release_parse(const char *json, char *tag, size_t tagSize, Download *cia, Download *dsx);
/* Copies a string without cutting a UTF-8 character in half. */
void utf8_copy(char *out, size_t size, const char *in);
