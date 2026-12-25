// Outside functions called directly from the translated code (i_NAME), plus the small macros its functions use.
#pragma once
#include "guest.h"
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <ctime>
#include <type_traits>
#include <pthread.h>
#include <strings.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vulkan/vulkan.h>

#define LOCALS u64 ca = 0, cb = 0; u32 fn = 0, fz = 0, fc = 0, fv = 0; float sfa = 0, sfb = 0; double dfa = 0, dfb = 0; \
    (void)ca, (void)cb, (void)fn, (void)fz, (void)fc, (void)fv, (void)sfa, (void)sfb, (void)dfa, (void)dfb;
#ifdef CHECKED          // every call must bring back the stack pointer and return address it was given
void note_enter(Ctx *, u64 at);
[[noreturn]] void bad_return(Ctx *, u64 sp, u64 lr);
#define ENTER(at) note_enter(c, at);
#define RET(at) do { c->x[30] = x30; c->x[31] = sp; return; } while (0)
#define CALLED() if (__builtin_expect(c->x[31] != sp || c->x[30] != x30, 0)) bad_return(c, sp, x30);
#else
#define ENTER(at)
#define RET(at) return
#define CALLED()
#endif
#define TRY(call, pad) try { call } catch (GuestJump &j_) { if (j_.pc != BASE + 0x##pad##ull || j_.sp != sp) throw; x0 = j_.x0; x1 = j_.x1; goto L_##pad; }

#define P(T, v) ((T *)(v))
#define VP(v) ((void *)(v))
#define CS(v) ((const char *)(v))
#define I32(e) ((u64)(u32)(e))
[[noreturn]] void missing(const char *name);

FILE *host_file(u64 f);                         // also understands bionic's __sF array

// ---- memory and strings ----
ALWAYS u64 i_malloc(u64 n) { return (u64)malloc(n); }
ALWAYS u64 i_calloc(u64 n, u64 m) { return (u64)calloc(n, m); }
ALWAYS u64 i_realloc(u64 p, u64 n) { return (u64)realloc(VP(p), n); }
ALWAYS void i_free(u64 p) { free(VP(p)); }
ALWAYS u64 i_posix_memalign(u64 p, u64 a, u64 n) { return I32(posix_memalign(P(void *, p), a, n)); }
ALWAYS u64 i_memcpy(u64 d, u64 s, u64 n) { memcpy(VP(d), VP(s), n); return d; }
ALWAYS u64 i_memmove(u64 d, u64 s, u64 n) { memmove(VP(d), VP(s), n); return d; }
ALWAYS u64 i_memset(u64 d, u64 v, u64 n) { memset(VP(d), (int)v, n); return d; }
ALWAYS u64 i_memcmp(u64 a, u64 b, u64 n) { return I32(memcmp(VP(a), VP(b), n)); }
ALWAYS u64 i_memchr(u64 a, u64 v, u64 n) { return (u64)memchr(VP(a), (int)v, n); }
ALWAYS u64 i___memcpy_chk(u64 d, u64 s, u64 n, u64 z) { if (n > z) missing("memcpy past its buffer"); return i_memcpy(d, s, n); }
ALWAYS u64 i___memset_chk(u64 d, u64 v, u64 n, u64 z) { if (n > z) missing("memset past its buffer"); return i_memset(d, v, n); }
ALWAYS u64 i_strlen(u64 s) { return strlen(CS(s)); }
ALWAYS u64 i_strcmp(u64 a, u64 b) { return I32(strcmp(CS(a), CS(b))); }
ALWAYS u64 i_strncmp(u64 a, u64 b, u64 n) { return I32(strncmp(CS(a), CS(b), n)); }
ALWAYS u64 i_strcasecmp(u64 a, u64 b) { return I32(strcasecmp(CS(a), CS(b))); }
ALWAYS u64 i_strncasecmp(u64 a, u64 b, u64 n) { return I32(strncasecmp(CS(a), CS(b), n)); }
ALWAYS u64 i_strchr(u64 a, u64 v) { return (u64)strchr(CS(a), (int)v); }
ALWAYS u64 i_strstr(u64 a, u64 b) { return (u64)strstr(CS(a), CS(b)); }
ALWAYS u64 i_strcpy(u64 d, u64 s) { strcpy(P(char, d), CS(s)); return d; }
ALWAYS u64 i_strcat(u64 d, u64 s) { strcat(P(char, d), CS(s)); return d; }
ALWAYS u64 i_strncpy(u64 d, u64 s, u64 n) { strncpy(P(char, d), CS(s), n); return d; }
ALWAYS u64 i_strtok_r(u64 s, u64 d, u64 p) { return (u64)strtok_r(P(char, s), CS(d), P(char *, p)); }
ALWAYS u64 i___strchr_chk(u64 a, u64 v, u64) { return i_strchr(a, v); }
ALWAYS u64 i___strrchr_chk(u64 a, u64 v, u64) { return (u64)strrchr(CS(a), (int)v); }
ALWAYS u64 i___strcpy_chk(u64 d, u64 s, u64 z) { if (strlen(CS(s)) + 1 > z) missing("strcpy past its buffer"); return i_strcpy(d, s); }
ALWAYS u64 i___strcat_chk(u64 d, u64 s, u64 z) { if (strlen(CS(d)) + strlen(CS(s)) + 1 > z) missing("strcat past its buffer"); return i_strcat(d, s); }
ALWAYS u64 i___strncat_chk(u64 d, u64 s, u64 n, u64 z) { if (strlen(CS(d)) + strnlen(CS(s), n) + 1 > z) missing("strncat past its buffer"); strncat(P(char, d), CS(s), n); return d; }
ALWAYS u64 i___strncpy_chk(u64 d, u64 s, u64 n, u64 z) { if (n > z) missing("strncpy past its buffer"); return i_strncpy(d, s, n); }
ALWAYS u64 i___strncpy_chk2(u64 d, u64 s, u64 n, u64 z, u64) { return i___strncpy_chk(d, s, n, z); }
u64 i_wcslen(u64), i_wmemchr(u64, u64, u64), i_wmemcmp(u64, u64, u64), i_wcstol(u64, u64, u64), i_wcstoll(u64, u64, u64), i_wcstoul(u64, u64, u64), i_wcstoull(u64, u64, u64);
double i_wcstod(u64, u64); float i_wcstof(u64, u64);
ALWAYS double i_atof(u64 s) { return atof(CS(s)); }
ALWAYS u64 i_atoi(u64 s) { return I32(atoi(CS(s))); }
ALWAYS double i_strtod(u64 s, u64 e) { return strtod(CS(s), P(char *, e)); }
ALWAYS float i_strtof(u64 s, u64 e) { return strtof(CS(s), P(char *, e)); }
ALWAYS u64 i_strtol(u64 s, u64 e, u64 b) { return (u64)strtol(CS(s), P(char *, e), (int)b); }
ALWAYS u64 i_strtoll(u64 s, u64 e, u64 b) { return (u64)strtoll(CS(s), P(char *, e), (int)b); }
ALWAYS u64 i_strtoul(u64 s, u64 e, u64 b) { return strtoul(CS(s), P(char *, e), (int)b); }
ALWAYS u64 i_strtoull(u64 s, u64 e, u64 b) { return strtoull(CS(s), P(char *, e), (int)b); }
u64 i_strerror_r(u64 e, u64 b, u64 n);

