// Loads the original libfilm.so image, gives every thread a guest stack, and supplies the outside functions.
#include "host.h"
#include "engine.h"
#include <atomic>
#include <csignal>
#include <cstdarg>
#include <cwchar>
#include <execinfo.h>
#include <link.h>
#include <mutex>
#include <string>
#include <sys/auxv.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <vector>
#include <zlib.h>

extern "C" int __xpg_strerror_r(int, char *, size_t);
extern const u64 textStart, textEnd;
struct Entry { u32 at; Fn f; const char *name; };
extern const Entry entries[]; extern const int entryCount;
extern const Fn importTable[]; extern const char *const importNames[]; extern const int importCount;

static const u64 STUBS = 0x1000000, JNI_STUBS = 0x1100000, IMAGE = 0x1200000;
static Fn *table;
static std::vector<std::pair<u32, const char *>> named;

// ---- threads -------------------------------------------------------------------------------------------------------
struct Thread { Ctx c; u64 tls[64]; void *keys[128]; u32 ring[256]; u32 at; };
static thread_local Thread *self;
static void (*keyEnd[128])(void *); static u64 keyDtor[128]; static std::atomic<int> keyCount{1};

static Thread *attach(u64 stack = 8 << 20) {
    if (self) return self;
    Thread *t = (Thread *)aligned_alloc(64, (sizeof(Thread) + 63) & ~63ull); memset((void *)t, 0, sizeof *t);
    t->c.stackSize = stack;
    t->c.stack = (char *)mmap(nullptr, stack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (t->c.stack == MAP_FAILED) missing("memory for a thread");
    t->c.tls = t->tls; t->tls[5] = 0x5bd1e995c4ceb9feull ^ (u64)t;      // stack guard at +0x28
    t->c.x[31] = (u64)t->c.stack + stack - 256;
    return self = t;
}

static void detach() {
    Thread *t = self; if (!t) return;
    for (int round = 0; round < 4; round++) {
        bool any = false;
        for (int k = 1; k < keyCount && k < 128; k++) if (t->keys[k] && keyDtor[k]) {
            u64 v = (u64)t->keys[k]; t->keys[k] = nullptr; any = true;
            t->c.x[0] = v; t->c.x[30] = 0; call_address(&t->c, keyDtor[k]);
        }
        if (!any) break;
    }
    munmap(t->c.stack, t->c.stackSize); free(t); self = nullptr;
}

Ctx *guest() { return &attach()->c; }

u64 guest_call(u64 target, std::initializer_list<u64> a) {
    Ctx *c = guest(); int k = 0; u64 sp = c->x[31];
    for (u64 v : a) if (k < 8) c->x[k++] = v;
    c->x[29] = 0; c->x[30] = 0;
    call_address(c, target);
    c->x[31] = sp; return c->x[0];
}

struct Start { u64 f, arg; };
static void *thread_main(void *p) {
    Start s = *(Start *)p; delete (Start *)p;
    attach(); u64 r = guest_call(s.f, {s.arg}); detach(); return (void *)r;
}
u64 i_pthread_create(u64 t, u64, u64 start, u64 arg) { return I32(pthread_create(P(pthread_t, t), nullptr, thread_main, new Start{start, arg})); }
u64 i_pthread_key_create(u64 k, u64 d) { int n = keyCount++; if (n >= 128) return EAGAIN; keyDtor[n] = d; *P(int, k) = n; return 0; }
u64 i_pthread_key_delete(u64 k) { keyDtor[(u32)k & 127] = 0; return 0; }
u64 i_pthread_getspecific(u64 k) { return (u64)attach()->keys[(u32)k & 127]; }
u64 i_pthread_setspecific(u64 k, u64 v) { attach()->keys[(u32)k & 127] = (void *)v; return 0; }

void w_pthread_once(Ctx *c) {
    static std::recursive_mutex m; std::lock_guard<std::recursive_mutex> g(m);
    int *o = P(int, c->x[0]); u64 f = c->x[1];
    if (*o != 2) { *o = 1; call_address(c, f); __atomic_store_n(o, 2, __ATOMIC_RELEASE); }
    c->x[0] = 0;
}

// ---- calls through pointers and trouble ----------------------------------------------------------------------------
void jni_call(Ctx *, int);
void (*emulator)(Ctx *, u64);                   // set by tests/original.cpp, which runs the original machine code instead

void call_address(Ctx *c, u64 t) {
    if (emulator) return emulator(c, t);
    u64 o = t - BASE;
    if (o - textStart < textEnd - textStart) { if (Fn f = (o & 3) ? nullptr : table[(o - textStart) >> 2]) return f(c); }
    else if (o - STUBS < 16ull * importCount) { if (Fn f = importTable[(o - STUBS) >> 4]) return f(c); }
    else if (o - JNI_STUBS < 16 * 256) return jni_call(c, (int)((o - JNI_STUBS) >> 4));
    bad_jump(c, 0, t);
}

static const char *function_at(u64 o) {
    static char b[200]; int lo = 0, hi = entryCount - 1;
    while (lo < hi) { int m = (lo + hi + 1) / 2; if (entries[m].at <= o) lo = m; else hi = m - 1; }
    snprintf(b, sizeof b, "%#llx (%s+%#llx)", (unsigned long long)o, entries[lo].name[0] ? entries[lo].name : "unnamed", (unsigned long long)(o - entries[lo].at)); return b;
}

static void where(Ctx *c) {
    if (self) {
#ifdef CHECKED
        fprintf(stderr, "  last functions entered:\n"); for (int k = 24; k > 0; k--) fprintf(stderr, "    %s\n", function_at(self->ring[(self->at - k) & 255]));
#endif
    }
    void *a[48]; int n = backtrace(a, 48); backtrace_symbols_fd(a, n, 2);
}

[[noreturn]] void missing(const char *name) { fprintf(stderr, "engine: %s\n", name); where(self ? &self->c : nullptr); _exit(70); }
void guest_trap(Ctx *c, u64 at) { fprintf(stderr, "engine: stopped at %s\n", function_at(at)); where(c); _exit(71); }
void bad_jump(Ctx *c, u64 f, u64 t) { fprintf(stderr, "engine: jump to %#llx from %s\n", (unsigned long long)t, f ? function_at(f) : "a call"); where(c); _exit(72); }
#ifdef CHECKED
void note_enter(Ctx *, u64 at) { self->ring[self->at++ & 255] = (u32)at; }
void bad_return(Ctx *c, u64 sp, u64 lr) {
    fprintf(stderr, "engine: a call came back with sp %#llx instead of %#llx, return address %#llx instead of %s\n", (unsigned long long)c->x[31], (unsigned long long)sp, (unsigned long long)(c->x[30] - BASE), function_at(lr - BASE));
    where(c); _exit(73);
}
#endif
void i_abort() { missing("the library called abort"); }
void i___stack_chk_fail() { missing("the library found its stack damaged"); }
void i___assert2(u64 f, u64 l, u64 fn, u64 t) { fprintf(stderr, "engine: %s:%d %s: %s\n", CS(f), (int)l, CS(fn), CS(t)); missing("assertion"); }
void i_android_set_abort_message(u64 s) { fprintf(stderr, "engine: %s\n", CS(s)); }

static void on_fault(int sig, siginfo_t *i, void *) {
    fprintf(stderr, "engine: signal %d, address %p\n", sig, i->si_addr); where(self ? &self->c : nullptr); _exit(74);
}

// The library's unwinder has found the handler: leave the C++ frames in between by a C++ exception of our own.
void f_178184(Ctx *c) { u64 r = c->x[0]; throw GuestJump{LD(u64, r + 0x100), LD(u64, r + 0xf8), LD(u64, r), LD(u64, r + 8)}; }

// ---- loading -------------------------------------------------------------------------------------------------------
static ElfW(Phdr) phdr[32]; static int phdrs;
extern "C" const unsigned char film_image[];
static const char *bionicCtype;
static FILE *stderrVariable;
static char sF[3 * 152];                        // bionic's stdin, stdout, stderr
FILE *host_file(u64 f) { u64 k = f - (u64)sF; return k < sizeof sF ? (k < 152 ? stdin : k < 304 ? stdout : stderr) : (FILE *)f; }

static void ctype_table() {
    static char t[257];
    for (int k = 0; k < 128; k++) {
        int v = 0;
        if (k >= 'A' && k <= 'Z') v |= 1; if (k >= 'a' && k <= 'z') v |= 2; if (k >= '0' && k <= '9') v |= 4;
        if (k == ' ' || (k >= 9 && k <= 13)) v |= 8; if ((k >= 33 && k <= 47) || (k >= 58 && k <= 64) || (k >= 91 && k <= 96) || (k >= 123 && k <= 126)) v |= 16;
        if (k < 32 || k == 127) v |= 32; if ((k >= 'A' && k <= 'F') || (k >= 'a' && k <= 'f')) v |= 64; if (k == ' ') v |= 128;
        t[k + 1] = (char)v;
    }
    bionicCtype = t;
}

bool engineLoad() {
    static bool done; if (done) return true;
    char *b = (char *)mmap((void *)BASE, IMAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE | MAP_NORESERVE, -1, 0);
    if (b != (char *)BASE) { fprintf(stderr, "engine: address %#llx is taken\n", BASE); return false; }
    const auto *eh = reinterpret_cast<const ElfW(Ehdr) *>(film_image);
    const auto *ph = reinterpret_cast<const ElfW(Phdr) *>(film_image + eh->e_phoff); const ElfW(Dyn) *dyn = nullptr;
    for (int i = 0; i < eh->e_phnum; i++) {
        phdr[phdrs++] = ph[i];
        if (ph[i].p_type == PT_LOAD) memcpy(b + ph[i].p_vaddr, film_image + ph[i].p_offset, ph[i].p_filesz);
        if (ph[i].p_type == PT_DYNAMIC) dyn = (ElfW(Dyn) *)(b + ph[i].p_vaddr);
    }
    u64 sym = 0, str = 0, rela = 0, relasz = 0, plt = 0, pltsz = 0, init = 0, initsz = 0;
    for (; dyn->d_tag; dyn++) switch (dyn->d_tag) {
        case DT_SYMTAB: sym = dyn->d_un.d_ptr; break; case DT_STRTAB: str = dyn->d_un.d_ptr; break;
        case DT_RELA: rela = dyn->d_un.d_ptr; break; case DT_RELASZ: relasz = dyn->d_un.d_val; break;
        case DT_JMPREL: plt = dyn->d_un.d_ptr; break; case DT_PLTRELSZ: pltsz = dyn->d_un.d_val; break;
        case DT_INIT_ARRAY: init = dyn->d_un.d_ptr; break; case DT_INIT_ARRAYSZ: initsz = dyn->d_un.d_val; break;
    }
    ctype_table(); stderrVariable = stderr;
    auto symbol = [&](u32 k) -> u64 {
        auto *s = (ElfW(Sym) *)(b + sym) + k; if (s->st_shndx) return BASE + s->st_value;
        const char *n = b + str + s->st_name;
        if (!strcmp(n, "_ctype_")) return (u64)&bionicCtype;
        if (!strcmp(n, "stderr")) return (u64)&stderrVariable;
        if (!strcmp(n, "__sF")) return (u64)sF;
        for (int i = 0; i < importCount; i++) if (!strcmp(n, importNames[i])) return BASE + STUBS + 16 * i;
        fprintf(stderr, "engine: unknown import %s\n", n); return 0;
    };
    auto apply = [&](u64 at, u64 size) {
        for (u64 k = 0; k < size / sizeof(ElfW(Rela)); k++) {
            auto *r = (ElfW(Rela) *)(b + at) + k; u32 t = ELF64_R_TYPE(r->r_info), s = ELF64_R_SYM(r->r_info); u64 *o = (u64 *)(b + r->r_offset);
            if (t == 1027) *o = BASE + r->r_addend; else if (t == 257) *o = symbol(s) + r->r_addend; else if (t == 1025 || t == 1026) *o = symbol(s) + r->r_addend;
            else { fprintf(stderr, "engine: relocation type %u\n", t); return false; }
        }
        return true;
    };
    if (!apply(rela, relasz) || !apply(plt, pltsz)) return false;
    table = (Fn *)calloc((textEnd - textStart) / 4 + 1, sizeof(Fn));
    for (int i = 0; i < entryCount; i++) table[(entries[i].at - textStart) >> 2] = entries[i].f;
    // code and constants stay read-only, as on the phone
    for (int i = 0; i < phdrs; i++) if (phdr[i].p_type == PT_LOAD && !(phdr[i].p_flags & PF_W)) mprotect(b + (phdr[i].p_vaddr & ~4095ull), phdr[i].p_filesz, PROT_READ);
    struct sigaction sa{}; sa.sa_sigaction = on_fault; sa.sa_flags = SA_SIGINFO; for (int s : {SIGSEGV, SIGBUS, SIGILL, SIGFPE}) sigaction(s, &sa, nullptr);
    for (u64 k = 0; k < initsz / 8; k++) if (u64 fn = LD(u64, BASE + init + 8 * k)) guest_call(fn, {0, 0, 0});
    return done = true;
}

u64 jniStub(int k) { return BASE + JNI_STUBS + 16 * k; }

void w_dl_iterate_phdr(Ctx *c) {
    u64 f = c->x[0], arg = c->x[1]; dl_phdr_info i{}; i.dlpi_addr = BASE; i.dlpi_name = "libfilm.so"; i.dlpi_phdr = phdr; i.dlpi_phnum = phdrs; i.dlpi_adds = 1;
    c->x[0] = (u64)&i; c->x[1] = sizeof i; c->x[2] = arg; call_address(c, f);
}

// ---- system --------------------------------------------------------------------------------------------------------
u64 i_getauxval(u64 k) { return k == 16 ? 1 << 8 : 0; }         // of the ARM features only the atomic instructions are announced
u64 i_sysconf(u64 k) {
    switch (k) {
        case 39: case 40: return (u64)sysconf(_SC_PAGESIZE); case 96: return (u64)sysconf(_SC_NPROCESSORS_CONF); case 97: return (u64)sysconf(_SC_NPROCESSORS_ONLN);
        case 98: return (u64)sysconf(_SC_PHYS_PAGES); case 99: return (u64)sysconf(_SC_AVPHYS_PAGES);
    }
    fprintf(stderr, "engine: sysconf %llu\n", (unsigned long long)k); return ~0ull;
}
void w_syscall(Ctx *c) {
    long n; switch (c->x[0]) { case 178: n = SYS_gettid; break; case 98: n = SYS_futex; break; case 270: n = SYS_process_vm_readv; break; default: fprintf(stderr, "engine: system call %llu\n", (unsigned long long)c->x[0]); missing("system call"); }
    c->x[0] = (u64)syscall(n, c->x[1], c->x[2], c->x[3], c->x[4], c->x[5], c->x[6]);
}
static void put_stat(u64 d, const struct stat &s) {
    memset(VP(d), 0, 128); ST(u64, d, s.st_dev); ST(u64, d + 8, s.st_ino); ST(u32, d + 16, s.st_mode); ST(u32, d + 20, s.st_nlink); ST(u32, d + 24, s.st_uid); ST(u32, d + 28, s.st_gid);
    ST(u64, d + 32, s.st_rdev); ST(u64, d + 48, s.st_size); ST(u32, d + 56, s.st_blksize); ST(u64, d + 64, s.st_blocks);
    static_assert(sizeof(timespec) == 16);
    memcpy(VP(d + 72), &s.st_atim, sizeof(timespec));
    memcpy(VP(d + 88), &s.st_mtim, sizeof(timespec));
    memcpy(VP(d + 104), &s.st_ctim, sizeof(timespec));
}
u64 i_stat(u64 p, u64 d) { struct stat s; int r = stat(CS(p), &s); if (!r) put_stat(d, s); return I32(r); }
u64 i_fstat(u64 fd, u64 d) { struct stat s; int r = fstat((int)fd, &s); if (!r) put_stat(d, s); return I32(r); }
u64 i_uncompress(u64 d, u64 dn, u64 s, u64 sn) { return I32(uncompress(P(Bytef, d), P(uLongf, dn), P(Bytef, s), sn)); }
u64 i_strerror_r(u64 e, u64 b, u64 n) { return I32(__xpg_strerror_r((int)e, P(char, b), n)); }
u64 i_wcslen(u64 s) { return wcslen(P(wchar_t, s)); }
u64 i_wmemchr(u64 s, u64 v, u64 n) { return (u64)wmemchr(P(wchar_t, s), (wchar_t)v, n); }
u64 i_wmemcmp(u64 a, u64 b, u64 n) { return I32(wmemcmp(P(wchar_t, a), P(wchar_t, b), n)); }
u64 i_wcstol(u64 s, u64 e, u64 b) { return (u64)wcstol(P(wchar_t, s), P(wchar_t *, e), (int)b); }
u64 i_wcstoll(u64 s, u64 e, u64 b) { return (u64)wcstoll(P(wchar_t, s), P(wchar_t *, e), (int)b); }
u64 i_wcstoul(u64 s, u64 e, u64 b) { return wcstoul(P(wchar_t, s), P(wchar_t *, e), (int)b); }
u64 i_wcstoull(u64 s, u64 e, u64 b) { return wcstoull(P(wchar_t, s), P(wchar_t *, e), (int)b); }
double i_wcstod(u64 s, u64 e) { return wcstod(P(wchar_t, s), P(wchar_t *, e)); }
float i_wcstof(u64 s, u64 e) { return wcstof(P(wchar_t, s), P(wchar_t *, e)); }

void w_qsort(Ctx *c) {
    static thread_local Ctx *k; static thread_local u64 f; Ctx *k0 = k; u64 f0 = f; k = c; f = c->x[3];
    qsort(VP(c->x[0]), c->x[1], c->x[2], [](const void *a, const void *b) { k->x[0] = (u64)a; k->x[1] = (u64)b; call_address(k, f); return (int)k->x[0]; });
    k = k0; f = f0;
}

// ---- printing and scanning with ARM's variable arguments ------------------------------------------------------------
struct Args {
    Ctx *c = nullptr; int ng = 8, nf = 8; u64 stack = 0;        // from the registers of a call ...
    u64 gr = 0, vr = 0; s32 go = 0, vo = 0;                     // ... or from a va_list
    Args(Ctx *c, int used) : c(c), ng(used), nf(0), stack(c->x[31]) {}
    explicit Args(u64 v) : stack(LD(u64, v)), gr(LD(u64, v + 8)), vr(LD(u64, v + 16)), go(LD(s32, v + 24)), vo(LD(s32, v + 28)) {}
    u64 on_stack() { u64 v = LD(u64, stack); stack += 8; return v; }
    u64 i() { if (c) return ng < 8 ? c->x[ng++] : on_stack(); if (go < 0) { u64 v = LD(u64, gr + go); go += 8; return v; } return on_stack(); }
    double d() { if (c && nf < 8) return D0(c->v[nf++]); if (!c && vo < 0) { double v = LD(double, vr + vo); vo += 16; return v; } u64 v = on_stack(); double r; memcpy(&r, &v, 8); return r; }
};

std::string guest_format(const char *f, Args &a) {
    std::string out;
    while (*f) {
        if (*f != '%') { out += *f++; continue; }
        if (f[1] == '%') { out += '%'; f += 2; continue; }
        std::string s = "%"; f++; int len = 0;
        while (*f && strchr("-+ #0123456789.*", *f)) { if (*f == '*') s += std::to_string((int)a.i()); else s += *f; f++; }
        while (*f && strchr("hlLqjzt", *f)) { len += *f == 'h' ? -1 : *f == 'L' ? 100 : 1; f++; }
        char k = *f++, b[512]; std::string big;
        if (strchr("diouxX", k)) { u64 v = a.i(); s += "ll"; s += k; bool sg = k == 'd' || k == 'i';
            if (len <= 0) v = sg ? (u64)(s64)(s32)v : (u32)v; if (len == -1) v = sg ? (u64)(s64)(s16)v : (u16)v; if (len == -2) v = sg ? (u64)(s64)(s8)v : (u8)v; snprintf(b, sizeof b, s.c_str(), v); }
        else if (strchr("eEfFgGaA", k)) { if (len >= 100) missing("printing a long double"); s += k; double v = a.d(); int n = snprintf(b, sizeof b, s.c_str(), v); if (n >= (int)sizeof b) { big.resize(n + 1); snprintf(big.data(), n + 1, s.c_str(), v); big.resize(n); } }
        else if (k == 'c') { s += k; snprintf(b, sizeof b, s.c_str(), (int)a.i()); if (!b[0]) { out += '\0'; continue; } }
        else if (k == 's') { s += k; const char *v = CS(a.i()); if (!v) v = "(null)"; int n = snprintf(b, sizeof b, s.c_str(), v); if (n >= (int)sizeof b) { big.resize(n + 1); snprintf(big.data(), n + 1, s.c_str(), v); big.resize(n); } }
        else if (k == 'p') { s += k; snprintf(b, sizeof b, s.c_str(), VP(a.i())); }
        else missing(("format " + s + k).c_str());
        out += big.empty() ? b : big;
    }
    return out;
}
static u64 put(u64 d, u64 n, const std::string &s) { if (n) { size_t k = s.size() < n ? s.size() : n - 1; memcpy(VP(d), s.data(), k); P(char, d)[k] = 0; } return I32(s.size()); }
void w_fprintf(Ctx *c) { Args a(c, 2); std::string s = guest_format(CS(c->x[1]), a); c->x[0] = I32(fwrite(s.data(), 1, s.size(), host_file(c->x[0]))); }
void w_vfprintf(Ctx *c) { Args a(c->x[2]); std::string s = guest_format(CS(c->x[1]), a); c->x[0] = I32(fwrite(s.data(), 1, s.size(), host_file(c->x[0]))); }
void w_snprintf(Ctx *c) { Args a(c, 3); c->x[0] = put(c->x[0], c->x[1], guest_format(CS(c->x[2]), a)); }
void w_vsnprintf(Ctx *c) { Args a(c->x[3]); c->x[0] = put(c->x[0], c->x[1], guest_format(CS(c->x[2]), a)); }
void w___vsnprintf_chk(Ctx *c) { Args a(c->x[5]); c->x[0] = put(c->x[0], c->x[1], guest_format(CS(c->x[4]), a)); }
void w___vsprintf_chk(Ctx *c) { Args a(c->x[4]); std::string s = guest_format(CS(c->x[3]), a); if (s.size() >= c->x[2]) missing("sprintf past its buffer"); c->x[0] = put(c->x[0], s.size() + 1, s); }
void w_vasprintf(Ctx *c) { Args a(c->x[2]); std::string s = guest_format(CS(c->x[1]), a); *P(char *, c->x[0]) = strdup(s.c_str()); c->x[0] = I32(s.size()); }
void w___android_log_print(Ctx *c) { Args a(c, 3); std::string s = guest_format(CS(c->x[2]), a); fprintf(stderr, "[%s] %s\n", CS(c->x[1]), s.c_str()); c->x[0] = 1; }
void w_syslog(Ctx *c) { Args a(c, 2); fprintf(stderr, "[syslog] %s\n", guest_format(CS(c->x[1]), a).c_str()); }
static void scan(Ctx *c, int used, bool file) {
    Args a(c, used); void *p[16]; for (auto &q : p) q = VP(a.i());
    c->x[0] = I32(file ? fscanf(host_file(c->x[0]), CS(c->x[1]), p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[15])
                       : sscanf(CS(c->x[0]), CS(c->x[1]), p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11], p[12], p[13], p[14], p[15]));
}
void w_sscanf(Ctx *c) { scan(c, 2, false); }
void w_fscanf(Ctx *c) { scan(c, 2, true); }
void w_swprintf(Ctx *) { missing("swprintf"); }
void w_strtold(Ctx *) { missing("strtold"); }
void w_wcstold(Ctx *) { missing("wcstold"); }

