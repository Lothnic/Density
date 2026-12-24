// LumenCoreModule.kt's native half: strings, a Bitmap's pixels and C++ exceptions across JNI.
#include <android/bitmap.h>
#include <jni.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include "develop.h"

namespace {
std::string text(JNIEnv* env, jstring s) {
    const char* c = env->GetStringUTFChars(s, nullptr);
    std::string out = c ? c : "";
    if (c) env->ReleaseStringUTFChars(s, c);
    return out;
}

// Runs f; a C++ exception becomes a Java RuntimeException with its message.
template <class F>
auto guarded(JNIEnv* env, F f) -> decltype(f()) {
    try {
        return f();
    } catch (const std::exception& e) {
        env->ThrowNew(env->FindClass("java/lang/RuntimeException"), e.what());
    }
    return decltype(f())();
}

// A Bitmap's pixels, for as long as this lives.
struct Pixels {
    JNIEnv* env;
    jobject bitmap;
    AndroidBitmapInfo info{};
    void* data = nullptr;
    Pixels(JNIEnv* e, jobject b) : env(e), bitmap(b) {
        if (AndroidBitmap_getInfo(env, bitmap, &info) != ANDROID_BITMAP_RESULT_SUCCESS || info.format != ANDROID_BITMAP_FORMAT_RGBA_8888)
            throw std::invalid_argument("Expected an RGBA photo");
        if (AndroidBitmap_lockPixels(env, bitmap, &data) != ANDROID_BITMAP_RESULT_SUCCESS) throw std::runtime_error("Cannot read the photo");
    }
    Pixels(const Pixels&) = delete;
    ~Pixels() { AndroidBitmap_unlockPixels(env, bitmap); }
};
}  // namespace

// One film per line: key, name, category, ISO, halation, bloom, separated by tabs.
extern "C" JNIEXPORT jstring JNICALL Java_studio_lumen_core_LumenCoreModule_nativeFilms(JNIEnv* env, jobject) {
    return guarded(env, [&] {
        std::string out;
        for (const Stock& s : loadStocks("", ""))  // halation and bloom as the desktop's stock looks set them
            out += s.key + '\t' + s.name + '\t' + s.category + '\t' + std::to_string(s.iso) + '\t' +
                   std::to_string(int(std::nearbyint(std::min(100., s.strength * 60)))) + '\t' +
                   std::to_string(int(std::nearbyint(100 * s.bloom))) + '\n';
        return env->NewStringUTF(out.c_str());
    });
}

extern "C" JNIEXPORT jbyteArray JNICALL Java_studio_lumen_core_LumenCoreModule_nativeTable(JNIEnv* env, jobject, jstring films, jstring film) {
    return guarded(env, [&]() -> jbyteArray {
        const auto t = tableRgba(text(env, films), text(env, film));
        jbyteArray out = env->NewByteArray(jsize(t.size()));
        if (out) env->SetByteArrayRegion(out, 0, jsize(t.size()), reinterpret_cast<const jbyte*>(t.data()));
        return out;
    });
}

extern "C" JNIEXPORT void JNICALL Java_studio_lumen_core_LumenCoreModule_nativeDevelop(
    JNIEnv* env, jobject, jobject bitmap, jstring raw, jint orientation, jdouble zoom, jstring films, jstring film, jobjectArray keys, jdoubleArray values) {
    guarded(env, [&] {
        std::map<std::string, double> grade;
        const jsize n = env->GetArrayLength(keys);
        std::vector<double> v(static_cast<size_t>(n));
        env->GetDoubleArrayRegion(values, 0, n, v.data());
        for (jsize i = 0; i < n; ++i) {
            auto key = static_cast<jstring>(env->GetObjectArrayElement(keys, i));
            grade[text(env, key)] = v[size_t(i)];
            env->DeleteLocalRef(key);
        }
        const std::string dir = text(env, films), stock = text(env, film), dng = raw ? text(env, raw) : "";
        setupRendering();  // OpenMP's thread count is per calling thread
        const Pixels p(env, bitmap);
        const auto px = static_cast<uint8_t*>(p.data);
        const int w = int(p.info.width), h = int(p.info.height);
        if (dng.empty()) developRgba(px, w, h, p.info.stride, dir, stock, grade);
        else developRaw(px, w, h, p.info.stride, dng, orientation, zoom, dir, stock, grade);
    });
}

extern "C" JNIEXPORT void JNICALL Java_studio_lumen_core_LumenCoreModule_nativeTurn(JNIEnv* env, jobject, jobject from, jobject to, jint quarters) {
    guarded(env, [&] {
        setupRendering();
        const Pixels a(env, from), b(env, to);
        if (b.info.width != (quarters == 2 ? a.info.width : a.info.height) || b.info.height != (quarters == 2 ? a.info.height : a.info.width))
            throw std::invalid_argument("Bad turn");
        turnRgba(static_cast<const uint32_t*>(a.data), int(a.info.width), int(a.info.height), a.info.stride / 4, quarters,
                 static_cast<uint32_t*>(b.data), b.info.stride / 4);
    });
}