// ---- mathematics ----
ALWAYS float i_cosf(float a) { return cosf(a); }
ALWAYS float i_sinf(float a) { return sinf(a); }
ALWAYS float i_expf(float a) { return expf(a); }
ALWAYS float i_exp2f(float a) { return exp2f(a); }
ALWAYS float i_logf(float a) { return logf(a); }
ALWAYS float i_log2f(float a) { return log2f(a); }
ALWAYS float i_log10f(float a) { return log10f(a); }
ALWAYS float i_powf(float a, float b) { return powf(a, b); }
ALWAYS float i_hypotf(float a, float b) { return hypotf(a, b); }
ALWAYS float i_ldexpf(float a, u64 e) { return ldexpf(a, (int)e); }
ALWAYS void i_sincosf(float a, u64 s, u64 k) { *P(float, s) = sinf(a); *P(float, k) = cosf(a); }
ALWAYS double i_cos(double a) { return cos(a); }
ALWAYS double i_exp(double a) { return exp(a); }
ALWAYS double i_log(double a) { return log(a); }
ALWAYS double i_pow(double a, double b) { return pow(a, b); }

// ---- files ----
ALWAYS u64 i_fopen(u64 p, u64 m) { return (u64)fopen(CS(p), CS(m)); }
ALWAYS u64 i_fclose(u64 f) { return I32(fclose(host_file(f))); }
ALWAYS u64 i_feof(u64 f) { return I32(feof(host_file(f))); }
ALWAYS u64 i_fflush(u64 f) { return I32(fflush(f ? host_file(f) : nullptr)); }
ALWAYS u64 i_fgetc(u64 f) { return I32(fgetc(host_file(f))); }
ALWAYS u64 i_getc_unlocked(u64 f) { return I32(getc_unlocked(host_file(f))); }
ALWAYS u64 i_fgets(u64 b, u64 n, u64 f) { return (u64)fgets(P(char, b), (int)n, host_file(f)); }
ALWAYS u64 i_fputc(u64 v, u64 f) { return I32(fputc((int)v, host_file(f))); }
ALWAYS u64 i_fread(u64 b, u64 s, u64 n, u64 f) { return fread(VP(b), s, n, host_file(f)); }
ALWAYS u64 i_fwrite(u64 b, u64 s, u64 n, u64 f) { return fwrite(VP(b), s, n, host_file(f)); }
ALWAYS u64 i_fseek(u64 f, u64 o, u64 w) { return I32(fseek(host_file(f), (long)o, (int)w)); }
ALWAYS u64 i_fseeko(u64 f, u64 o, u64 w) { return I32(fseeko(host_file(f), (off_t)o, (int)w)); }
ALWAYS u64 i_ftello(u64 f) { return (u64)ftello(host_file(f)); }
ALWAYS u64 i_access(u64 p, u64 m) { return I32(access(CS(p), (int)m)); }
u64 i_stat(u64 p, u64 s), i_fstat(u64 fd, u64 s);
ALWAYS u64 i_mmap(u64 a, u64 n, u64 pr, u64 fl, u64 fd, u64 o) { return (u64)mmap(VP(a), n, (int)pr, (int)fl, (int)fd, (off_t)o); }
ALWAYS u64 i_munmap(u64 a, u64 n) { return I32(munmap(VP(a), n)); }
u64 i_uncompress(u64 d, u64 dn, u64 s, u64 sn);

