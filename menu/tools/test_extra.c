/* test_extra: libwup/src/fs.c and menu/app/apps.c over a flash image in a file, one step for each run, as one start of
 * the pad. Run by test_extra.py, which has the checks between the steps. CUT=n: the power goes at the n-th write. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include "wupk.h"
#undef WUPK
static const wupk_t fake;
#define WUPK (&fake)
#include "../../libwup/src/fs.c"
#include "../app/apps.c"
#ifdef FS_NO_FORMAT                                   /* (the menu's: an app has neither) */
int fs_extra_room(u32 n) { (void)n; return 0; }
int fs_to_extra(const char *p) { (void)p; return -1; }
#endif

static u8 *flash; static int cut = -1, nwrites;
static void power(u32 a, const void *p, u32 n) {      /* the last write is half done */
    if (++nwrites != cut) return;
    if (p) for (u32 i = 0; i < n / 2; i++) flash[a + i] &= ((const u8 *)p)[i]; else memset(flash + a, 0xff, n / 2);
    _exit(9);
}
static int f_read(u32 a, void *p, u32 n) { memcpy(p, flash + a, n); return 0; }
static int f_write(u32 a, const void *p, u32 n) {
    power(a, p, n);
    for (u32 i = 0; i < n; i++) { u8 b = ((const u8 *)p)[i]; if ((flash[a + i] & b) != b) { printf("program over data at %x\n", a + i); _exit(3); } flash[a + i] &= b; }
    return 0;
}
static int erase(u32 a, u32 n) { if (a & (n - 1)) _exit(4); power(a, 0, n); memset(flash + a, 0xff, n); return 0; }
static int f_e4(u32 a) { return erase(a, 4096); }
static int f_e64(u32 a) { return erase(a, 65536); }
static int f_uic(const u8 *o, int no, u8 *in, int n) { (void)o; (void)no; memset(in, 0xff, (size_t)n); in[0x56] = (u8)atoi(getenv("SEL") ? getenv("SEL") : "0"); return 0; }
static int held;
static int s_new(int a, int b) { (void)a; (void)b; return 0; }
static int s_wait(int a, int b) { (void)a; (void)b; if (held++) { printf("deadlock\n"); _exit(5); } return 0; }
static void s_sig(int a) { (void)a; held--; }
static void f_log(const char *s) { fputs(s, stderr); }
static const wupk_t fake = { .version = WUPK_VERSION, .flash_read = f_read, .flash_write = f_write, .flash_erase4k = f_e4,
    .flash_erase64k = f_e64, .uic = f_uic, .sem_new = s_new, .sem_wait = s_wait, .sem_signal = s_sig, .log = f_log };

static void put(const char *path, u32 code, int icon, u32 more, u8 seed) {   /* an app file */
    u32 end = (sizeof(wup_hdr_t) + code + 3) & ~3u, n = end + (icon ? WUP_ICON * WUP_ICON * 2 : 0) + more;
    u8 *b = malloc(n); for (u32 i = 0; i < n; i++) b[i] = (u8)(i * 7 + (i >> 9) + seed);
    wup_hdr_t h = { .magic = WUP_MAGIC, .hdr_size = sizeof h, .code_off = sizeof h, .code_size = code, .icon_off = icon ? end : 0, .icon_w = icon ? 64 : 0, .icon_h = icon ? 64 : 0, .name = "t" };
    memcpy(b, &h, sizeof h);
    char d[96]; strcpy(d, path); *strrchr(d, '/') = 0; lfs_mkdir(&fs_lfs, d);
    int r = fs_stream_open(path, n); for (u32 o = 0; !r && o < n; o += 1000) r = fs_stream_write(b + o, n - o < 1000 ? n - o : 1000);
    if (!r) r = fs_stream_close();
    if (r) printf("put %s failed %d\n", path, r);
    free(b);
}
static u32 sum(const char *p) { static u8 b[1 << 21]; int n = fs_read(p, 0, b, sizeof b); u32 h = 5381; for (int i = 0; i < n; i++) h = h * 33 + b[i]; return n < 0 ? 0 : h; }
int main(int c, char **v) {
    int fd = open(v[1], O_RDWR); flash = mmap(0, 0x2000000, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (getenv("CUT")) cut = atoi(getenv("CUT"));
    int f = 0, m = fs_mount(&f);
    for (int i = 2; i < c; i++) {
        char *s = v[i];
        if (!strcmp(s, "put")) { put("/apps/one/one.wup", 300000, 1, 0, 1); put("/apps/two/two.wup", 50001, 0, 0, 2); put("/apps/two/core.wup", 9000, 0, 0, 3); put("/apps/own/own.wup", 9000, 1, 5000, 4); fs_write("/apps/one/save.dat", "hello", 5); }
#ifndef FS_NO_FORMAT
        else if (!strcmp(s, "move")) { apps_scan(); apps_move(); }
        else if (!strcmp(s, "update")) put("/apps/one/one.wup", 200000, 1, 0, 9);
        else if (!strcmp(s, "fill")) { static u8 z[65536]; char p[32]; for (int k = 0; free_kb(&fs_lfs) > 200; k++) { snprintf(p, 32, "/save/r%d", k); if (fs_write(p, z, sizeof z) < 0) break; } }
        else if (!strcmp(s, "big")) put("/apps/big/big.wup", 700000, 1, 0, 6);
        else if (!strcmp(s, "ren")) printf("ren %d ", fs_rename("/apps/one", "/apps/uno"));
        else if (!strcmp(s, "rmdir")) printf("rmdir %d ", fs_remove("/apps/one"));
        else if (!strcmp(s, "del")) { apps_scan(); for (int k = 0; k < apps_count; k++) if (!strncmp(apps_list[k].path, "/apps/one/", 10)) printf("del %d ", apps_delete(k)); }
        else if (!strcmp(s, "mainrm")) { lfs_remove(&fs_lfs, "/apps/one/save.dat"); lfs_remove(&fs_lfs, "/apps/one"); }
        else if (!strcmp(s, "erase")) printf("erase %d ", fs_extra_erase());
#endif
    }
    printf("m%d f%d x%d size%u", m, f, extra_on, fs_size_kb());
    if (!m) { apps_scan(); for (int i = 0; i < apps_count; i++) printf(" %s:%c:%x", apps_list[i].path + 6, fs_at(apps_list[i].path) == &fs_extra ? 'X' : 'M', sum(apps_list[i].path)); }
    char t[6] = ""; fs_read("/apps/one/save.dat", 0, t, 5);
    printf(" one=%x save=%s writes=%d\n", sum("/apps/one/one.wup"), t, nwrites);
    return 0;
}
