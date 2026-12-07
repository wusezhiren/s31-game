#include "s31/zip.h"
#include "s31/save_path.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ZIP_LOCAL_SIG 0x04034b50u
#define ZIP_CD_SIG 0x02014b50u
#define ZIP_EOCD_SIG 0x06054b50u
#define ZIP_INBUF_SIZE 4096u

static uint16_t read_le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static const char *zip_basename(const char *path)
{
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *sep = s1;
    if (s2 && (!sep || s2 > sep)) sep = s2;
    return sep ? sep + 1 : path;
}

static bool ascii_ieq(const char *a, const char *b)
{
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

/* 规范霍夫曼表，最多支持 288 符号、15 位码长 */
typedef struct {
    uint16_t counts[16];
    uint16_t symbols[288];
} inflate_huff_t;

/* 将流式输入与霍夫曼解码状态集中分配在堆上，避免占用任务栈空间 */
typedef struct {
    FILE *file;
    uint32_t comp_rem;
    size_t buf_pos;
    size_t buf_len;
    uint32_t bit_buf;
    unsigned bit_cnt;
    uint8_t inbuf[ZIP_INBUF_SIZE];
    inflate_huff_t litlen;
    inflate_huff_t dist;
    inflate_huff_t code_len;
} inflate_state_t;

static int inflate_refill_byte(inflate_state_t *s)
{
    if (s->buf_pos >= s->buf_len) {
        if (s->comp_rem == 0u) return -1;
        size_t to_read = s->comp_rem < ZIP_INBUF_SIZE ? (size_t)s->comp_rem : ZIP_INBUF_SIZE;
        size_t got = fread(s->inbuf, 1u, to_read, s->file);
        if (got == 0u) return -1;
        s->buf_pos = 0u;
        s->buf_len = got;
        s->comp_rem -= (uint32_t)got;
    }
    return s->inbuf[s->buf_pos++];
}

static int inflate_read_bits(inflate_state_t *s, unsigned nbits)
{
    while (s->bit_cnt < nbits) {
        int byte = inflate_refill_byte(s);
        if (byte < 0) return -1;
        s->bit_buf |= (uint32_t)byte << s->bit_cnt;
        s->bit_cnt += 8u;
    }
    int val = (int)(s->bit_buf & ((1u << nbits) - 1u));
    s->bit_buf >>= nbits;
    s->bit_cnt -= nbits;
    return val;
}

static void inflate_align_byte(inflate_state_t *s)
{
    unsigned drop = s->bit_cnt & 7u;
    s->bit_buf >>= drop;
    s->bit_cnt -= drop;
}

static int inflate_read_aligned_byte(inflate_state_t *s)
{
    if (s->bit_cnt >= 8u) {
        int val = (int)(s->bit_buf & 0xffu);
        s->bit_buf >>= 8u;
        s->bit_cnt -= 8u;
        return val;
    }
    return inflate_refill_byte(s);
}

static int inflate_build_huff(inflate_huff_t *tbl, const uint8_t *lengths, unsigned num_syms, bool allow_empty)
{
    uint16_t offsets[16];
    memset(tbl->counts, 0, sizeof(tbl->counts));
    for (unsigned i = 0; i < num_syms; ++i) {
        if (lengths[i] > 15u) return -1;
        tbl->counts[lengths[i]]++;
    }
    if (tbl->counts[0] == num_syms) {
        return allow_empty ? 0 : -1;
    }
    int left = 1;
    for (unsigned len = 1; len <= 15u; ++len) {
        left <<= 1;
        left -= (int)tbl->counts[len];
        if (left < 0) return -1;
    }
    offsets[0] = 0;
    offsets[1] = 0;
    for (unsigned len = 1; len < 15u; ++len) {
        offsets[len + 1u] = offsets[len] + tbl->counts[len];
    }
    for (unsigned sym = 0; sym < num_syms; ++sym) {
        uint8_t len = lengths[sym];
        if (len != 0u) {
            tbl->symbols[offsets[len]++] = (uint16_t)sym;
        }
    }
    return 0;
}

static int inflate_decode_sym(inflate_state_t *s, const inflate_huff_t *tbl)
{
    int code = 0;
    int first = 0;
    int index = 0;
    for (unsigned len = 1; len <= 15u; ++len) {
        int bit = inflate_read_bits(s, 1u);
        if (bit < 0) return -1;
        code |= bit;
        int count = (int)tbl->counts[len];
        if (code - count < first) {
            return (int)tbl->symbols[index + (code - first)];
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static int inflate_build_fixed(inflate_state_t *s)
{
    uint8_t lengths[288];
    for (unsigned i = 0; i <= 143u; ++i) lengths[i] = 8u;
    for (unsigned i = 144u; i <= 255u; ++i) lengths[i] = 9u;
    for (unsigned i = 256u; i <= 279u; ++i) lengths[i] = 7u;
    for (unsigned i = 280u; i <= 287u; ++i) lengths[i] = 8u;
    if (inflate_build_huff(&s->litlen, lengths, 288u, false) != 0) return -1;
    for (unsigned i = 0; i < 32u; ++i) lengths[i] = 5u;
    return inflate_build_huff(&s->dist, lengths, 32u, false);
}

static int inflate_build_dynamic(inflate_state_t *s)
{
    static const uint8_t cl_order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    int hlit_r = inflate_read_bits(s, 5u);
    int hdist_r = inflate_read_bits(s, 5u);
    int hclen_r = inflate_read_bits(s, 4u);
    if (hlit_r < 0 || hdist_r < 0 || hclen_r < 0) return -1;
    unsigned hlit = (unsigned)hlit_r + 257u;
    unsigned hdist = (unsigned)hdist_r + 1u;
    unsigned hclen = (unsigned)hclen_r + 4u;
    if (hlit > 286u || hdist > 30u) return -1;

    uint8_t cl_lengths[19];
    memset(cl_lengths, 0, sizeof(cl_lengths));
    for (unsigned i = 0; i < hclen; ++i) {
        int val = inflate_read_bits(s, 3u);
        if (val < 0) return -1;
        cl_lengths[cl_order[i]] = (uint8_t)val;
    }
    if (inflate_build_huff(&s->code_len, cl_lengths, 19u, false) != 0) return -1;

    uint8_t lengths[286u + 30u];
    unsigned total = hlit + hdist;
    unsigned idx = 0u;
    while (idx < total) {
        int sym = inflate_decode_sym(s, &s->code_len);
        if (sym < 0) return -1;
        if (sym < 16) {
            lengths[idx++] = (uint8_t)sym;
        } else {
            uint8_t rep_val = 0u;
            unsigned rep_len = 0u;
            if (sym == 16) {
                if (idx == 0u) return -1;
                int extra = inflate_read_bits(s, 2u);
                if (extra < 0) return -1;
                rep_val = lengths[idx - 1u];
                rep_len = 3u + (unsigned)extra;
            } else if (sym == 17) {
                int extra = inflate_read_bits(s, 3u);
                if (extra < 0) return -1;
                rep_len = 3u + (unsigned)extra;
            } else if (sym == 18) {
                int extra = inflate_read_bits(s, 7u);
                if (extra < 0) return -1;
                rep_len = 11u + (unsigned)extra;
            } else {
                return -1;
            }
            if (idx + rep_len > total) return -1;
            while (rep_len--) {
                lengths[idx++] = rep_val;
            }
        }
    }
    if (lengths[256] == 0u) return -1;
    if (inflate_build_huff(&s->litlen, lengths, hlit, false) != 0) return -1;
    return inflate_build_huff(&s->dist, lengths + hlit, hdist, true);
}

static int inflate_decode_block(inflate_state_t *s, uint8_t *out_buf, size_t out_cap, size_t *out_pos)
{
    static const uint16_t len_base[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const uint8_t len_extra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static const uint16_t dist_base[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static const uint8_t dist_extra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };

    for (;;) {
        int sym = inflate_decode_sym(s, &s->litlen);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (*out_pos >= out_cap) return -1;
            out_buf[(*out_pos)++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            unsigned lidx = (unsigned)(sym - 257);
            if (lidx >= 29u) return -1;
            int lex = len_extra[lidx] ? inflate_read_bits(s, len_extra[lidx]) : 0;
            if (lex < 0) return -1;
            size_t match_len = (size_t)len_base[lidx] + (size_t)lex;

            int dsym = inflate_decode_sym(s, &s->dist);
            if (dsym < 0 || dsym >= 30) return -1;
            int dex = dist_extra[dsym] ? inflate_read_bits(s, dist_extra[dsym]) : 0;
            if (dex < 0) return -1;
            size_t dist = (size_t)dist_base[dsym] + (size_t)dex;

            if (dist == 0u || dist > *out_pos || *out_pos + match_len > out_cap) return -1;
            for (size_t i = 0; i < match_len; ++i) {
                out_buf[*out_pos] = out_buf[*out_pos - dist];
                (*out_pos)++;
            }
        }
    }
}

static int inflate_stream(FILE *file, uint32_t comp_size, uint8_t *out_buf, size_t out_cap, size_t *out_len)
{
    inflate_state_t *s = (inflate_state_t *)calloc(1u, sizeof(*s));
    if (!s) return -1;
    s->file = file;
    s->comp_rem = comp_size;

    size_t out_pos = 0u;
    int status = 0;
    int bfinal = 0;
    do {
        bfinal = inflate_read_bits(s, 1u);
        int btype = inflate_read_bits(s, 2u);
        if (bfinal < 0 || btype < 0) {
            status = -4;
            break;
        }
        if (btype == 0) {
            inflate_align_byte(s);
            int b0 = inflate_read_aligned_byte(s);
            int b1 = inflate_read_aligned_byte(s);
            int b2 = inflate_read_aligned_byte(s);
            int b3 = inflate_read_aligned_byte(s);
            if (b0 < 0 || b1 < 0 || b2 < 0 || b3 < 0) {
                status = -4;
                break;
            }
            uint16_t len = (uint16_t)b0 | ((uint16_t)b1 << 8);
            uint16_t nlen = (uint16_t)b2 | ((uint16_t)b3 << 8);
            if ((uint16_t)(len ^ 0xffffu) != nlen || out_pos + len > out_cap) {
                status = -4;
                break;
            }
            for (uint16_t i = 0; i < len; ++i) {
                int byte = inflate_read_aligned_byte(s);
                if (byte < 0) {
                    status = -4;
                    break;
                }
                out_buf[out_pos++] = (uint8_t)byte;
            }
            if (status != 0) break;
        } else if (btype == 1) {
            if (inflate_build_fixed(s) != 0 ||
                inflate_decode_block(s, out_buf, out_cap, &out_pos) != 0) {
                status = -4;
                break;
            }
        } else if (btype == 2) {
            if (inflate_build_dynamic(s) != 0 ||
                inflate_decode_block(s, out_buf, out_cap, &out_pos) != 0) {
                status = -4;
                break;
            }
        } else {
            status = -4;
            break;
        }
    } while (!bfinal);

    free(s);
    if (status == 0) *out_len = out_pos;
    return status;
}

int s31_zip_list_file(const char *path, s31_zip_entry_t *entries,
                      size_t max_entries, size_t *out_count)
{
    if (!path || !out_count) return -1;
    *out_count = 0u;
    FILE *file = fopen(path, "rb");
    if (!file) return -1;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return -1;
    }
    long file_size_l = ftell(file);
    if (file_size_l < 22) {
        fclose(file);
        return -2;
    }
    size_t file_size = (size_t)file_size_l;
    size_t tail_len = file_size < 65557u ? file_size : 65557u;
    uint8_t *tail = (uint8_t *)malloc(tail_len);
    if (!tail) {
        fclose(file);
        return -1;
    }
    if (fseek(file, (long)(file_size - tail_len), SEEK_SET) != 0 ||
        fread(tail, 1u, tail_len, file) != tail_len) {
        free(tail);
        fclose(file);
        return -1;
    }

    size_t eocd_pos = tail_len;
    for (size_t pos = tail_len - 22u; ; --pos) {
        if (read_le32(tail + pos) == ZIP_EOCD_SIG) {
            uint16_t comment_len = read_le16(tail + pos + 20u);
            if (pos + 22u + comment_len == tail_len) {
                eocd_pos = pos;
                break;
            }
        }
        if (pos == 0u) break;
    }
    if (eocd_pos == tail_len) {
        free(tail);
        fclose(file);
        return -2;
    }

    uint16_t total_entries = read_le16(tail + eocd_pos + 10u);
    uint32_t cd_size = read_le32(tail + eocd_pos + 12u);
    uint32_t cd_offset = read_le32(tail + eocd_pos + 16u);
    free(tail);

    if ((uint64_t)cd_offset + cd_size > file_size || fseek(file, (long)cd_offset, SEEK_SET) != 0) {
        fclose(file);
        return -2;
    }

    size_t count = 0u;
    for (uint16_t idx = 0; idx < total_entries; ++idx) {
        uint8_t hdr[46];
        if (fread(hdr, 1u, sizeof(hdr), file) != sizeof(hdr) || read_le32(hdr) != ZIP_CD_SIG) {
            fclose(file);
            return -2;
        }
        uint16_t method = read_le16(hdr + 10u);
        uint32_t crc32 = read_le32(hdr + 16u);
        uint32_t comp_size = read_le32(hdr + 20u);
        uint32_t uncomp_size = read_le32(hdr + 24u);
        uint16_t name_len = read_le16(hdr + 28u);
        uint16_t extra_len = read_le16(hdr + 30u);
        uint16_t comment_len = read_le16(hdr + 32u);
        uint32_t local_off = read_le32(hdr + 42u);

        char name_buf[256];
        size_t copy_len = name_len < sizeof(name_buf) - 1u ? (size_t)name_len : sizeof(name_buf) - 1u;
        if (copy_len > 0u && fread(name_buf, 1u, copy_len, file) != copy_len) {
            fclose(file);
            return -2;
        }
        name_buf[copy_len] = '\0';
        size_t skip = (size_t)(name_len - copy_len) + (size_t)extra_len + (size_t)comment_len;
        if (skip > 0u && fseek(file, (long)skip, SEEK_CUR) != 0) {
            fclose(file);
            return -2;
        }
        /* 跳过目录项，仅统计并保留文件条目 */
        if (copy_len > 0u && name_buf[copy_len - 1u] == '/') continue;
        if (entries && count < max_entries) {
            s31_zip_entry_t *dst = &entries[count];
            memset(dst, 0, sizeof(*dst));
            size_t store_len = copy_len < sizeof(dst->name) - 1u ? copy_len : sizeof(dst->name) - 1u;
            memcpy(dst->name, name_buf, store_len);
            dst->name[store_len] = '\0';
            dst->crc32 = crc32;
            dst->comp_size = comp_size;
            dst->uncomp_size = uncomp_size;
            dst->local_header_offset = local_off;
            dst->method = method;
        }
        ++count;
    }

    fclose(file);
    *out_count = count;
    return 0;
}

int s31_zip_find_entry(const s31_zip_entry_t *entries, size_t count,
                       const char *name, uint32_t crc32_optional)
{
    if (!entries || count == 0u) return -1;
    if (crc32_optional != 0u) {
        for (size_t i = 0; i < count; ++i) {
            if (entries[i].crc32 == crc32_optional) return (int)i;
        }
    }
    if (name && name[0]) {
        const char *target = zip_basename(name);
        for (size_t i = 0; i < count; ++i) {
            if (ascii_ieq(zip_basename(entries[i].name), target)) return (int)i;
        }
    }
    return -1;
}

int s31_zip_extract_entry(const char *path, const s31_zip_entry_t *entry,
                          uint8_t *out_buf, size_t out_cap, size_t *out_size)
{
    if (!path || !entry || (!out_buf && entry->uncomp_size > 0u)) return -1;
    if (entry->uncomp_size > out_cap) return -3;
    if (entry->method != 0u && entry->method != 8u) return -3;

    FILE *file = fopen(path, "rb");
    if (!file) return -1;

    uint8_t lfh[30];
    if (fseek(file, (long)entry->local_header_offset, SEEK_SET) != 0 ||
        fread(lfh, 1u, sizeof(lfh), file) != sizeof(lfh) ||
        read_le32(lfh) != ZIP_LOCAL_SIG) {
        fclose(file);
        return -2;
    }
    uint16_t fname_len = read_le16(lfh + 26u);
    uint16_t extra_len = read_le16(lfh + 28u);
    if (fseek(file, (long)fname_len + (long)extra_len, SEEK_CUR) != 0) {
        fclose(file);
        return -2;
    }

    size_t decoded = 0u;
    int status = 0;
    if (entry->method == 0u) {
        if (entry->comp_size != entry->uncomp_size) {
            fclose(file);
            return -2;
        }
        if (entry->uncomp_size > 0u &&
            fread(out_buf, 1u, entry->uncomp_size, file) != entry->uncomp_size) {
            status = -4;
        } else {
            decoded = entry->uncomp_size;
        }
    } else {
        status = inflate_stream(file, entry->comp_size, out_buf, out_cap, &decoded);
    }
    fclose(file);
    if (status != 0) return status;
    if (decoded != entry->uncomp_size) return -4;

    uint32_t crc = decoded ? s31_crc32(0u, out_buf, decoded) : 0u;
    if (crc != entry->crc32) return -4;
    if (out_size) *out_size = decoded;
    return 0;
}