// ---- system ----
ALWAYS u64 i___errno() { return (u64)&errno; }
ALWAYS u64 i_getpid() { return I32(getpid()); }
[[noreturn]] void i_abort();
[[noreturn]] void i___stack_chk_fail();
[[noreturn]] void i___assert2(u64 file, u64 line, u64 func, u64 text);
void i_android_set_abort_message(u64 s);
ALWAYS void i_closelog() {}
ALWAYS void i_openlog(u64, u64, u64) {}
ALWAYS void i___cxa_finalize(u64) {}
ALWAYS u64 i___cxa_atexit(u64, u64, u64) { return 0; }
ALWAYS u64 i___register_atfork(u64, u64, u64, u64) { return 0; }
ALWAYS u64 i___system_property_get(u64, u64 v) { *P(char, v) = 0; return 0; }
u64 i_getauxval(u64), i_sysconf(u64);
ALWAYS u64 i_clock_gettime(u64 k, u64 t) { return I32(clock_gettime((clockid_t)k, P(timespec, t))); }
ALWAYS u64 i_nanosleep(u64 a, u64 b) { return I32(nanosleep(P(timespec, a), P(timespec, b))); }
ALWAYS u64 i_localtime(u64 t) { return (u64)localtime(P(time_t, t)); }
ALWAYS u64 i_mktime(u64 t) { return (u64)mktime(P(tm, t)); }

// ---- threads: bionic's and glibc's objects have the same size and the same all-zero start state ----
ALWAYS u64 i_pthread_self() { return (u64)pthread_self(); }
u64 i_pthread_create(u64 t, u64 attr, u64 start, u64 arg);
ALWAYS u64 i_pthread_join(u64 t, u64 r) { return I32(pthread_join((pthread_t)t, P(void *, r))); }
ALWAYS u64 i_pthread_detach(u64 t) { return I32(pthread_detach((pthread_t)t)); }
u64 i_pthread_key_create(u64 k, u64 d), i_pthread_key_delete(u64 k), i_pthread_getspecific(u64 k), i_pthread_setspecific(u64 k, u64 v);
#define MX(f) ALWAYS u64 i_##f(u64 m) { return I32(f(P(pthread_mutex_t, m))); }
MX(pthread_mutex_lock) MX(pthread_mutex_unlock) MX(pthread_mutex_trylock) MX(pthread_mutex_destroy)
#define CV(f) ALWAYS u64 i_##f(u64 m) { return I32(f(P(pthread_cond_t, m))); }
CV(pthread_cond_signal) CV(pthread_cond_broadcast) CV(pthread_cond_destroy)
#define RW(f) ALWAYS u64 i_##f(u64 m) { return I32(f(P(pthread_rwlock_t, m))); }
RW(pthread_rwlock_rdlock) RW(pthread_rwlock_wrlock) RW(pthread_rwlock_unlock)
ALWAYS u64 i_pthread_mutex_init(u64 m, u64 a) { return I32(pthread_mutex_init(P(pthread_mutex_t, m), P(pthread_mutexattr_t, a))); }
ALWAYS u64 i_pthread_mutexattr_init(u64 a) { return I32(pthread_mutexattr_init(P(pthread_mutexattr_t, a))); }
ALWAYS u64 i_pthread_mutexattr_destroy(u64 a) { return I32(pthread_mutexattr_destroy(P(pthread_mutexattr_t, a))); }
ALWAYS u64 i_pthread_mutexattr_settype(u64 a, u64 t) { return I32(pthread_mutexattr_settype(P(pthread_mutexattr_t, a), (int)t)); }
ALWAYS u64 i_pthread_cond_wait(u64 v, u64 m) { return I32(pthread_cond_wait(P(pthread_cond_t, v), P(pthread_mutex_t, m))); }
ALWAYS u64 i_pthread_cond_timedwait(u64 v, u64 m, u64 t) { return I32(pthread_cond_timedwait(P(pthread_cond_t, v), P(pthread_mutex_t, m), P(timespec, t))); }

