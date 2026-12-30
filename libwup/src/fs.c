/* fs: littlefs in the GamePad's spare copy of its language data (8 MB in one piece), and a second one for the apps' own
 * files (extra_mount, below).
 * The pad keeps its message screens (pairing, errors, low battery...: pictures, in every language) twice, like its
 * firmware: Lang1 (0x900000-0x10FFFFF) and Lang2 (0x1100000-0x18FFFFF). A selector in the power chip's EEPROM (0x1356:
 * 0 = Lang1, 1 = Lang2; see active_copy) says which one Nintendo's firmware uses; a language update would be written to the
 * other copy and the selector flipped, so which copy is in use differs from pad to pad (checked in wup-emu with every
 * flash read logged: the copy not selected is never read).
 * So the filesystem lives in the copy the pad does NOT use: the one that already holds it, or, on a pad without one,
 * the copy the selector does not name, and only if the one it names really holds Nintendo's screens. In any doubt
 * there is no filesystem, never a guess. (No language update comes to these pads: firmware 7677 is Nintendo's last.)
 * The flash is the kernel's (wupk.h). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "littlefs/lfs.h"
#include "fs.h"
typedef uint32_t u32; typedef uint8_t u8;
#include "wupk.h"                                  /* (the flash: the kernel's) */

#define MAX_BLOCKS 2048
typedef struct { struct { u32 lo, hi; } ext[3]; u8 used[MAX_BLOCKS / 8]; int used_ok; } vol_t;
static vol_t vmain, vextra;                        /* where each filesystem is: place() (tools: menu/tools/fsimage.c), extra_mount() */
static u32 block_addr(const vol_t *v, lfs_block_t b) {
    for (int i = 0; i < 3; i++) { u32 n = (v->ext[i].hi - v->ext[i].lo) >> 12; if (b < n) return v->ext[i].lo + (b << 12); b -= n; }
    return 0xffffffffu;
}
static u32 total_blocks(const vol_t *v) { u32 n = 0; for (int i = 0; i < 3; i++) n += (v->ext[i].hi - v->ext[i].lo) >> 12; return n; }

static int bd_read(const struct lfs_config *c, lfs_block_t b, lfs_off_t off, void *buf, lfs_size_t size) {
    u32 a = block_addr(c->context, b); if (a == 0xffffffffu) return LFS_ERR_IO;
    return WUPK->flash_read(a + off, buf, size) ? LFS_ERR_IO : 0;
}
/* Erasing is what writing costs on this flash: 0.24 s for each 4 KB block (the pad's Micron), so a 4 MB file took
   minutes. So: a block that is blank already is not erased again (checked: ~1 ms); and where a block's whole 64 KB
   holds nothing (used: every block the filesystem uses, from its own list, refreshed before each write and marked as
   blocks are written), those 64 KB are erased at once (~0.7 s, a 16th of the time a block): the blocks after it are
   then blank when their turn comes. A block that holds data is never erased that way. */
static void mark(vol_t *v, lfs_block_t b) { if (b < MAX_BLOCKS) v->used[b >> 3] |= (u8)(1u << (b & 7)); }
static int is_used(const vol_t *v, lfs_block_t b) { return b >= MAX_BLOCKS || (v->used[b >> 3] >> (b & 7) & 1); }
static int blank(u32 a) {
    static u32 w[64];
    for (u32 o = 0; o < 4096; o += sizeof w) {
        if (WUPK->flash_read(a + o, w, sizeof w)) return 0;
        for (unsigned k = 0; k < sizeof w / 4; k++) if (w[k] != 0xffffffffu) return 0;
    }
    return 1;
}
static int bd_prog(const struct lfs_config *c, lfs_block_t b, lfs_off_t off, const void *buf, lfs_size_t size) {
    u32 a = block_addr(c->context, b); if (a == 0xffffffffu) return LFS_ERR_IO;
    mark(c->context, b);
    return WUPK->flash_write(a + off, buf, size) ? LFS_ERR_IO : 0;
}
static int bd_erase(const struct lfs_config *c, lfs_block_t b) {
    vol_t *v = c->context; u32 a = block_addr(v, b); if (a == 0xffffffffu) return LFS_ERR_IO;
    if (blank(a)) return 0;
    lfs_block_t g = b & ~15u;                          /* (its 64 KB: the filesystem's places are 64 KB aligned) */
    if (v->used_ok && WUPK->version >= 5 && (block_addr(v, g) & 0xffffu) == 0 && block_addr(v, g + 15) == block_addr(v, g) + 15 * 4096) {
        int all_free = 1;
        for (lfs_block_t k = g; k < g + 16 && all_free; k++) all_free = !is_used(v, k);
        if (all_free) return WUPK->flash_erase64k(block_addr(v, g)) ? LFS_ERR_IO : 0;
    }
    return WUPK->flash_erase4k(a) ? LFS_ERR_IO : 0;
}
static int bd_sync(const struct lfs_config *c) { (void)c; return 0; }

