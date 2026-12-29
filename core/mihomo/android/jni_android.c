//go:build android

#include <jni.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "callback.h"
#include "_cgo_export.h"

static JavaVM* vm;
static pthread_key_t env_key;
static pthread_mutex_t cache_mu = PTHREAD_MUTEX_INITIALIZER;
// Stop clears both Go callbacks. Keep it out of the registration/start sequence.
static pthread_mutex_t start_stop_mu = PTHREAD_MUTEX_INITIALIZER;
static jclass bridge;
static jmethodID protect_socket;
static jmethodID resolve_package;

static void detach_thread(void* value) {
    if (value != NULL) (*vm)->DetachCurrentThread(vm);
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* java_vm, void* reserved) {
    (void)reserved;
    if (pthread_key_create(&env_key, detach_thread) != 0) return JNI_ERR;
    vm = java_vm;
    return JNI_VERSION_1_6;
}

// Only threads attached here belong to us. The VM manages Java callers.
static JNIEnv* jni_get_env(void) {
    JNIEnv* env = pthread_getspecific(env_key);
    if (env != NULL) return env;
    jint status = (*vm)->GetEnv(vm, (void**)&env, JNI_VERSION_1_6);
    if (status == JNI_OK) return env;
    if (status != JNI_EDETACHED || (*vm)->AttachCurrentThread(vm, &env, NULL) != JNI_OK) {
        return NULL;
    }
    if (pthread_setspecific(env_key, env) != 0) {
        (*vm)->DetachCurrentThread(vm);
        return NULL;
    }
    return env;
}

// Resolve on a Java caller's class loader before publishing the hooks to Go.
static int jni_cache_callbacks(JNIEnv* env) {
    pthread_mutex_lock(&cache_mu);
    if (bridge == NULL) {
        jclass cls = (*env)->FindClass(env, "dev/cclash/android/vpn/MihomoBridge");
        if (cls != NULL) {
            protect_socket = (*env)->GetStaticMethodID(env, cls, "onProtectSocket", "(I)Z");
            if (protect_socket != NULL) {
                resolve_package = (*env)->GetStaticMethodID(env, cls, "onResolvePackageName",
                    "(ILjava/lang/String;ILjava/lang/String;II)Ljava/lang/String;");
                if (resolve_package != NULL) bridge = (*env)->NewGlobalRef(env, cls);
            }
            (*env)->DeleteLocalRef(env, cls);
        }
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    }
    int ready = bridge != NULL;
    pthread_mutex_unlock(&cache_mu);
    return ready;
}

static int jni_protect_callback(int fd) {
    JNIEnv* env = jni_get_env();
    if (env == NULL) return 0;
    jboolean ok = (*env)->CallStaticBooleanMethod(env, bridge, protect_socket, (jint)fd);
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        return 0;
    }
    return ok == JNI_TRUE;
}

static char* jni_pkg_resolver_callback(int protocol, const char* src_ip, int src_port,
                                       const char* dst_ip, int dst_port, int uid) {
    JNIEnv* env = jni_get_env();
    if (env == NULL) return NULL;
    char* result = NULL;
    jstring src = (*env)->NewStringUTF(env, src_ip);
    jstring dst = src ? (*env)->NewStringUTF(env, dst_ip) : NULL;
    if (dst != NULL) {
        jstring pkg = (jstring)(*env)->CallStaticObjectMethod(env, bridge, resolve_package,
            (jint)protocol, src, (jint)src_port, dst, (jint)dst_port, (jint)uid);
        if (!(*env)->ExceptionCheck(env) && pkg != NULL) {
            const char* name = (*env)->GetStringUTFChars(env, pkg, NULL);
            if (name != NULL) {
                result = strdup(name);
                (*env)->ReleaseStringUTFChars(env, pkg, name);
            }
            (*env)->DeleteLocalRef(env, pkg);
        }
        (*env)->DeleteLocalRef(env, dst);
    }
    if (src != NULL) (*env)->DeleteLocalRef(env, src);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    return result;
}

// YAML can contain supplementary characters. Request UTF-8, not JNI modified UTF-8.
static char* jni_utf8(JNIEnv* env, jstring str) {
    if (str == NULL) return strdup("");
    jclass cls = (*env)->GetObjectClass(env, str);
    if (cls == NULL) return NULL;
    jmethodID get_bytes = (*env)->GetMethodID(env, cls, "getBytes", "(Ljava/lang/String;)[B");
    if (get_bytes == NULL) return NULL;
    jstring encoding = (*env)->NewStringUTF(env, "UTF-8");
    if (encoding == NULL) return NULL;
    jbyteArray bytes = (jbyteArray)(*env)->CallObjectMethod(env, str, get_bytes, encoding);
    if ((*env)->ExceptionCheck(env) || bytes == NULL) return NULL;
    jsize len = (*env)->GetArrayLength(env, bytes);
    char* text = malloc((size_t)len + 1);
    if (text != NULL) {
        (*env)->GetByteArrayRegion(env, bytes, 0, len, (jbyte*)text);
        if ((*env)->ExceptionCheck(env) || memchr(text, 0, len) != NULL) {
            free(text);
            text = NULL;
        } else {
            text[len] = 0;
        }
    }
    (*env)->DeleteLocalRef(env, bytes);
    (*env)->DeleteLocalRef(env, encoding);
    (*env)->DeleteLocalRef(env, cls);
    return text;
}

