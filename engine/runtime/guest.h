// Machine model for the translated code of libfilm.so: ARM64 registers as C++ values, ARM rules where x86 differs.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <immintrin.h>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef unsigned __int128 u128; typedef __int128 s128;
#define VT(T, N) __attribute__((vector_size(N * sizeof(T)))) T
typedef VT(u8, 16) u8x16; typedef VT(u16, 8) u16x8; typedef VT(u32, 4) u32x4; typedef VT(u64, 2) u64x2;
typedef VT(s8, 16) s8x16; typedef VT(s16, 8) s16x8; typedef VT(s32, 4) s32x4; typedef VT(s64, 2) s64x2;
typedef VT(float, 4) f32x4; typedef VT(double, 2) f64x2; typedef VT(float, 2) f32x2;
typedef u64x2 V;

// The library is mapped at this address, so its own addresses are constants in the translated code.
#define BASE 0x1000000000ull

struct Ctx {
    u64 x[32];          // x31 is the stack pointer
    V v[32];
    u64 excl;           // value seen by the last load-exclusive
    void *tls;          // thread block; the stack guard is at +0x28
    char *stack; u64 stackSize;
};

typedef void (*Fn)(Ctx *);

struct GuestJump { u64 pc, sp, x0, x1; };       // a C++ exception of the library on its way to its handler

[[noreturn]] void guest_trap(Ctx *, u64 at);
[[noreturn]] void bad_jump(Ctx *, u64 function, u64 target);
void call_address(Ctx *, u64 target);

#define ALWAYS static inline __attribute__((always_inline))

template <class T> struct Un { typedef T __attribute__((aligned(1), may_alias)) t; };
#define LD(T, a) (*(const Un<T>::t *)(a))
#define ST(T, a, v) (*(Un<T>::t *)(a) = (v))
#define LDA(T, a) __atomic_load_n((const T *)(a), __ATOMIC_ACQUIRE)
#define STL(T, a, v) __atomic_store_n((T *)(a), (v), __ATOMIC_SEQ_CST)