/* ---- which copy: the firmware's selector, and what the two copies hold */
#define LANG1 0x900000u
#define LANG2 0x1100000u
#define LANG_SIZE 0x800000u
static int has_fs(u32 base) {                         /* littlefs's superblock: "littlefs" at +8 of block 0 or 1 */
    u8 h[16];
    for (int b = 0; b < 2; b++) {
        if (WUPK->flash_read(base + (u32)b * 4096, h, 16)) return -1;
        if (!memcmp(h + 8, "littlefs", 8)) return 1;
    }
    return 0;
}
static int has_screens(u32 base) {                    /* language data: how many pictures (the boot reader's first word), then their table */
    u32 n;
    if (WUPK->flash_read(base, &n, 4)) return 0;
    return n >= 1 && n <= 1024;
}
/* Nintendo's selector: LVC 0x3ba48 reads it from its RAM copy of the UIC EEPROM (0x1100-0x16FF, read at start-up) at
   +0x256, i.e. EEPROM 0x1356; 0x2d44e then reads Lang1 for 0, Lang2 for 1, and stops on anything else (traced in wup-emu
   with a pad's own EEPROM, 2026-11-30). Up to 2.2.0 this read 0x1256, which is the factory touchscreen calibration
   (0x1251: 35 00 1E 00 22 03 ...: screen points and their raw readings): on a pad that uses Lang2 the filesystem was
   then made in the copy Nintendo's firmware uses, and its screens and menus lost (Quick Start "preparing", #37, #40).
   -> 0 Lang1, 1 Lang2, -1 not known */
#ifndef FS_NO_FORMAT
static int active_copy(void) {
    /* read as LVC reads the EEPROM: whole 128-byte blocks on a 128-byte boundary (03 13 00 80). A one-byte read at
       0x1356 (03 13 56 01) worked in the emulator, not on a pad: it gave no selector, so no storage (2026-11-30) */
    static u8 blk[128] __attribute__((aligned(4)));
    u8 q[4] = { 0x03, 0x13, 0x00, 0x80 };
    memset(blk, 0xff, sizeof blk);
    if (WUPK->uic(q, 4, blk, sizeof blk)) return -1;
    u8 sel = blk[0x56];
    return sel <= 1 ? sel : -1;
}
#endif
static u32 misplaced;                                 /* a filesystem in the copy Nintendo uses (made by 2.2.0 or older) */
/* -> vmain. Always the copy Nintendo's firmware does NOT use (its selector, above), and only when the one it uses
   really holds its screens: in any doubt no filesystem, rather than a copy Nintendo needs formatted. A filesystem
   found in the copy in use is not mounted: the menu moves its files over (fs_mount) */
