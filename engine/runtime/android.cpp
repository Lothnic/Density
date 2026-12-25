// The Java side as the engine sees it: a Renderer object, strings, arrays and bitmaps behind the JNI table.
#include "host.h"
#include "engine.h"
#include <fcntl.h>
#include <map>
#include <memory>
#include <mutex>

u64 jniStub(int); u64 guest_call(u64, std::initializer_list<u64>); Ctx *guest();

namespace {
struct Obj { enum K { Class, Method, String, Bitmap, Floats, Ints, Longs, Renderer } k; std::string s; Picture *p = nullptr; std::vector<float> f; std::vector<s32> i; std::vector<s64> l; };
struct Session {
    std::vector<std::unique_ptr<Obj>> all; std::string error; bool thrown = false; Render *out = nullptr; const std::function<bool(int)> *progress = nullptr; const std::function<void(int, int)> *size = nullptr;
    std::vector<std::unique_ptr<Picture>> pictures;
    Obj *make(Obj::K k, std::string s = "") { all.emplace_back(new Obj{k, std::move(s)}); return all.back().get(); }
};
Session *S;                                     // one render at a time
std::mutex lock;
u64 functions[256];
struct { u64 table; } env;

const char *const known[][2] = {};

struct Va { u64 stack, gr, vr; s32 go, vo;
    explicit Va(u64 v) : stack(LD(u64, v)), gr(LD(u64, v + 8)), vr(LD(u64, v + 16)), go(LD(s32, v + 24)), vo(LD(s32, v + 28)) {}
    u64 i() { if (go < 0) { u64 v = LD(u64, gr + go); go += 8; return v; } u64 v = LD(u64, stack); stack += 8; return v; } };

u64 callback(const std::string &m, u64 va) {
    Va a(va);
    if (m == "update") return S->progress && *S->progress ? (*S->progress)((int)a.i()) : 1;
    if (m == "wantsPreview" || m == "getGpuTimers") return 0;
    if (m == "getOptimizedScan") return 1;
    if (m == "allocate") { int w = (int)a.i(), h = (int)a.i(); if (S->size && *S->size) (*S->size)(w, h); S->pictures.emplace_back(new Picture{w, h, std::vector<u32>((size_t)w * h)}); Obj *o = S->make(Obj::Bitmap); o->p = S->pictures.back().get(); return (u64)o; }
    if (m == "usingBackend") { if (S->out) S->out->backend = P(Obj, a.i())->s; return 0; }
    if (m == "gpuSample" || m == "showPreview") return 0;
    missing(("Java method " + m).c_str());
}
}

void jni_call(Ctx *c, int k) {
    u64 *x = c->x; std::lock_guard<std::mutex> g(lock);
    switch (k) {
        case 6: x[0] = (u64)S->make(Obj::Class, CS(x[1])); return;                                      // FindClass
        case 14: S->thrown = true; S->error = P(Obj, x[1])->s + ": " + CS(x[2]); x[0] = 0; return;      // ThrowNew
        case 23: return;                                                                                // DeleteLocalRef
        case 31: x[0] = (u64)S->make(Obj::Class, "object"); return;                                     // GetObjectClass
        case 33: x[0] = (u64)S->make(Obj::Method, CS(x[2])); return;                                    // GetMethodID
        case 35: case 38: case 62: x[0] = callback(P(Obj, x[2])->s, x[3]); return;                      // CallObject/Boolean/VoidMethodV
        case 167: x[0] = (u64)S->make(Obj::String, CS(x[1])); return;                                   // NewStringUTF
        case 169: if (x[2]) *P(u8, x[2]) = 0; x[0] = (u64)P(Obj, x[1])->s.c_str(); return;              // GetStringUTFChars
        case 170: return;                                                                               // ReleaseStringUTFChars
        case 171: { Obj *o = P(Obj, x[1]); x[0] = o->k == Obj::Floats ? o->f.size() : o->k == Obj::Ints ? o->i.size() : o->l.size(); return; }
        case 180: { Obj *o = S->make(Obj::Longs); o->l.resize((u32)x[1]); x[0] = (u64)o; return; }
        case 181: { Obj *o = S->make(Obj::Floats); o->f.resize((u32)x[1]); x[0] = (u64)o; return; }
        case 205: memcpy(VP(x[4]), P(Obj, x[1])->f.data() + (s32)x[2], 4 * (u64)(u32)x[3]); return;     // GetFloatArrayRegion
        case 211: memcpy(P(Obj, x[1])->i.data() + (s32)x[2], VP(x[4]), 4 * (u64)(u32)x[3]); return;
        case 212: memcpy(P(Obj, x[1])->l.data() + (s32)x[2], VP(x[4]), 8 * (u64)(u32)x[3]); return;
        case 213: memcpy(P(Obj, x[1])->f.data() + (s32)x[2], VP(x[4]), 4 * (u64)(u32)x[3]); return;
        case 228: x[0] = S->thrown; return;                                                             // ExceptionCheck
    }
    char b[64]; snprintf(b, sizeof b, "JNI function %d", k); missing(b);
}

