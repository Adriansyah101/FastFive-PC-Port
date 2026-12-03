#ifndef FASTFIVE_UPDATE_H
#define FASTFIVE_UPDATE_H

#include <stddef.h>

#define UPDATE_TAG_MAX   32
#define UPDATE_NOTES_MAX 1200
#define UPDATE_NOTES_BUF (UPDATE_NOTES_MAX * 2)
#define UPDATE_URL_MAX   512

typedef struct {
    char tag[UPDATE_TAG_MAX];
    char notes[UPDATE_NOTES_BUF];
    char url[UPDATE_URL_MAX];
    long size;
} update_release;

int update_newer(const char *tag, const char *than);
void update_notes(const char *markdown, char *out, size_t n);
int update_parse(const char *json, const char *asset_suffix, update_release *r);

int update_archive_ok(const void *data, size_t n);
int update_unpack(const char *exe_dir, const void *data, size_t n);
int update_install(const char *exe_dir, int argc, char **argv);
void update_clean(const char *exe_dir);
int update_failed(const char *exe_dir);

#endif