static int place(int repair) {
    (void)repair;
#ifdef FS_NO_FORMAT
    /* an app: the filesystem the menu placed, wherever it is (one copy holds it; both or none: no storage). No UIC
       traffic from apps: an app from the App Store may run under an older kernel, which sends a multi-byte UIC command
       in one burst and puts the UIC out of step (no buttons; kernel/src/uic.c). And a filesystem in the copy Nintendo
       uses is moved by the menu, before any app */
    int f1 = has_fs(LANG1), f2 = has_fs(LANG2);
    if (f1 < 0 || f2 < 0 || f1 == f2) return -1;
    u32 at = f1 == 1 ? LANG1 : LANG2;
    misplaced = 0;
    vmain.ext[0].lo = at; vmain.ext[0].hi = at + LANG_SIZE;
    return 0;
#else
    int a = active_copy();
    if (a < 0) return -1;
    u32 used = a ? LANG2 : LANG1, at = a ? LANG1 : LANG2;
    int fu = has_fs(used);
    if (fu < 0 || has_fs(at) < 0) return -1;
    misplaced = fu == 1 ? used : 0;
    if (!misplaced && !has_screens(used)) return -1;
    vmain.ext[0].lo = at; vmain.ext[0].hi = at + LANG_SIZE;
    return 0;
#endif
}

static u8 rbuf[256], pbuf[256], lbuf[64] __attribute__((aligned(4)));
/* littlefs from any thread (LFS_THREADSAFE): each of its calls under one lock. The menu's own work, its jobs on a
   thread of their own and its file sharing (lwIP's thread) all use the filesystem */
static int fs_sem = -1;
static int fs_lock(const struct lfs_config *c) { (void)c; if (fs_sem < 0) fs_sem = WUPK->sem_new(1, 1); WUPK->sem_wait(fs_sem, -1); return 0; }
static int fs_unlock(const struct lfs_config *c) { (void)c; WUPK->sem_signal(fs_sem); return 0; }
static struct lfs_config cfg = {
    .context = &vmain,
    .read = bd_read, .prog = bd_prog, .erase = bd_erase, .sync = bd_sync, .lock = fs_lock, .unlock = fs_unlock,
    .read_size = 16, .prog_size = 16, .block_size = 4096, .block_count = 0,
    .cache_size = 256, .lookahead_size = 64, .block_cycles = 500,
    .read_buffer = rbuf, .prog_buffer = pbuf, .lookahead_buffer = lbuf,
};
lfs_t fs_lfs;
static int mounted;

#ifndef FS_NO_FORMAT
/* ---- a filesystem made in the copy Nintendo uses (2.2.0 and older on a pad that uses Lang2): its files are copied
   into the spare copy, then its superblock erased, so it is never found again and Nintendo's data can be written back
   there (by the console: changing the language). Read only until that last step; a start that stops part way copies
   again from the beginning the next time. */
static u32 old_base;
static int old_read(const struct lfs_config *c, lfs_block_t b, lfs_off_t off, void *buf, lfs_size_t size) {
    (void)c; if (b >= (LANG_SIZE >> 12)) return LFS_ERR_IO;
    return WUPK->flash_read(old_base + (b << 12) + off, buf, size) ? LFS_ERR_IO : 0;
}
static int old_ro(const struct lfs_config *c, lfs_block_t b, lfs_off_t o, const void *p, lfs_size_t n) { (void)c; (void)b; (void)o; (void)p; (void)n; return LFS_ERR_IO; }
static int old_noerase(const struct lfs_config *c, lfs_block_t b) { (void)c; (void)b; return LFS_ERR_IO; }
static int old_sync(const struct lfs_config *c) { (void)c; return 0; }
static u8 orbuf[256], opbuf[256], olbuf[64] __attribute__((aligned(4)));
static u8 copybuf[4096] __attribute__((aligned(4)));
static lfs_t old_lfs;
/* the old filesystem's files into fs_lfs. A file or folder that can't be read is skipped (counted): one damaged file
   must not keep every other file, and the storage, away for good. Only a write that fails stops it (-> < 0) */
