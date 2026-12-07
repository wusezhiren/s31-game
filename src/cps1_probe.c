/*
 * CPS1 目录探测与 POSIX/stdio 文件系统桥接模块
 * 不依赖任何板级（ESP-IDF）符号，可独立链接至 game_catalog_test 与宿主机测试。
 */

#include "s31/cps1.h"
#include "cps1.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static int cps_io_list_dir(void *ctx, const char *dir, cps_dir_cb cb, void *arg)
{
    (void)ctx;
    DIR *d = opendir(dir);
    if (!d) {
        return 0;
    }
    struct dirent *ent;
    char full_path[512];
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        int n = snprintf(full_path, sizeof(full_path), "%s/%s", dir, ent->d_name);
        if (n < 0 || (size_t)n >= sizeof(full_path)) {
            continue;
        }
        struct stat st;
        if (stat(full_path, &st) != 0) {
            continue;
        }
        cb(arg, ent->d_name, (uint32_t)st.st_size, S_ISDIR(st.st_mode) ? 1 : 0);
    }
    closedir(d);
    return 1;
}

static void *cps_io_open(void *ctx, const char *path)
{
    (void)ctx;
    FILE *fp = fopen(path, "rb");
    if (fp) {
        /* 使用无缓冲流降低 SD 卡扇区频繁 seek 时的内存与重读开销 */
        setvbuf(fp, NULL, _IONBF, 0);
    }
    return fp;
}

static uint32_t cps_io_size(void *ctx, void *file)
{
    (void)ctx;
    FILE *fp = (FILE *)file;
    if (!fp) {
        return 0;
    }
    long cur = ftell(fp);
    if (fseek(fp, 0, SEEK_END) != 0) {
        return 0;
    }
    long end = ftell(fp);
    if (cur >= 0) {
        fseek(fp, cur, SEEK_SET);
    }
    return end > 0 ? (uint32_t)end : 0u;
}

static int cps_io_read_at(void *ctx, void *file, uint32_t offset, void *buf, uint32_t len)
{
    (void)ctx;
    FILE *fp = (FILE *)file;
    if (!fp || fseek(fp, (long)offset, SEEK_SET) != 0) {
        return -1;
    }
    size_t n = fread(buf, 1, len, fp);
    return (int)n;
}

static void cps_io_close(void *ctx, void *file)
{
    (void)ctx;
    if (file) {
        fclose((FILE *)file);
    }
}

static void *cps_io_alloc(void *ctx, uint32_t size)
{
    (void)ctx;
    return malloc(size ? size : 1u);
}

static void cps_io_free(void *ctx, void *p)
{
    (void)ctx;
    free(p);
}

void s31_cps1_init_stdio_io(void *io_out)
{
    cps_io_t *io = (cps_io_t *)io_out;
    if (!io) {
        return;
    }
    io->ctx = NULL;
    io->list_dir = cps_io_list_dir;
    io->open = cps_io_open;
    io->size = cps_io_size;
    io->read_at = cps_io_read_at;
    io->close = cps_io_close;
    io->alloc = cps_io_alloc;
    io->free = cps_io_free;
}

static void split_parent_and_stem(const char *zip_path, char *dir_out, size_t dir_cap,
                                  char *stem_out, size_t stem_cap)
{
    const char *slash = strrchr(zip_path, '/');
    const char *bslash = strrchr(zip_path, '\\');
    const char *sep = slash > bslash ? slash : bslash;
    const char *base = sep ? sep + 1 : zip_path;

    if (sep && (size_t)(sep - zip_path) > 0) {
        size_t dlen = (size_t)(sep - zip_path);
        if (dlen >= dir_cap) dlen = dir_cap - 1u;
        memcpy(dir_out, zip_path, dlen);
        dir_out[dlen] = '\0';
    } else if (sep == zip_path) {
        snprintf(dir_out, dir_cap, "/");
    } else {
        snprintf(dir_out, dir_cap, ".");
    }

    const char *dot = strrchr(base, '.');
    size_t slen = dot ? (size_t)(dot - base) : strlen(base);
    if (slen >= stem_cap) slen = stem_cap - 1u;
    memcpy(stem_out, base, slen);
    stem_out[slen] = '\0';
}

bool s31_cps1_probe_zip(const char *zip_path, int *out_set, int *out_variant)
{
    if (!zip_path || !*zip_path) {
        return false;
    }
    const char *ext = strrchr(zip_path, '.');
    if (!ext || strcasecmp(ext, ".zip") != 0) {
        return false;
    }

    cps_io_t io;
    s31_cps1_init_stdio_io(&io);

    /* 第一步：仅解析该 ZIP 的中央目录，快速匹配 merged / non-merged 及仅缺 dl-1425 的 QSound 集合 */
    int set = -1;
    int variant = -1;
    int missing_dsp_only = 0;
    if (cps_probe_zip_single(&io, zip_path, &set, &variant, &missing_dsp_only)) {
        if (out_set) *out_set = set;
        if (out_variant) *out_variant = variant;
        return true;
    }

    /* 第二步：按文件名匹配 split clone / parent set（如 sf2ce.zip 或 ffightj.zip 需同目录父集补齐） */
    char dir[256];
    char stem[128];
    split_parent_and_stem(zip_path, dir, sizeof(dir), stem, sizeof(stem));
    if (strcasecmp(stem, "qsound") == 0) {
        return false;
    }

    for (int s = 0; s < CPS_SET_COUNT; s++) {
        const cps_set_info_t *info = &cps_sets[s];
        int hint_v = -1;
        if (strcasecmp(stem, info->mameset) == 0) {
            hint_v = 0;
        } else {
            for (int v = 0; v < info->nvariants; v++) {
                if (strcasecmp(stem, info->variant_set[v]) == 0) {
                    hint_v = v;
                    break;
                }
            }
        }
        if (hint_v < 0) {
            continue;
        }
        const cps_files_t found = cps_probe((cps_set_id_t)s, &io, dir);
        int matched_v = cps_variant_found((cps_set_id_t)s, found);
        if (matched_v < 0 && info->hw[hint_v].qsound) {
            const cps_files_t want_nodsp = cps_parts_files(
                (cps_set_id_t)s, hint_v, ((1u << CPS_P_COUNT) - 1u) & ~(1u << CPS_P_DSP));
            if (want_nodsp && (found & want_nodsp) == want_nodsp) {
                matched_v = hint_v;
            }
        }
        if (matched_v >= 0) {
            if (out_set) *out_set = s;
            if (out_variant) *out_variant = matched_v;
            return true;
        }
    }
    return false;
}