ALWAYS u32 stx32(u64 a, u64 seen, u32 v) { u32 e = (u32)seen; return !__atomic_compare_exchange_n((u32 *)a, &e, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
ALWAYS u32 stx64(u64 a, u64 seen, u64 v) { u64 e = seen; return !__atomic_compare_exchange_n((u64 *)a, &e, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
ALWAYS u32 cas32(u64 a, u32 e, u32 v) { __atomic_compare_exchange_n((u32 *)a, &e, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return e; }
ALWAYS u64 cas64(u64 a, u64 e, u64 v) { __atomic_compare_exchange_n((u64 *)a, &e, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); return e; }
ALWAYS u32 ldadd32(u64 a, u32 v) { return __atomic_fetch_add((u32 *)a, v, __ATOMIC_SEQ_CST); }
ALWAYS u64 ldadd64(u64 a, u64 v) { return __atomic_fetch_add((u64 *)a, v, __ATOMIC_SEQ_CST); }
ALWAYS u64 swp64(u64 a, u64 v) { return __atomic_exchange_n((u64 *)a, v, __ATOMIC_SEQ_CST); }
ALWAYS u32 swp32(u64 a, u32 v) { return __atomic_exchange_n((u32 *)a, v, __ATOMIC_SEQ_CST); }

// ---- flags ----
#define FLAGS_SUB32() u32 a_ = (u32)ca, b_ = (u32)cb, r_ = a_ - b_; fn = r_ >> 31; fz = r_ == 0; fc = a_ >= b_; fv = ((a_ ^ b_) & (a_ ^ r_)) >> 31
#define FLAGS_SUB64() u64 a_ = ca, b_ = cb, r_ = a_ - b_; fn = r_ >> 63; fz = r_ == 0; fc = a_ >= b_; fv = ((a_ ^ b_) & (a_ ^ r_)) >> 63
#define FLAGS_ADD32() u32 a_ = (u32)ca, b_ = (u32)cb, r_ = a_ + b_; fn = r_ >> 31; fz = r_ == 0; fc = r_ < a_; fv = (~(a_ ^ b_) & (a_ ^ r_)) >> 31
#define FLAGS_ADD64() u64 a_ = ca, b_ = cb, r_ = a_ + b_; fn = r_ >> 63; fz = r_ == 0; fc = r_ < a_; fv = (~(a_ ^ b_) & (a_ ^ r_)) >> 63
#define FLAGS_F(a, b) fn = (a) < (b); fz = (a) == (b); fc = !((a) < (b)); fv = __builtin_isunordered(a, b)

// ---- integer ----
#define ROR32(v, n) ((u32)(v) >> (n) | (u32)(v) << ((32 - (n)) & 31))
#define ROR64(v, n) ((u64)(v) >> (n) | (u64)(v) << ((64 - (n)) & 63))
ALWAYS u32 udiv32(u32 a, u32 b) { return b ? a / b : 0; }
ALWAYS u64 udiv64(u64 a, u64 b) { return b ? a / b : 0; }
ALWAYS u32 sdiv32(u32 a, u32 b) { return !b ? 0 : b == ~0u ? 0 - a : (u32)((s32)a / (s32)b); }
ALWAYS u64 sdiv64(u64 a, u64 b) { return !b ? 0 : b == ~0ull ? 0 - a : (u64)((s64)a / (s64)b); }
ALWAYS u32 clz_32(u32 a) { return a ? __builtin_clz(a) : 32; }
ALWAYS u64 clz_64(u64 a) { return a ? __builtin_clzll(a) : 64; }
ALWAYS u64 rbit_64(u64 a) { return __builtin_bitreverse64(a); }
ALWAYS u32 rbit_32(u32 a) { return __builtin_bitreverse32(a); }
ALWAYS u32 rev_32(u32 a) { return __builtin_bswap32(a); }
ALWAYS u64 rev_64(u64 a) { return __builtin_bswap64(a); }
ALWAYS u32 rev16_32(u32 a) { return (a & 0xff00ff) << 8 | (a >> 8 & 0xff00ff); }

// ---- scalar floating point ----
ALWAYS float F0(V v) { return ((f32x4)v)[0]; }
ALWAYS double D0(V v) { return ((f64x2)v)[0]; }
ALWAYS u32 W0(V v) { return ((u32x4)v)[0]; }
ALWAYS u64 X0(V v) { return v[0]; }
ALWAYS V FS(float f) { return (V)(f32x4){f, 0, 0, 0}; }
ALWAYS V DS(double f) { return (V)(f64x2){f, 0}; }
ALWAYS V WS(u32 w) { return (V)(u32x4){w, 0, 0, 0}; }
ALWAYS V XS(u64 w) { return (V){w, 0}; }
ALWAYS V LO(V v) { return (V)_mm_move_epi64((__m128i)v); }
ALWAYS V HI(V v) { return (V)_mm_unpackhi_epi64((__m128i)v, _mm_setzero_si128()); }
ALWAYS V SLO(V v) { return WS(W0(v)); }

// Float to integer: ARM keeps to the nearest limit and turns NaN into 0.
template <class T> ALWAYS u32 cvts32(T f) { return f != f ? 0u : f >= (T)2147483648.0 ? 0x7fffffffu : f < (T)-2147483648.0 ? 0x80000000u : (u32)(s32)f; }
template <class T> ALWAYS u32 cvtu32(T f) { return !(f > (T)0) ? 0u : f >= (T)4294967296.0 ? 0xffffffffu : (u32)(u64)f; }
template <class T> ALWAYS u64 cvts64(T f) { return f != f ? 0ull : f >= (T)9223372036854775808.0 ? 0x7fffffffffffffffull : f < (T)-9223372036854775808.0 ? 0x8000000000000000ull : (u64)(s64)f; }
template <class T> ALWAYS u64 cvtu64(T f) { return !(f > (T)0) ? 0ull : f >= (T)18446744073709551616.0 ? ~0ull : (u64)f; }

// fmin/fmax pass NaN on, the "nm" forms prefer the number; -0 is below +0 in both.
template <class T> ALWAYS T fmax_(T a, T b) { return a > b ? a : b > a ? b : a == b ? (__builtin_signbit(a) ? b : a) : a + b; }
template <class T> ALWAYS T fmin_(T a, T b) { return a < b ? a : b < a ? b : a == b ? (__builtin_signbit(a) ? a : b) : a + b; }
ALWAYS bool snan(float a) { u32 v; memcpy(&v, &a, 4); return a != a && !(v >> 22 & 1); }
ALWAYS bool snan(double a) { u64 v; memcpy(&v, &a, 8); return a != a && !(v >> 51 & 1); }
template <class T> ALWAYS T fmaxnm_(T a, T b) { return a == a && b == b ? fmax_(a, b) : snan(a) || snan(b) ? a + b : a != a ? b : a; }
template <class T> ALWAYS T fminnm_(T a, T b) { return a == a && b == b ? fmin_(a, b) : snan(a) || snan(b) ? a + b : a != a ? b : a; }
ALWAYS f32x4 fmax_(f32x4 a, f32x4 b) { f32x4 r = (f32x4)_mm_max_ps((__m128)a, (__m128)b); u32x4 e = (u32x4)(a == b), n = (u32x4)((a != a) | (b != b));
    r = (f32x4)((e & (u32x4)a & (u32x4)b) | (~e & (u32x4)r)); return (f32x4)((n & (u32x4)(a + b)) | (~n & (u32x4)r)); }
ALWAYS f32x4 fmin_(f32x4 a, f32x4 b) { f32x4 r = (f32x4)_mm_min_ps((__m128)a, (__m128)b); u32x4 e = (u32x4)(a == b), n = (u32x4)((a != a) | (b != b));
    r = (f32x4)((e & ((u32x4)a | (u32x4)b)) | (~e & (u32x4)r)); return (f32x4)((n & (u32x4)(a + b)) | (~n & (u32x4)r)); }
ALWAYS f64x2 fmax_(f64x2 a, f64x2 b) { return (f64x2){fmax_(a[0], b[0]), fmax_(a[1], b[1])}; }
ALWAYS f64x2 fmin_(f64x2 a, f64x2 b) { return (f64x2){fmin_(a[0], b[0]), fmin_(a[1], b[1])}; }
ALWAYS f32x4 fmaxnm_(f32x4 a, f32x4 b) { u32x4 x = (u32x4)(a != a), y = (u32x4)(b != b); f32x4 A = (f32x4)((x & (u32x4)b) | (~x & (u32x4)a)), B = (f32x4)((y & (u32x4)a) | (~y & (u32x4)b)); return fmax_(A, B); }
ALWAYS f32x4 fminnm_(f32x4 a, f32x4 b) { u32x4 x = (u32x4)(a != a), y = (u32x4)(b != b); f32x4 A = (f32x4)((x & (u32x4)b) | (~x & (u32x4)a)), B = (f32x4)((y & (u32x4)a) | (~y & (u32x4)b)); return fmin_(A, B); }

// ---- vectors ----
ALWAYS V DUP8(u64 x) { return (V)_mm_set1_epi8((char)x); }
ALWAYS V DUP16(u64 x) { return (V)_mm_set1_epi16((short)x); }
ALWAYS V DUP32(u64 x) { return (V)_mm_set1_epi32((int)x); }
ALWAYS V DUP64(u64 x) { return (V){x, x}; }
#define SPL8(v, n) __builtin_shufflevector((u8x16)v, (u8x16)v, n, n, n, n, n, n, n, n, n, n, n, n, n, n, n, n)
#define SPL16(v, n) __builtin_shufflevector((u16x8)v, (u16x8)v, n, n, n, n, n, n, n, n)
#define SPL32(v, n) __builtin_shufflevector((u32x4)v, (u32x4)v, n, n, n, n)
#define SPL64(v, n) __builtin_shufflevector((u64x2)v, (u64x2)v, n, n)
ALWAYS V fcvtzs_32(f32x4 a) {
    u32x4 r = (u32x4)_mm_cvttps_epi32((__m128)a), big = (u32x4)(a >= (f32x4){2147483648.f, 2147483648.f, 2147483648.f, 2147483648.f}), ok = (u32x4)(a == a);
    return (V)((r ^ big) & ok);
}
ALWAYS V fcvtzu_32(f32x4 a) { return (V)(u32x4){cvtu32(a[0]), cvtu32(a[1]), cvtu32(a[2]), cvtu32(a[3])}; }
ALWAYS V fcvtzs_64(f64x2 a) { return (V){cvts64(a[0]), cvts64(a[1])}; }
ALWAYS V fcvtzu_64(f64x2 a) { return (V){cvtu64(a[0]), cvtu64(a[1])}; }
ALWAYS V fcvtl_(V a, int hi) { return (V)_mm_cvtps_pd(hi ? _mm_movehl_ps((__m128)a, (__m128)a) : (__m128)a); }
ALWAYS V fcvtn_(V a) { return (V)_mm_cvtpd_ps((__m128d)a); }
ALWAYS V fcvtn2_(V d, V a) { return (V)_mm_movelh_ps((__m128)d, _mm_cvtpd_ps((__m128d)a)); }
ALWAYS V uxtl8(V a) { return (V)_mm_cvtepu8_epi16((__m128i)a); }
ALWAYS V uxtl16(V a) { return (V)_mm_cvtepu16_epi32((__m128i)a); }
ALWAYS V uxtl32(V a) { return (V)_mm_cvtepu32_epi64((__m128i)a); }
ALWAYS V sxtl8(V a) { return (V)_mm_cvtepi8_epi16((__m128i)a); }
ALWAYS V sxtl16(V a) { return (V)_mm_cvtepi16_epi32((__m128i)a); }
ALWAYS V sxtl32(V a) { return (V)_mm_cvtepi32_epi64((__m128i)a); }
ALWAYS V xtn_8(V a) { return (V)__builtin_shufflevector((u8x16)a, (u8x16){}, 0, 2, 4, 6, 8, 10, 12, 14, 16, 16, 16, 16, 16, 16, 16, 16); }
ALWAYS V xtn_16(V a) { return (V)__builtin_shufflevector((u16x8)a, (u16x8){}, 0, 2, 4, 6, 8, 8, 8, 8); }
ALWAYS V xtn_32(V a) { return (V)__builtin_shufflevector((u32x4)a, (u32x4){}, 0, 2, 4, 4); }
ALWAYS V uqxtn_16(V a) { return xtn_16((V)__builtin_elementwise_min((u32x4)a, (u32x4){65535, 65535, 65535, 65535})); }
// Shift by a signed amount taken from the low byte of each lane.
ALWAYS V ushl_32(V a, V b) { __m128i s = _mm_srai_epi32(_mm_slli_epi32((__m128i)b, 24), 24); return (V)_mm_or_si128(_mm_sllv_epi32((__m128i)a, s), _mm_srlv_epi32((__m128i)a, _mm_sub_epi32(_mm_setzero_si128(), s))); }
ALWAYS V ushl_64(V a, V b) { V r; for (int i = 0; i < 2; i++) { int s = (s8)b[i]; r[i] = s >= 64 || s <= -64 ? 0 : s >= 0 ? a[i] << s : a[i] >> -s; } return r; }
ALWAYS V sshl_64(V a, V b) { V r; for (int i = 0; i < 2; i++) { int s = (s8)b[i]; r[i] = s >= 64 ? 0 : s >= 0 ? a[i] << s : (u64)((s64)a[i] >> (-s > 63 ? 63 : -s)); } return r; }
ALWAYS V tbl1(V t, V idx, int from) { return (V)_mm_shuffle_epi8((__m128i)t, _mm_adds_epu8(_mm_sub_epi8((__m128i)idx, _mm_set1_epi8((char)from)), _mm_set1_epi8(0x70))); }
ALWAYS u32 addv_4s(V a) { u32x4 t = (u32x4)a; return t[0] + t[1] + t[2] + t[3]; }
ALWAYS u32 smaxv_4s(V a) { s32x4 t = (s32x4)a; s32 m = t[0]; for (int i = 1; i < 4; i++) m = t[i] > m ? t[i] : m; return (u32)m; }
ALWAYS u32 sminv_4s(V a) { s32x4 t = (s32x4)a; s32 m = t[0]; for (int i = 1; i < 4; i++) m = t[i] < m ? t[i] : m; return (u32)m; }
ALWAYS u32 umaxv_4h(V a) { u16x8 t = (u16x8)a; u16 m = t[0]; for (int i = 1; i < 4; i++) m = t[i] > m ? t[i] : m; return m; }
template <int N, class E, int L> ALWAYS void ldn(u64 a, V *r) {
    E t[N * L]; memcpy(t, (const void *)a, sizeof t);
    for (int k = 0; k < N; k++) { E l[16 / sizeof(E)] = {}; for (int i = 0; i < L; i++) l[i] = t[i * N + k]; memcpy(&r[k], l, 16); }
}
template <int N, class E, int L> ALWAYS void stn(u64 a, const V *r) {
    E t[N * L];
    for (int k = 0; k < N; k++) { E l[16 / sizeof(E)]; memcpy(l, &r[k], 16); for (int i = 0; i < L; i++) t[i * N + k] = l[i]; }
    memcpy((void *)a, t, sizeof t);
}