static int skipped;
static int copy_tree(const char *dir, int depth) {
    static char path[8][192];
    if (depth >= 8) { skipped++; return 0; }
    lfs_dir_t d; struct lfs_info inf; int r = 0;
    if (lfs_dir_open(&old_lfs, &d, dir)) { skipped++; return 0; }
    while (r == 0 && lfs_dir_read(&old_lfs, &d, &inf) > 0) {
        if (!strcmp(inf.name, ".") || !strcmp(inf.name, "..")) continue;
        char *p = path[depth];
        if ((unsigned)snprintf(p, sizeof path[0], "%s%s%s", dir, dir[1] ? "/" : "", inf.name) >= sizeof path[0]) { skipped++; continue; }
        if (inf.type == LFS_TYPE_DIR) {
            int m = lfs_mkdir(&fs_lfs, p);
            if (m && m != LFS_ERR_EXIST) { r = m; break; }
            r = copy_tree(p, depth + 1);
            continue;
        }
        static lfs_file_t in, out;
        static u8 ib[256], ob[256] __attribute__((aligned(4)));
        static struct lfs_file_config icfg = { .buffer = ib }, ocfg = { .buffer = ob };
        if (lfs_file_opencfg(&old_lfs, &in, p, LFS_O_RDONLY, &icfg)) { skipped++; continue; }
        if ((r = lfs_file_opencfg(&fs_lfs, &out, p, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC, &ocfg))) { lfs_file_close(&old_lfs, &in); break; }
        int bad = 0;
        for (;;) {
            lfs_ssize_t n = lfs_file_read(&old_lfs, &in, copybuf, sizeof copybuf);
            if (n <= 0) { bad = n < 0; break; }
            if (lfs_file_write(&fs_lfs, &out, copybuf, (lfs_size_t)n) != n) { r = LFS_ERR_IO; break; }
        }
        lfs_file_close(&old_lfs, &in);
        int c = lfs_file_close(&fs_lfs, &out);
        if (!r) r = c;
        if (!r && bad) { lfs_remove(&fs_lfs, p); skipped++; }   /* (half a file is worse than none) */
    }
    lfs_dir_close(&old_lfs, &d);
    return r;
}
static int fs_moved;
int fs_was_moved(void) { return fs_moved; }
/* the spare copy is mounted (fs_lfs) and empty or partly copied; -> 0 when every file is over and the old superblock gone */
static int move_misplaced(void) {
    static struct lfs_config ocfg = {
        .read = old_read, .prog = old_ro, .erase = old_noerase, .sync = old_sync, .lock = fs_lock, .unlock = fs_unlock,
        .read_size = 16, .prog_size = 16, .block_size = 4096, .block_count = LANG_SIZE >> 12,
        .cache_size = 256, .lookahead_size = 64, .block_cycles = 500,
        .read_buffer = orbuf, .prog_buffer = opbuf, .lookahead_buffer = olbuf,
    };
    old_base = misplaced;
    int r = lfs_mount(&old_lfs, &ocfg);
    if (r == 0) {
        fs__used_refresh();
        skipped = 0;
        r = copy_tree("/", 0);
        lfs_unmount(&old_lfs);
        if (skipped) { WUPK->log("fs: moving the old filesystem: some files could not be read and were left\n"); }
        if (r) return r;
    }                                                 /* (not mountable: nothing to save; its superblock still goes) */
    for (u32 b = 0; b < 2; b++) if (WUPK->flash_erase4k(misplaced + b * 4096)) return LFS_ERR_IO;
    misplaced = 0; fs_moved = 1;
    return 0;
}
#endif

/* ---- the extra filesystem (drc_selene): 4.5 MB of what Nintendo's partitions leave blank: TVcode's end with Screen1/2,
   Service's end, and the end of the language copy in use. Apps built before it know only the 8 MB above (they carry this
   file, with its size), so it holds nothing they look for themselves: the apps' own .wup files, which the menu starts,
   and the menu's downloads. Its paths are the main filesystem's, which is looked in first. Apps only read it: the kernel
   refuses their writes there (kernel/src/flash.c). */