// ---- EGL and OpenGL ES: no display, so the engine sees them as missing ----------------------------------------------
void w_eglGetDisplay(Ctx *c) { c->x[0] = 0; }
void w_eglGetCurrentDisplay(Ctx *c) { c->x[0] = 0; }
void w_eglGetCurrentContext(Ctx *c) { c->x[0] = 0; }
void w_eglGetCurrentSurface(Ctx *c) { c->x[0] = 0; }
void w_eglInitialize(Ctx *c) { c->x[0] = 0; }
void w_eglMakeCurrent(Ctx *c) { c->x[0] = 0; }
void w_eglGetProcAddress(Ctx *c) { c->x[0] = 0; }
#define NO(n) void w_##n(Ctx *) { missing(#n " without a display"); }
NO(eglChooseConfig) NO(eglCreateContext) NO(eglCreatePbufferSurface) NO(eglDestroyContext) NO(eglDestroySurface) NO(glAttachShader) NO(glBeginQuery) NO(glBindBuffer) NO(glBindBufferBase)
NO(glBufferData) NO(glBufferSubData) NO(glCompileShader) NO(glCreateProgram) NO(glCreateShader) NO(glDeleteBuffers) NO(glDeleteProgram) NO(glDeleteQueries) NO(glDeleteShader) NO(glDispatchCompute)
NO(glEndQuery) NO(glGenBuffers) NO(glGenQueries) NO(glGetError) NO(glGetIntegerv) NO(glGetProgramInfoLog) NO(glGetProgramiv) NO(glGetQueryObjectuiv) NO(glGetQueryiv) NO(glGetShaderInfoLog)
NO(glGetShaderiv) NO(glGetString) NO(glGetStringi) NO(glGetUniformLocation) NO(glLinkProgram) NO(glMapBufferRange) NO(glMemoryBarrier) NO(glShaderSource) NO(glUniform1ui) NO(glUnmapBuffer) NO(glUseProgram)
