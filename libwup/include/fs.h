#pragma once
#include <stdint.h>
#include "littlefs/lfs.h"
#ifdef __cplusplus                                   /* (C++ apps: these are C) */
extern "C" {
#endif

extern lfs_t fs_lfs;                 /* for directory walks (file sharing, app list) */
extern lfs_t fs_extra;               /* the extra storage (fs.c): apps' .wup files, under the same paths; the menu's, if fs_extra_ok */
int fs_extra_ok(void);
lfs_t *fs_at(const char *path);      /* the one that has path (fs_lfs if neither) */
int fs_rename(const char *from, const char *to), fs_to_extra(const char *path), fs_extra_room(uint32_t bytes), fs_extra_erase(void);   /* (the menu only) */
int fs_mount(int *formatted);        /* mounts, formatting the first time; creates /apps and /save */
int fs_erase(void (*tick)(void));    /* everything gone: an empty filesystem, unmounted (the menu only; 0 = done) */
int fs_ok(void);
int fs_was_moved(void);                /* the menu: 1 when this start moved a filesystem out of the language copy Nintendo uses (2.2.0 and older) */
int fs_flash_read(uint32_t addr, void *dst, uint32_t len);   /* raw flash (up to 4096 bytes): 0 = read */
uint32_t fs_size_kb(void), fs_used_kb(void);                            /* both together */
uint32_t fs_free_kb(void);                                              /* the larger free part: one file must fit in one */
int fs_read(const char *path, uint32_t off, void *dst, uint32_t len);   /* bytes read or < 0 */
int fs_write(const char *path, const void *src, uint32_t len);          /* whole file */
int fs_remove(const char *path);
void fs__used_refresh(void);                                            /* (libwup: before writing) */
int fs_stream_open(const char *path, uint32_t size);                    /* write one file in pieces (size: 0 if not known) */
int fs_stream_write(const void *src, uint32_t len);                     /* 0 or < 0 */
int fs_stream_close(void);
int fs_filesize(const char *path);

#ifdef __cplusplus
}
#endif