lfs_t fs_extra;
static int extra_on;
static u8 xrbuf[256], xpbuf[256], xlbuf[64] __attribute__((aligned(4)));
static struct lfs_config xcfg = {
    .context = &vextra,
    .read = bd_read, .prog = bd_prog, .erase = bd_erase, .sync = bd_sync, .lock = fs_lock, .unlock = fs_unlock,
    .read_size = 16, .prog_size = 16, .block_size = 4096, .block_count = 0,
    .cache_size = 256, .lookahead_size = 64, .block_cycles = 500,
    .read_buffer = xrbuf, .prog_buffer = xpbuf, .lookahead_buffer = xlbuf,
};
#ifndef FS_NO_FORMAT
static int extra_format(void) {
    u8 lang = vmain.ext[0].lo == LANG1;
    memset(vextra.used, 0, sizeof vextra.used); vextra.used_ok = 0;
    if (lfs_format(&fs_extra, &xcfg) || lfs_mount(&fs_extra, &xcfg)) return -1;
    if (lfs_mkdir(&fs_extra, "/apps") || lfs_mkdir(&fs_extra, "/.get") || lfs_setattr(&fs_extra, "/", 'L', &lang, 1)) { lfs_unmount(&fs_extra); return -1; }
    return 0;
}
int fs_extra_erase(void) {                         /* (Reset) */
    if (!extra_on) return 0;
    lfs_unmount(&fs_extra);
    extra_on = extra_format() == 0;
    return extra_on ? 0 : -1;
}
#endif
static void extra_mount(void) {
    u8 lang = vmain.ext[0].lo == LANG1, was = 0xff;    /* the language copy in use (the main filesystem is in the other) */
    u32 end = (lang ? LANG2 : LANG1) + 0x6e0000u;
    vextra.ext[0].lo = 0x1a10000; vextra.ext[0].hi = 0x1c00000;
    vextra.ext[1].lo = 0x1e60000; vextra.ext[1].hi = 0x1fd0000;
    vextra.ext[2].lo = end;       vextra.ext[2].hi = end + 0x120000u;
    xcfg.block_count = total_blocks(&vextra);
    int ours = has_fs(vextra.ext[0].lo);
    if (ours < 0) return;
    if (ours && !lfs_mount(&fs_extra, &xcfg)) {
        /* (made while the pad used the other language copy: a part of it is Nintendo's now) */
        if (lfs_getattr(&fs_extra, "/", 'L', &was, 1) == 1 && was == lang) { extra_on = 1; return; }
        lfs_unmount(&fs_extra);
    }
#ifndef FS_NO_FORMAT
    /* made only where every byte is blank: another pad may keep something there. (About a second, once) */
    for (u32 b = ours ? ((0x1c00000 - 0x1a10000) + (0x1fd0000 - 0x1e60000)) >> 12 : 0; b < xcfg.block_count; b++)
        if (!blank(block_addr(&vextra, b))) { WUPK->log("fs: no extra storage: its place is not blank\n"); return; }
    extra_on = extra_format() == 0;
#endif
}
/* which filesystem has path: the main one if neither */
lfs_t *fs_at(const char *path) {
    struct lfs_info i;
    return extra_on && lfs_stat(&fs_lfs, path, &i) == LFS_ERR_NOENT && !lfs_stat(&fs_extra, path, &i) ? &fs_extra : &fs_lfs;
}
int fs_extra_ok(void) { return extra_on; }