u64 i_AndroidBitmap_getInfo(u64, u64 b, u64 i) { Picture *p = P(Obj, b)->p; u32 v[5] = {(u32)p->w, (u32)p->h, (u32)p->w * 4, 1, 0}; memcpy(VP(i), v, 20); return 0; }
u64 i_AndroidBitmap_lockPixels(u64, u64 b, u64 o) { ST(u64, o, (u64)P(Obj, b)->p->px.data()); return 0; }
u64 i_AndroidBitmap_unlockPixels(u64, u64) { return 0; }

static u64 environment() { if (!env.table) { for (int k = 0; k < 256; k++) functions[k] = jniStub(k); env.table = (u64)functions; } return (u64)&env; }

Render engineRender(const std::string &raw, const std::string &folder, const Settings &s, const std::function<bool(int)> &progress, const std::function<void(int, int)> &size) {
    Render out; Session session; session.out = &out; session.progress = &progress; session.size = &size; S = &session;
    Obj *self = session.make(Obj::Renderer), *path = session.make(Obj::String, raw), *dir = session.make(Obj::String, folder);
    Ctx *c = guest(); u64 *x = c->x, sp = x[31];
    // render(env, this, jpeg, original, directory, stock, seed, classic | zoom, restore, film, lift, warmth, gate, proofX, proofY | rest on the stack in order
    x[0] = environment(); x[1] = (u64)self; x[2] = 0; x[3] = (u64)path; x[4] = (u64)dir; x[5] = (u32)s.stock; x[6] = (u32)s.seed; x[7] = s.classic;
    float f[8] = {s.zoom, s.restore, s.film, s.lift, s.warmth, s.gate, -1, -1}; for (int k = 0; k < 8; k++) c->v[k] = FS(f[k]);
    x[31] = (sp - 256) & ~15ull; u64 q = x[31]; auto word = [&](u64 v) { ST(u64, q, v); q += 8; };
    word(s.match); word(0 /* TIFF master */); word((u32)s.cap); word((u32)s.mode); word(0 /* proof width */); word(0 /* proof height */); word(s.alternate); word(s.smoothBlue);
    x[29] = x[30] = 0;
    try { call_address(c, BASE + 0x8f35c); } catch (GuestJump &) { out.error = "an exception left the engine"; }
    Obj *r = P(Obj, x[0]); x[31] = sp;
    if (session.thrown) out.error = session.error; else if (!r || r->k != Obj::Bitmap) out.error = "no picture"; else out.picture = std::move(*r->p);
    S = nullptr; return out;
}

// studyField(photo, original, stock, classic, zoom, restore, cap)
Study engineStudy(const std::string &raw, const Settings &s) {
    Study out; Session session; S = &session; Obj *self = session.make(Obj::Renderer), *path = session.make(Obj::String, raw);
    Ctx *c = guest(); u64 *x = c->x, sp = x[31];
    x[0] = environment(); x[1] = (u64)self; x[2] = 0; x[3] = (u64)path; x[4] = (u32)s.stock; x[5] = s.classic; x[6] = (u32)s.cap; c->v[0] = FS(s.zoom); c->v[1] = FS(s.restore);
    x[31] = (sp - 256) & ~15ull; x[29] = x[30] = 0;
    try { call_address(c, BASE + 0x979dc); } catch (GuestJump &) { out.error = "an exception left the engine"; }
    Obj *r = P(Obj, x[0]); x[31] = sp;
    if (session.thrown) out.error = session.error; else if (!r || r->k != Obj::Floats || r->f.size() < 2) out.error = "no picture"; else out.field = std::move(r->f);
    S = nullptr; return out;
}
// studyPreview(field, stock, settings of the draft and of the finished photo, finished photo or null, picture to fill, alternate)
Render engineProof(const Study &study, const Settings &s) {
    Render out; Session session; S = &session; Obj *self = session.make(Obj::Renderer), *field = session.make(Obj::Floats), *all = session.make(Obj::Floats), *into = session.make(Obj::Bitmap);
    field->f = study.field; for (int k = 0; k < 2; k++) for (float v : {s.film, s.lift, s.match ? 1.f : 0.f, s.warmth}) all->f.push_back(v);
    Picture p{study.w(), study.h(), std::vector<u32>((size_t)study.w() * study.h())}; into->p = &p;
    try { guest_call(BASE + 0x98420, {environment(), (u64)self, (u64)field, (u64)(u32)s.stock, (u64)all, 0, (u64)into, (u64)s.alternate}); } catch (GuestJump &) { out.error = "an exception left the engine"; }
    if (session.thrown) out.error = session.error; else out.picture = std::move(p);
    S = nullptr; return out;
}

std::string engineCheckRaw(const std::string &raw, int cap) {
    Session session; S = &session; int fd = open(raw.c_str(), O_RDONLY); if (fd < 0) return "cannot open the file";
    Obj *r = P(Obj, guest_call(BASE + 0x99254, {environment(), (u64)session.make(Obj::Renderer), (u64)fd, (u64)cap})); close(fd);
    std::string t = session.thrown ? session.error : r ? r->s : "nothing"; S = nullptr; return t;
}
