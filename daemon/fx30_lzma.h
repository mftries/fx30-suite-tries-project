/* Descompressor LZMA cru (lc=0 lp=2 pb=2), sem libc, + desfaz o filtro dos BL do build.
 * tmp: LZMA_TMP bytes zerados ou nao. Retorna bytes gravados, 0 se o fluxo estiver corrompido. */
#pragma once
#include <stdint.h>
#define LZMA_NPROB (1846u + (768u << 2))
#define LZMA_TMP   (LZMA_NPROB * 2u)
struct lz_t { const uint8_t *p, *e; uint32_t range, code, bad; };
static __attribute__((noinline)) uint32_t lz_bit(struct lz_t *z, uint16_t *pr) {
    uint32_t v = *pr, b = (z->range >> 11) * v, r;
    if (z->code < b) { z->range = b; *pr = (uint16_t)(v + ((2048u - v) >> 5)); r = 0; }
    else { z->range -= b; z->code -= b; *pr = (uint16_t)(v - (v >> 5)); r = 1; }
    if (z->range < (1u << 24)) {
        z->range <<= 8;
        if (z->p < z->e) z->code = (z->code << 8) | *z->p++; else { z->code <<= 8; z->bad++; }
    }
    return r;
}
static __attribute__((noinline)) uint32_t lz_tree(struct lz_t *z, uint16_t *pr, uint32_t n) {
    uint32_t m = 1;
    for (uint32_t i = 0; i < n; i++) m = (m << 1) | lz_bit(z, pr + m);
    return m - (1u << n);
}
static __attribute__((noinline)) uint32_t lz_rev(struct lz_t *z, uint16_t *pr, uint32_t n) {
    uint32_t m = 1, r = 0;
    for (uint32_t i = 0; i < n; i++) { uint32_t b = lz_bit(z, pr + m); m = (m << 1) | b; r |= b << i; }
    return r;
}
static __attribute__((noinline)) uint32_t lz_len(struct lz_t *z, uint16_t *pr, uint32_t ps) {
    if (!lz_bit(z, pr)) return 2u + lz_tree(z, pr + 2u + (ps << 3), 3);
    if (!lz_bit(z, pr + 1)) return 10u + lz_tree(z, pr + 130u + (ps << 3), 3);
    return 18u + lz_tree(z, pr + 258u, 8);
}
static uint32_t suite_unpack(const uint8_t *src, uint32_t slen, uint8_t *dst, uint32_t dcap, uint16_t *pr) {
    struct lz_t z = { src + 5, src + slen, 0xffffffffu, 0, 0 };
    uint32_t di = 0, st = 0, r0 = 1, r1 = 1, r2 = 1, r3 = 1;
    if (slen < 5u) return 0;
    for (uint32_t i = 1; i < 5u; i++) z.code = (z.code << 8) | src[i];
    for (uint32_t i = 0; i < LZMA_NPROB; i++) ((volatile uint16_t *)pr)[i] = 1024;
    while (di < dcap) {
        uint32_t ps = di & 3u, len;
        if (z.bad > 5u) return 0;
        if (!lz_bit(&z, pr + (st << 4) + ps)) {
            uint16_t *lp = pr + 1846u + 768u * (di & 3u);
            uint32_t s = 1;
            if (st >= 7u) {
                uint32_t mb = dst[di - r0], off = 0x100u;
                while (s < 0x100u) {
                    mb <<= 1;
                    uint32_t mbit = mb & off, b = lz_bit(&z, lp + off + mbit + s);
                    s = (s << 1) | b;
                    off &= b ? mbit : ~mbit;
                }
            } else while (s < 0x100u) s = (s << 1) | lz_bit(&z, lp + s);
            dst[di++] = (uint8_t)s;
            st = st < 4u ? 0u : st < 10u ? st - 3u : st - 6u;
            continue;
        }
        if (!lz_bit(&z, pr + 192u + st)) {
            r3 = r2; r2 = r1; r1 = r0;
            len = lz_len(&z, pr + 818u, ps);
            st = st < 7u ? 7u : 10u;
            uint32_t slot = lz_tree(&z, pr + 432u + ((len < 6u ? len - 2u : 3u) << 6), 6);
            if (slot < 4u) r0 = slot;
            else {
                uint32_t n = (slot >> 1) - 1u;
                r0 = (2u | (slot & 1u)) << n;
                if (slot < 14u) r0 += lz_rev(&z, pr + 688u + r0 - slot, n);
                else {
                    uint32_t d = 0;
                    for (uint32_t i = 0; i < n - 4u; i++) {
                        z.range >>= 1;
                        uint32_t t = (z.code >= z.range);
                        if (t) z.code -= z.range;
                        d = (d << 1) | t;
                        if (z.range < (1u << 24)) {
                            z.range <<= 8;
                            if (z.p < z.e) z.code = (z.code << 8) | *z.p++; else { z.code <<= 8; z.bad++; }
                        }
                    }
                    r0 += (d << 4) + lz_rev(&z, pr + 802u, 4);
                }
            }
            r0++;
            if (r0 == 0u) return 0; /* marca de fim antes da hora */
        } else {
            if (!lz_bit(&z, pr + 204u + st)) {
                if (!lz_bit(&z, pr + 240u + (st << 4) + ps)) {
                    if (r0 > di) return 0;
                    dst[di] = dst[di - r0]; di++;
                    st = st < 7u ? 9u : 11u;
                    continue;
                }
            } else {
                uint32_t d;
                if (!lz_bit(&z, pr + 216u + st)) d = r1;
                else {
                    if (!lz_bit(&z, pr + 228u + st)) d = r2;
                    else { d = r3; r3 = r2; }
                    r2 = r1;
                }
                r1 = r0; r0 = d;
            }
            len = lz_len(&z, pr + 1332u, ps);
            st = st < 7u ? 8u : 11u;
        }
        if (r0 > di || len > dcap - di) return 0;
        while (len--) { dst[di] = dst[di - r0]; di++; }
    }
    /* Desfaz o filtro do build: destino dos BL volta de absoluto para relativo */
    for (uint32_t p = 0; p + 4u <= di; p += 4u) {
        uint32_t *w = (uint32_t *)(void *)(dst + p);
        if ((*w >> 26) == 0x25u) *w = 0x94000000u | ((*w - p / 4u) & 0x3ffffffu);
    }
    return di;
}