int fs_mount(int *formatted) {
    *formatted = 0;
    if (place(1)) return LFS_ERR_IO;                  /* (which copy is the spare is not known: nothing is touched) */
    cfg.block_count = total_blocks(&vmain);
#ifdef FS_NO_FORMAT
    if (misplaced) return LFS_ERR_IO;                 /* (the menu moves it first) */
    int r = lfs_mount(&fs_lfs, &cfg);
    if (r) return r;                                  /* apps never format: only the menu may */
#else
    int r;
    if (misplaced) {                                  /* a fresh filesystem in the spare copy, the old one's files into it */
        if ((r = lfs_format(&fs_lfs, &cfg)) || (r = lfs_mount(&fs_lfs, &cfg))) return r;
        mounted = 1;                                  /* (for fs__used_refresh while copying) */
        r = move_misplaced();
        if (r) { lfs_unmount(&fs_lfs); mounted = 0; return r; }
    } else r = lfs_mount(&fs_lfs, &cfg);
#endif
    if (r) {                                          /* first use: an empty filesystem */
        r = lfs_format(&fs_lfs, &cfg);
        if (r) return r;
        r = lfs_mount(&fs_lfs, &cfg);
        if (r) return r;
        *formatted = 1;
    }
    lfs_mkdir(&fs_lfs, "/apps");
    lfs_mkdir(&fs_lfs, "/save");
    mounted = 1;
    vmain.used_ok = 0;                                /* (what the filesystem uses: found before a write, below: finding
                                                         it reads a little of every block of every file, a fifth of a
                                                         second at every app's start for a map only writes use) */
#ifndef FS_NO_FORMAT
    extra_mount();                                    /* (an app: when it starts another one kept there, fs_read) */
#endif
    return 0;
}
static int used_cb(void *d, lfs_block_t b) { mark(d, b); return 0; }
void fs__used_refresh(void) {                         /* (before writing: what the filesystem uses now, bd_erase) */
    if (!mounted || cfg.block_count > MAX_BLOCKS) { vmain.used_ok = 0; return; }
    memset(vmain.used, 0, sizeof vmain.used);
    vmain.used_ok = lfs_fs_traverse(&fs_lfs, used_cb, &vmain) == 0;
}
#ifndef FS_NO_FORMAT
static void extra_used_refresh(void) {
    memset(vextra.used, 0, sizeof vextra.used);
    vextra.used_ok = lfs_fs_traverse(&fs_extra, used_cb, &vextra) == 0;
}
#endif
#ifndef FS_NO_FORMAT
int fs_erase(void (*tick)(void)) {                    /* an empty filesystem (the menu, when there is none to walk); mounted again
                                                         at the next start. The old blocks are not erased one by one (minutes):
                                                         they are free, and erased as they are used again */
    (void)tick;
    if (!vmain.ext[0].lo && place(0)) return LFS_ERR_IO;    /* (never mounted: where it would be; not known: nothing touched) */
    if (mounted) { lfs_unmount(&fs_lfs); mounted = 0; }
    if (misplaced) {                                  /* (Reset: an old one in the copy in use goes too, unmoved) */
        for (u32 b = 0; b < 2; b++) if (WUPK->flash_erase4k(misplaced + b * 4096)) return LFS_ERR_IO;
        misplaced = 0;
    }
    cfg.block_count = total_blocks(&vmain);
    return lfs_format(&fs_lfs, &cfg);
}
#endif
int fs_ok(void) { return mounted; }
int fs_flash_read(u32 addr, void *dst, u32 len) { return WUPK->flash_read(addr, dst, len) ? -1 : 0; }   /* raw flash */
static u32 used_kb(lfs_t *f) { lfs_ssize_t n = lfs_fs_size(f); return n < 0 ? 0 : (u32)n * 4; }
u32 fs_size_kb(void) { return (cfg.block_count + (extra_on ? xcfg.block_count : 0)) * 4; }
u32 fs_used_kb(void) { return (mounted ? used_kb(&fs_lfs) : 0) + (extra_on ? used_kb(&fs_extra) : 0); }
static u32 free_kb(lfs_t *f) {
    const struct lfs_config *c = f == &fs_extra ? &xcfg : &cfg;
    if (f == &fs_extra ? !extra_on : !mounted) return 0;
    u32 n = used_kb(f); return n < c->block_count * 4 ? c->block_count * 4 - n : 0;
}
u32 fs_free_kb(void) { u32 a = free_kb(&fs_lfs), b = free_kb(&fs_extra); return a > b ? a : b; }