// ---- pictures of the Java side ----
u64 i_AndroidBitmap_getInfo(u64 env, u64 bitmap, u64 info), i_AndroidBitmap_lockPixels(u64 env, u64 bitmap, u64 out), i_AndroidBitmap_unlockPixels(u64 env, u64 bitmap);

// ---- Vulkan: same layouts on both machines, so the calls go straight through ----
template <class T> ALWAYS T as(u64 v) { return (T)v; }
template <class R, class... A> ALWAYS u64 pass(R (*f)(A...), std::conditional_t<true, u64, A>... a) {
    if constexpr (std::is_void_v<R>) { f(as<A>(a)...); return 0; } else return I32(f(as<A>(a)...));
}
VkResult my_vkEnumeratePhysicalDevices(VkInstance, uint32_t *, VkPhysicalDevice *);
void my_vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties *);
VkResult my_vkAllocateMemory(VkDevice, const VkMemoryAllocateInfo *, const VkAllocationCallbacks *, VkDeviceMemory *);
VkResult my_vkQueueSubmit(VkQueue, uint32_t, const VkSubmitInfo *, VkFence);
VkResult my_vkWaitForFences(VkDevice, uint32_t, const VkFence *, VkBool32, uint64_t);
VkResult my_vkCreateShaderModule(VkDevice, const VkShaderModuleCreateInfo *, const VkAllocationCallbacks *, VkShaderModule *);
VkResult my_vkCreateComputePipelines(VkDevice, VkPipelineCache, uint32_t, const VkComputePipelineCreateInfo *, const VkAllocationCallbacks *, VkPipeline *);
VkResult my_vkCreateInstance(const VkInstanceCreateInfo *, const VkAllocationCallbacks *, VkInstance *);
VkResult my_vkCreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo *, const VkAllocationCallbacks *, VkDevice *);
VkResult my_vkCreateBuffer(VkDevice, const VkBufferCreateInfo *, const VkAllocationCallbacks *, VkBuffer *);
void my_vkGetBufferMemoryRequirements(VkDevice, VkBuffer, VkMemoryRequirements *);
#define VK(n) template <class... A> ALWAYS u64 i_##n(A... a) { return pass(n, a...); }
#define VKMY(n) template <class... A> ALWAYS u64 i_##n(A... a) { return pass(my_##n, a...); }
VK(vkDeviceWaitIdle) VK(vkEndCommandBuffer) VK(vkBeginCommandBuffer) VK(vkAllocateCommandBuffers) VK(vkAllocateDescriptorSets) VKMY(vkCreateInstance)
VKMY(vkEnumeratePhysicalDevices) VK(vkResetCommandPool) VK(vkResetFences) VKMY(vkAllocateMemory) VK(vkBindBufferMemory) VKMY(vkCreateBuffer) VK(vkCreateCommandPool)
VK(vkCreateDescriptorPool) VK(vkCreateDescriptorSetLayout) VKMY(vkCreateDevice) VK(vkCreateFence) VK(vkCreatePipelineLayout) VK(vkCreateQueryPool)
VKMY(vkCreateShaderModule) VKMY(vkQueueSubmit) VKMY(vkWaitForFences) VKMY(vkCreateComputePipelines) VK(vkMapMemory) VK(vkGetQueryPoolResults) VK(vkDestroyDevice)
VK(vkDestroyInstance) VKMY(vkGetPhysicalDeviceMemoryProperties) VK(vkGetPhysicalDeviceProperties) VK(vkUnmapMemory) VK(vkCmdBindPipeline) VK(vkDestroyBuffer)
VK(vkDestroyCommandPool) VK(vkDestroyDescriptorPool) VK(vkDestroyDescriptorSetLayout) VK(vkDestroyFence) VK(vkDestroyPipeline) VK(vkDestroyPipelineLayout)
VK(vkDestroyQueryPool) VK(vkDestroyShaderModule) VK(vkFreeMemory) VKMY(vkGetBufferMemoryRequirements) VK(vkGetPhysicalDeviceQueueFamilyProperties) VK(vkCmdDispatch)
VK(vkCmdResetQueryPool) VK(vkCmdWriteTimestamp) VK(vkGetDeviceQueue) VK(vkCmdFillBuffer) VK(vkUpdateDescriptorSets) VK(vkCmdPushConstants) VK(vkCmdBindDescriptorSets)

#include "import_wrappers.h"
