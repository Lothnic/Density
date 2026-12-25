"""Outside functions of libfilm.so and how their arguments travel.

"ret:args" with x = integer or pointer register, s = float, d = double, - = nothing.
A direct entry NAME is called as i_NAME(...) with those registers; '*' goes through w_NAME(Ctx *) and may read
every argument register (variable argument lists, callbacks into translated code, arguments on the stack).
"""

SIG = {}


def many(sig, names):
    for n in names.split(): SIG[n] = sig


# libc
many('x:', '__errno getpid pthread_self')
many('-:', '__stack_chk_fail abort closelog')
many('x:x', '''malloc strlen atoi fclose feof fflush fgetc getc_unlocked ftello getauxval sysconf localtime mktime wcslen
    pthread_cond_broadcast pthread_cond_destroy pthread_cond_signal pthread_detach pthread_getspecific pthread_key_delete
    pthread_mutex_destroy pthread_mutex_lock pthread_mutex_trylock pthread_mutex_unlock pthread_mutexattr_destroy pthread_mutexattr_init
    pthread_rwlock_rdlock pthread_rwlock_unlock pthread_rwlock_wrlock''')
many('-:x', 'free __cxa_finalize android_set_abort_message')
many('x:xx', '''access calloc clock_gettime fopen fputc fstat stat munmap nanosleep realloc strcasecmp strcat strchr strcmp strcpy strstr
    __system_property_get pthread_cond_wait pthread_join pthread_key_create pthread_mutex_init pthread_mutexattr_settype pthread_setspecific''')
many('x:xxx', '''__strcat_chk __strchr_chk __strcpy_chk __strrchr_chk fgets fseek fseeko memchr memcmp memcpy memmove memset strerror_r
    strncasecmp strncmp strncpy strtok_r strtol strtoll strtoul strtoull wcstol wcstoll wcstoul wcstoull wmemchr wmemcmp
    posix_memalign pthread_cond_timedwait __cxa_atexit''')
many('-:xxx', 'openlog')
many('x:xxxx', '__memcpy_chk __memset_chk __strncat_chk __strncpy_chk fread fwrite __register_atfork pthread_create uncompress')
many('-:xxxx', '__assert2')
many('x:xxxxx', '__strncpy_chk2')
many('x:xxxxxx', 'mmap')
many('d:x', 'atof')
many('d:xx', 'strtod wcstod')
many('s:xx', 'strtof wcstof')
many('*', '''fprintf fscanf snprintf sscanf swprintf syslog __android_log_print vasprintf vfprintf vsnprintf __vsnprintf_chk __vsprintf_chk
    syscall qsort pthread_once dl_iterate_phdr strtold wcstold''')
# libm
many('s:s', 'cosf exp2f expf log10f log2f logf sinf')
many('s:ss', 'hypotf powf')
many('s:sx', 'ldexpf')
many('-:sxx', 'sincosf')
many('d:d', 'cos exp log')
many('d:dd', 'pow')
# pictures of the Java side
many('x:xxx', 'AndroidBitmap_getInfo AndroidBitmap_lockPixels')
many('x:xx', 'AndroidBitmap_unlockPixels')
# EGL and OpenGL ES are reported as missing, so only the entry point ever runs
many('*', '''eglChooseConfig eglCreateContext eglCreatePbufferSurface eglDestroyContext eglDestroySurface eglGetCurrentContext eglGetCurrentDisplay
    eglGetCurrentSurface eglGetDisplay eglGetProcAddress eglInitialize eglMakeCurrent glAttachShader glBeginQuery glBindBuffer glBindBufferBase
    glBufferData glBufferSubData glCompileShader glCreateProgram glCreateShader glDeleteBuffers glDeleteProgram glDeleteQueries glDeleteShader
    glDispatchCompute glEndQuery glGenBuffers glGenQueries glGetError glGetIntegerv glGetProgramInfoLog glGetProgramiv glGetQueryObjectuiv
    glGetQueryiv glGetShaderInfoLog glGetShaderiv glGetString glGetStringi glGetUniformLocation glLinkProgram glMapBufferRange glMemoryBarrier
    glShaderSource glUniform1ui glUnmapBuffer glUseProgram''')
# Vulkan
many('x:x', 'vkDeviceWaitIdle vkEndCommandBuffer')
many('x:xx', 'vkBeginCommandBuffer')
many('x:xxx', 'vkAllocateCommandBuffers vkAllocateDescriptorSets vkCreateInstance vkEnumeratePhysicalDevices vkResetCommandPool vkResetFences')
many('x:xxxx', '''vkAllocateMemory vkBindBufferMemory vkCreateBuffer vkCreateCommandPool vkCreateDescriptorPool vkCreateDescriptorSetLayout
    vkCreateDevice vkCreateFence vkCreatePipelineLayout vkCreateQueryPool vkCreateShaderModule vkQueueSubmit''')
many('x:xxxxx', 'vkWaitForFences')
many('x:xxxxxx', 'vkCreateComputePipelines vkMapMemory')
many('x:xxxxxxxx', 'vkGetQueryPoolResults')
many('-:xx', 'vkDestroyDevice vkDestroyInstance vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceProperties vkUnmapMemory')
many('-:xxx', '''vkCmdBindPipeline vkDestroyBuffer vkDestroyCommandPool vkDestroyDescriptorPool vkDestroyDescriptorSetLayout vkDestroyFence
    vkDestroyPipeline vkDestroyPipelineLayout vkDestroyQueryPool vkDestroyShaderModule vkFreeMemory vkGetBufferMemoryRequirements
    vkGetPhysicalDeviceQueueFamilyProperties''')
many('-:xxxx', 'vkCmdDispatch vkCmdResetQueryPool vkCmdWriteTimestamp vkGetDeviceQueue')
many('-:xxxxx', 'vkCmdFillBuffer vkUpdateDescriptorSets')
many('-:xxxxxx', 'vkCmdPushConstants')
many('-:xxxxxxxx', 'vkCmdBindDescriptorSets')
many('*', 'vkCmdPipelineBarrier')

DATA = ('__sF', '_ctype_', 'stderr')        # imported variables


def order(elf):
    """Every import with its number; the number gives its stand-in address in the loaded picture."""
    return {s[0]: k for k, s in enumerate(x for x in elf.sym if x[1] == 0 and x[0])}