static u8 fbuf[256] __attribute__((aligned(4)));
static struct lfs_file_config fcfg = { .buffer = fbuf };
int fs_read(const char *path, u32 off, void *dst, u32 len) {
    if (!mounted) return LFS_ERR_IO;                  /* (unmounted, fs_lfs has no config: lfs would call through NULL) */
    lfs_t *v = &fs_lfs;
    lfs_file_t f; int r = lfs_file_opencfg(v, &f, path, LFS_O_RDONLY, &fcfg);
#ifdef FS_NO_FORMAT
    static int tried;
    if (r == LFS_ERR_NOENT && !tried) { tried = 1; extra_mount(); }
#endif
    if (r == LFS_ERR_NOENT && extra_on) { v = &fs_extra; r = lfs_file_opencfg(v, &f, path, LFS_O_RDONLY, &fcfg); }
    if (r) return r;
    if (off) lfs_file_seek(v, &f, off, LFS_SEEK_SET);
    lfs_ssize_t n = lfs_file_read(v, &f, dst, len);
    lfs_file_close(v, &f);
    return (int)n;
}
int fs_write(const char *path, const void *src, u32 len) {
    if (!mounted) return LFS_ERR_IO;
    fs__used_refresh();
    lfs_file_t f; int r = lfs_file_opencfg(&fs_lfs, &f, path, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC, &fcfg);
    if (r) return r;
    lfs_ssize_t n = lfs_file_write(&fs_lfs, &f, src, len);
    r = lfs_file_close(&fs_lfs, &f);
    return n < 0 ? (int)n : r ? r : (int)n;
}
int fs_remove(const char *path) {                     /* (a folder: only when it is empty in both) */
    if (!mounted) return LFS_ERR_IO;
    int x = LFS_ERR_NOENT;
#ifndef FS_NO_FORMAT
    if (extra_on && (x = lfs_remove(&fs_extra, path)) && x != LFS_ERR_NOENT) return x;
#endif
    int r = lfs_remove(&fs_lfs, path);
    return r == LFS_ERR_NOENT ? x : r;
}
#ifndef FS_NO_FORMAT
static void extra_parent(const char *path) {          /* the folder above path */
    char p[192]; const char *e = strrchr(path, '/');
    if (!e || e == path || (size_t)(e - path) >= sizeof p) return;
    memcpy(p, path, (size_t)(e - path)); p[e - path] = 0;
    for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; lfs_mkdir(&fs_extra, p); *s = '/'; }
    lfs_mkdir(&fs_extra, p);
}
int fs_rename(const char *from, const char *to) {     /* a file where it is; a folder in both */
    struct lfs_info i;
    if (!extra_on) return lfs_rename(&fs_lfs, from, to);
    if (!strcmp(from, to)) return 0;
    if (!lfs_stat(&fs_lfs, from, &i) && i.type == LFS_TYPE_DIR) {
        int r = lfs_remove(&fs_extra, to), x = !lfs_stat(&fs_extra, from, &i);
        if (r && r != LFS_ERR_NOENT) return r;
        if (x) { extra_parent(to); if ((r = lfs_rename(&fs_extra, from, to))) return r; }
        r = lfs_rename(&fs_lfs, from, to);
        if (r && x) lfs_rename(&fs_extra, to, from);
        return r;
    }
    lfs_t *v = fs_at(from);
    if (v == &fs_extra) extra_parent(to);
    int r = lfs_rename(v, from, to);
    if (!r) lfs_remove(v == &fs_extra ? &fs_lfs : &fs_extra, to);   /* (what it replaces) */
    return r;
}
int fs_extra_room(u32 bytes) { return extra_on && free_kb(&fs_extra) >= bytes / 1024 + 64; }
/* a file to the extra filesystem. The copy is read back before the original goes; a start cut short in between leaves
   the original, or both (the main one is then used, and moved again) */