static jstring jni_result(JNIEnv* env, char* text) {
    jstring result = (*env)->NewStringUTF(env, text ? text : "");
    MihomoFreeString(text);
    return result;
}

static jstring jni_failure(JNIEnv* env, jint fd, const char* message) {
    if (fd > 0) close(fd);
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    return (*env)->NewStringUTF(env, message);
}

JNIEXPORT jstring JNICALL Java_dev_cclash_android_vpn_MihomoBridge_nativeVersion(
    JNIEnv* env, jclass cls) {
    (void)cls;
    return jni_result(env, MihomoVersion());
}

JNIEXPORT jstring JNICALL Java_dev_cclash_android_vpn_MihomoBridge_nativeStart(
    JNIEnv* env, jclass cls, jstring homeDir, jstring configYaml, jint tunFd,
    jstring controllerAddr, jstring secret) {
    (void)cls;
    if (!jni_cache_callbacks(env)) return jni_failure(env, tunFd, "Missing VPN callbacks");
    char* home = jni_utf8(env, homeDir);
    char* yaml = home ? jni_utf8(env, configYaml) : NULL;
    char* addr = yaml ? jni_utf8(env, controllerAddr) : NULL;
    char* key = addr ? jni_utf8(env, secret) : NULL;
    jstring result;
    if (key != NULL) {
        pthread_mutex_lock(&start_stop_mu);
        MihomoSetProtectCallback(jni_protect_callback);
        MihomoSetPackageResolverCallback(jni_pkg_resolver_callback);
        char* error = MihomoStart(home, yaml, addr, key, tunFd);
        pthread_mutex_unlock(&start_stop_mu);
        result = jni_result(env, error);
    } else {
        result = jni_failure(env, tunFd, "Invalid start arguments");
    }
    free(home);
    free(yaml);
    free(addr);
    free(key);
    return result;
}

JNIEXPORT jstring JNICALL Java_dev_cclash_android_vpn_MihomoBridge_nativeReload(
    JNIEnv* env, jclass cls, jstring configYaml, jint tunFd, jstring controllerAddr, jstring secret) {
    (void)cls;
    if (!jni_cache_callbacks(env)) return jni_failure(env, tunFd, "Missing VPN callbacks");
    char* yaml = jni_utf8(env, configYaml);
    char* addr = yaml ? jni_utf8(env, controllerAddr) : NULL;
    char* key = addr ? jni_utf8(env, secret) : NULL;
    jstring result = key ? jni_result(env, MihomoReload(yaml, addr, key, tunFd))
                         : jni_failure(env, tunFd, "Invalid reload arguments");
    free(yaml);
    free(addr);
    free(key);
    return result;
}

JNIEXPORT jstring JNICALL Java_dev_cclash_android_vpn_MihomoBridge_nativeStop(
    JNIEnv* env, jclass cls) {
    (void)cls;
    pthread_mutex_lock(&start_stop_mu);
    MihomoStop();
    pthread_mutex_unlock(&start_stop_mu);
    return (*env)->NewStringUTF(env, "");
}

JNIEXPORT jstring JNICALL Java_dev_cclash_android_vpn_MihomoBridge_nativeTestConfig(
    JNIEnv* env, jclass cls, jstring homeDir, jstring configYaml) {
    (void)cls;
    char* home = jni_utf8(env, homeDir);
    char* yaml = home ? jni_utf8(env, configYaml) : NULL;
    jstring result = yaml ? jni_result(env, MihomoTestConfig(home, yaml))
                          : jni_failure(env, -1, "Invalid test arguments");
    free(home);
    free(yaml);
    return result;
}

JNIEXPORT void JNICALL Java_dev_cclash_android_vpn_MihomoBridge_nativeNotifyNetworkChanged(
    JNIEnv* env, jclass cls) {
    (void)env;
    (void)cls;
    MihomoNotifyNetworkChanged();
}

JNIEXPORT jboolean JNICALL Java_dev_cclash_android_vpn_MihomoBridge_nativeIsRunning(
    JNIEnv* env, jclass cls) {
    (void)env;
    (void)cls;
    return MihomoIsRunning() ? JNI_TRUE : JNI_FALSE;
}