int fs_to_extra(const char *path) {
    static lfs_file_t in, out;
    static u8 ib[256], ob[256] __attribute__((aligned(4))), back[4096];
    static struct lfs_file_config icfg = { .buffer = ib }, ocfg = { .buffer = ob };
    static const char tmp[] = "/.get/moving";
    if (!extra_on) return LFS_ERR_IO;
    extra_used_refresh();
    int r = lfs_file_opencfg(&fs_lfs, &in, path, LFS_O_RDONLY, &icfg);
    if (r) return r;
    if ((r = lfs_file_opencfg(&fs_extra, &out, tmp, LFS_O_RDWR | LFS_O_CREAT | LFS_O_TRUNC, &ocfg))) { lfs_file_close(&fs_lfs, &in); return r; }
    lfs_ssize_t n;
    while ((n = lfs_file_read(&fs_lfs, &in, copybuf, sizeof copybuf)) > 0 && !r) if (lfs_file_write(&fs_extra, &out, copybuf, (lfs_size_t)n) != n) r = LFS_ERR_NOSPC;
    if (n < 0) r = n;
    int c = lfs_file_close(&fs_extra, &out);
    if (!r) r = c;
    if (!r && !(r = lfs_file_opencfg(&fs_extra, &out, tmp, LFS_O_RDONLY, &ocfg))) {
        if (lfs_file_size(&fs_extra, &out) != lfs_file_size(&fs_lfs, &in) || lfs_file_seek(&fs_lfs, &in, 0, LFS_SEEK_SET) < 0) r = LFS_ERR_CORRUPT;
        while (!r && (n = lfs_file_read(&fs_lfs, &in, copybuf, sizeof copybuf)) != 0)
            if (n < 0 || lfs_file_read(&fs_extra, &out, back, (lfs_size_t)n) != n || memcmp(copybuf, back, (size_t)n)) r = LFS_ERR_CORRUPT;
        lfs_file_close(&fs_extra, &out);
    }
    lfs_file_close(&fs_lfs, &in);
    if (!r) { extra_parent(path); r = lfs_rename(&fs_extra, tmp, path); }
    if (r) { lfs_remove(&fs_extra, tmp); return r; }
    return lfs_remove(&fs_lfs, path);
}
#endif
/* one file written piece by piece (wuplink receiving a large app) */
static lfs_file_t sf; static int sf_open; static lfs_t *sf_fs;
static u8 sbuf[256] __attribute__((aligned(4)));
static struct lfs_file_config scfg = { .buffer = sbuf };
int fs_stream_open(const char *path, u32 size) {
    if (!mounted) return LFS_ERR_IO;
    if (sf_open) { lfs_file_close(sf_fs, &sf); sf_open = 0; }
    sf_fs = &fs_lfs;
#ifndef FS_NO_FORMAT
    /* an app or a download that only fits the extra storage goes there; a file written here replaces a copy there */
    const char *dot = strrchr(path, '.');
    if (extra_on && size && ((dot && !strcmp(dot, ".wup")) || !strncmp(path, "/.get/", 6)) && free_kb(&fs_lfs) < size / 1024 + 64 && fs_extra_room(size)) {
        sf_fs = &fs_extra; extra_parent(path); extra_used_refresh();
        lfs_remove(&fs_lfs, path);
    } else if (extra_on) lfs_remove(&fs_extra, path);
#else
    (void)size;
#endif
    if (sf_fs == &fs_lfs) fs__used_refresh();
    int r = lfs_file_opencfg(sf_fs, &sf, path, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC, &scfg);
    sf_open = r == 0;
    return r;
}
int fs_stream_write(const void *src, u32 len) {
    if (!sf_open) return -1;
    lfs_ssize_t n = lfs_file_write(sf_fs, &sf, src, len);
    return n == (lfs_ssize_t)len ? 0 : n < 0 ? (int)n : -1;   /* (littlefs's error, or -1: written short) */
}
int fs_stream_close(void) {
    if (!sf_open) return -1;
    sf_open = 0;
    return lfs_file_close(sf_fs, &sf);
}
int fs_filesize(const char *path) { if (!mounted) return LFS_ERR_IO; struct lfs_info i; int r = lfs_stat(fs_at(path), path, &i); return r ? r : (int)i.size; }
