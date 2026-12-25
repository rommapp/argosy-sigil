// SPDX-License-Identifier: MPL-2.0
#define _FILE_OFFSET_BITS 64
#include "sigil.h"
#include "save_name.h"
#include "utf16.h"
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* `s` as standard UTF-8 in memory the caller frees with jni_free, or NULL for
 * a null string or when memory runs out. */
static char *jni_utf8(JNIEnv *env, jstring s) {
    if (!s) return NULL;
    jsize len = (*env)->GetStringLength(env, s);
    const jchar *units = (*env)->GetStringChars(env, s, NULL);
    if (!units) return NULL;
    char *out = (char *)malloc(sigil_utf8_capacity((size_t)len));
    if (out) sigil_utf16_to_utf8((const uint16_t *)units, (size_t)len, out);
    (*env)->ReleaseStringChars(env, s, units);
    return out;
}

static void jni_free(const char *utf8) {
    free((void *)utf8);
}

/* A Java string for standard UTF-8 `utf8`; bytes that aren't UTF-8 become
 * U+FFFD. NULL with an exception pending when memory runs out. */
static jstring jni_string(JNIEnv *env, const char *utf8) {
    uint16_t *units = (uint16_t *)malloc((sigil_utf16_capacity(utf8) + 1) * sizeof(uint16_t));
    if (!units) return NULL;
    size_t n = sigil_utf8_to_utf16(utf8, units);
    jstring s = (*env)->NewString(env, (const jchar *)units, (jsize)n);
    free(units);
    return s;
}

static jclass g_result_class = NULL;
static jmethodID g_result_ctor = NULL;
static jclass g_exception_class = NULL;
static jmethodID g_exception_ctor = NULL;

/* A class R8 renamed or dropped leaves ClassNotFoundException pending, and the
 * next JNI call on top of it aborts the process; clear it and report NULL. */
static jclass find_class(JNIEnv *env, const char *name) {
    jclass cls = (*env)->FindClass(env, name);
    if (!cls) (*env)->ExceptionClear(env);
    return cls;
}

static jmethodID find_method(JNIEnv *env, jclass cls, const char *name, const char *sig) {
    jmethodID id = (*env)->GetMethodID(env, cls, name, sig);
    if (!id) (*env)->ExceptionClear(env);
    return id;
}

static jclass global_class(JNIEnv *env, const char *name) {
    jclass cls = find_class(env, name);
    if (!cls) return NULL;
    jclass global = (jclass)(*env)->NewGlobalRef(env, cls);
    (*env)->DeleteLocalRef(env, cls);
    return global;
}

static void load_result_class(JNIEnv *env) {
    if (g_result_class) return;
    g_result_class = global_class(env, "com/nendo/sigil/SigilResult");
    if (!g_result_class) return;
    /* SigilResult(titleId, rawSerial, saveId, platformSlug, source, usage, experimental, features, switchContentType,
     *             titleVersion, n64Header, n64Md5, n64Md5N64, n64Goodname, n64Sha256, n64Gopher64Name,
     *             xboxSignatureKey, headerTitle, genesisRamType, genesisRamStart, genesisRamEnd, discNumber,
     *             discCount) */
    g_result_ctor = find_method(env, g_result_class, "<init>",
        "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;IIZIIJLjava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;JJJII)V");
}

static jclass g_list_class = NULL;
static jmethodID g_list_ctor = NULL;
static jmethodID g_list_add = NULL;
static jclass g_profile_class = NULL;
static jmethodID g_profile_ctor = NULL;

static void load_exception_class(JNIEnv *env) {
    if (g_exception_class) return;
    g_exception_class = global_class(env, "com/nendo/sigil/SigilException");
    if (!g_exception_class) return;
    /* SigilException(code, message, problem, blocksShort, state, profiles) */
    g_exception_ctor = find_method(env, g_exception_class, "<init>",
        "(ILjava/lang/String;Ljava/lang/String;I[BLjava/util/List;)V");
}

static bool profile_classes_ready(void) {
    return g_list_class && g_list_ctor && g_list_add && g_profile_class && g_profile_ctor;
}

static void load_profile_classes(JNIEnv *env) {
    if (profile_classes_ready()) return;
    if (!g_list_class) g_list_class = global_class(env, "java/util/ArrayList");
    if (!g_profile_class) g_profile_class = global_class(env, "com/nendo/sigil/SigilProfile");
    if (!g_list_class || !g_profile_class) return;
    g_list_ctor = find_method(env, g_list_class, "<init>", "()V");
    g_list_add = find_method(env, g_list_class, "add", "(Ljava/lang/Object;)Z");
    /* SigilProfile(id, name) */
    g_profile_ctor = find_method(env, g_profile_class, "<init>", "(Ljava/lang/String;Ljava/lang/String;)V");
}

/* An ArrayList of SigilProfile, or NULL with an exception pending or the classes missing. */
static jobject profile_list(JNIEnv *env, const sigil_save_profile *profiles, size_t count) {
    load_profile_classes(env);
    if (!profile_classes_ready()) return NULL;
    jobject list = (*env)->NewObject(env, g_list_class, g_list_ctor);
    for (size_t i = 0; list && i < count; i++) {
        jstring jid = jni_string(env,profiles[i].id);
        jstring jname = jni_string(env,profiles[i].name);
        jobject p = (*env)->NewObject(env, g_profile_class, g_profile_ctor, jid, jname);
        if (p) (*env)->CallBooleanMethod(env, list, g_list_add, p);
        (*env)->DeleteLocalRef(env, jid);
        (*env)->DeleteLocalRef(env, jname);
        if (!p || (*env)->ExceptionCheck(env)) return NULL;
        (*env)->DeleteLocalRef(env, p);
    }
    return list;
}

/* Throws SigilException for `code`, naming what is at fault when `problem`
 * is given, for a save that didn't fit the blocks it lacked, the profiles
 * the emulator lists, and the state a failed restore hands back, or NULL. */
static void throw_sigil_problem(JNIEnv *env, int code, const char *problem, uint32_t blocks_short,
                                const sigil_save_profile *profiles, size_t profile_count, jbyteArray jstate) {
    if ((*env)->ExceptionCheck(env)) return;
    load_exception_class(env);
    jobject jprofiles = g_exception_class && g_exception_ctor ? profile_list(env, profiles, profile_count) : NULL;
    if (jprofiles) {
        char escaped[3 * SIGIL_SAVE_PATH_MAX + 1] = "";
        sigil_save_lines_escape(problem ? problem : "", escaped, sizeof(escaped));
        jstring jmessage = jni_string(env,sigil_strerror(code));
        jstring jproblem = jni_string(env,escaped);
        jobject ex = (*env)->NewObject(env, g_exception_class, g_exception_ctor, (jint)code, jmessage, jproblem,
                                       (jint)blocks_short, jstate, jprofiles);
        (*env)->DeleteLocalRef(env, jmessage);
        (*env)->DeleteLocalRef(env, jproblem);
        (*env)->DeleteLocalRef(env, jprofiles);
        if (ex) {
            (*env)->Throw(env, (jthrowable)ex);
            return;
        }
    }
    (*env)->ExceptionClear(env);
    jclass fallback = find_class(env, "java/lang/IllegalStateException");
    if (fallback) (*env)->ThrowNew(env, fallback, sigil_strerror(code));
}

static void throw_sigil(JNIEnv *env, int code) { throw_sigil_problem(env, code, NULL, 0, NULL, 0, NULL); }

static bool jni_pending(JNIEnv *env) { return (*env)->ExceptionCheck(env); }

/* Replaces a pending OutOfMemoryError with SigilException(SIGIL_ERR_OOM). Any other pending
 * exception is left as it was. */
static void oom_as_sigil(JNIEnv *env) {
    jthrowable pending = (*env)->ExceptionOccurred(env);
    if (!pending) return;
    (*env)->ExceptionClear(env);
    jclass oom = find_class(env, "java/lang/OutOfMemoryError");
    bool is_oom = oom && (*env)->IsInstanceOf(env, pending, oom);
    if (oom) (*env)->DeleteLocalRef(env, oom);
    if (is_oom) throw_sigil(env, SIGIL_ERR_OOM);
    else (*env)->Throw(env, pending);
    (*env)->DeleteLocalRef(env, pending);
}

static void throw_binding_broken(JNIEnv *env, const char *what) {
    if ((*env)->ExceptionCheck(env)) return;
    char message[160];
    snprintf(message, sizeof(message), "sigil binding: %s is missing from the apk; check the keep rules", what);
    jclass cls = find_class(env, "java/lang/IllegalStateException");
    if (cls) (*env)->ThrowNew(env, cls, message);
}

static jclass g_member_class = NULL;
static jmethodID g_member_ctor = NULL;
static jclass g_unit_class = NULL;
static jmethodID g_unit_ctor = NULL;
static jclass g_array_list_class = NULL;
static jmethodID g_array_list_ctor = NULL;
static jmethodID g_array_list_add = NULL;
static jclass g_card_entry_class = NULL;
static jmethodID g_card_entry_ctor = NULL;
static jclass g_card_listing_class = NULL;
static jmethodID g_card_listing_ctor = NULL;
static jclass g_sync_result_class = NULL;
static jmethodID g_sync_result_ctor = NULL;
static jclass g_other_id_class = NULL;
static jmethodID g_other_id_ctor = NULL;
static jclass g_alternate_class = NULL;
static jmethodID g_alternate_ctor = NULL;

/* SigilSaveAlternate and the ArrayList that carries it, for units and sync results alike. */
static bool alternate_class_ready(void) {
    return g_alternate_class && g_alternate_ctor && g_array_list_class && g_array_list_ctor && g_array_list_add;
}

static void load_alternate_class(JNIEnv *env) {
    if (alternate_class_ready()) return;
    if (!g_alternate_class) g_alternate_class = global_class(env, "com/nendo/sigil/SigilSaveAlternate");
    if (!g_array_list_class) g_array_list_class = global_class(env, "java/util/ArrayList");
    if (!g_alternate_class || !g_array_list_class) return;
    /* SigilSaveAlternate(path, shared, optionKeys, optionValues) */
    g_alternate_ctor = find_method(env, g_alternate_class, "<init>",
        "(Ljava/lang/String;ZLjava/util/List;Ljava/util/List;)V");
    if (!g_array_list_ctor) g_array_list_ctor = find_method(env, g_array_list_class, "<init>", "()V");
    if (!g_array_list_add) g_array_list_add = find_method(env, g_array_list_class, "add", "(Ljava/lang/Object;)Z");
}

static bool unit_classes_ready(void) {
    return g_member_class && g_member_ctor && g_unit_class && g_unit_ctor && alternate_class_ready();
}

static void load_unit_classes(JNIEnv *env) {
    if (unit_classes_ready()) return;
    load_alternate_class(env);
    if (!g_member_class) g_member_class = global_class(env, "com/nendo/sigil/SigilSaveMember");
    if (!g_unit_class) g_unit_class = global_class(env, "com/nendo/sigil/SigilSaveUnit");
    if (!g_member_class || !g_unit_class) return;
    /* SigilSaveMember(path, entry, roleCode, present, areaCode) */
    g_member_ctor = find_method(env, g_member_class, "<init>",
        "(Ljava/lang/String;Ljava/lang/String;IZI)V");
    /* SigilSaveUnit(key, shapeCode, members, expected, unkeyed, artifact, contentHash, identityHash, alternates) */
    g_unit_ctor = find_method(env, g_unit_class, "<init>",
        "(Ljava/lang/String;ILjava/util/List;Ljava/util/List;Ljava/util/List;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/util/List;)V");
}

static void unload_stream_classes(JNIEnv *env);

JNIEXPORT void JNICALL JNI_OnUnload(JavaVM *vm, void *reserved) {
    (void)reserved;
    JNIEnv *env = NULL;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK || !env) return;
    if (g_result_class) {
        (*env)->DeleteGlobalRef(env, g_result_class);
        g_result_class = NULL;
        g_result_ctor = NULL;
    }
    if (g_exception_class) {
        (*env)->DeleteGlobalRef(env, g_exception_class);
        g_exception_class = NULL;
        g_exception_ctor = NULL;
    }
    if (g_list_class) (*env)->DeleteGlobalRef(env, g_list_class);
    if (g_profile_class) (*env)->DeleteGlobalRef(env, g_profile_class);
    g_list_class = NULL;
    g_profile_class = NULL;
    g_list_ctor = NULL;
    g_list_add = NULL;
    g_profile_ctor = NULL;
    if (g_member_class) (*env)->DeleteGlobalRef(env, g_member_class);
    if (g_unit_class) (*env)->DeleteGlobalRef(env, g_unit_class);
    if (g_array_list_class) (*env)->DeleteGlobalRef(env, g_array_list_class);
    g_member_class = NULL;
    g_unit_class = NULL;
    g_array_list_class = NULL;
    g_member_ctor = NULL;
    g_unit_ctor = NULL;
    g_array_list_ctor = NULL;
    g_array_list_add = NULL;
    if (g_card_entry_class) (*env)->DeleteGlobalRef(env, g_card_entry_class);
    if (g_card_listing_class) (*env)->DeleteGlobalRef(env, g_card_listing_class);
    g_card_entry_class = NULL;
    g_card_listing_class = NULL;
    g_card_entry_ctor = NULL;
    g_card_listing_ctor = NULL;
    if (g_sync_result_class) (*env)->DeleteGlobalRef(env, g_sync_result_class);
    g_sync_result_class = NULL;
    g_sync_result_ctor = NULL;
    if (g_other_id_class) (*env)->DeleteGlobalRef(env, g_other_id_class);
    g_other_id_class = NULL;
    g_other_id_ctor = NULL;
    if (g_alternate_class) (*env)->DeleteGlobalRef(env, g_alternate_class);
    g_alternate_class = NULL;
    g_alternate_ctor = NULL;
    unload_stream_classes(env);
}

JNIEXPORT jstring JNICALL
Java_com_nendo_sigil_Sigil_nativeVersion(JNIEnv *env, jclass clazz) {
    (void)clazz;
    return jni_string(env,sigil_version());
}

JNIEXPORT jstring JNICALL
Java_com_nendo_sigil_Sigil_nativePlatformSlug(JNIEnv *env, jclass clazz, jstring jslug) {
    (void)clazz;
    const char *slug = jslug ? jni_utf8(env, jslug) : NULL;
    const char *canonical = sigil_platform_to_slug(sigil_platform_from_slug(slug));
    if (slug) jni_free(slug);
    return jni_string(env,canonical);
}

JNIEXPORT jstring JNICALL
Java_com_nendo_sigil_Sigil_nativeContentStem(JNIEnv *env, jclass clazz, jstring jcontent) {
    (void)clazz;
    char stem[SIGIL_SAVE_ENTRY_MAX];
    const char *content = jcontent ? jni_utf8(env, jcontent) : NULL;
    sigil_content_stem(content, stem, sizeof(stem));
    if (content) jni_free(content);
    return jni_string(env,stem);
}

JNIEXPORT jstring JNICALL
Java_com_nendo_sigil_Sigil_nativeUnitIdentity(JNIEnv *env, jclass clazz, jstring jplatform, jint features,
                                              jbyteArray junit) {
    (void)clazz;
    if (!jplatform || !junit) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return NULL; }
    jsize len = (*env)->GetArrayLength(env, junit);
    uint8_t *unit = (uint8_t *)malloc(len ? (size_t)len : 1);
    if (!unit) { throw_sigil(env, SIGIL_ERR_OOM); return NULL; }
    (*env)->GetByteArrayRegion(env, junit, 0, len, (jbyte *)unit);
    const char *platform = jni_utf8(env, jplatform);
    char out[33];
    int rc = sigil_unit_identity(platform, (uint32_t)features, unit, (size_t)len, out);
    jni_free(platform);
    free(unit);
    if (rc != SIGIL_OK) { throw_sigil(env, rc); return NULL; }
    return jni_string(env, out);
}

JNIEXPORT jbyteArray JNICALL
Java_com_nendo_sigil_Sigil_nativeLoadHeaderKey(JNIEnv *env, jclass clazz, jstring jpath) {
    (void)clazz;
    if (!jpath) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return NULL; }
    uint8_t key[32];
    const char *path = jni_utf8(env, jpath);
    int rc = sigil_load_header_key_from_prod_keys(path, key);
    jni_free(path);
    if (rc != SIGIL_OK) { throw_sigil(env, rc); return NULL; }
    jbyteArray out = (*env)->NewByteArray(env, 32);
    if (out) (*env)->SetByteArrayRegion(env, out, 0, 32, (const jbyte *)key);
    return out;
}

static jobject new_result(JNIEnv *env, const sigil_result *r) {
    load_result_class(env);
    if (!g_result_class || !g_result_ctor) { throw_binding_broken(env, "SigilResult"); return NULL; }

    jstring jtitle   = jni_string(env,r->title_id);
    jstring jraw     = jni_string(env,r->raw_serial);
    jstring jsave_id = jni_string(env,r->save_id);
    jstring jslug    = jni_string(env,sigil_platform_to_slug(r->platform));
    jstring jheader  = jni_string(env,r->n64_header);
    jstring jmd5     = jni_string(env,r->n64_md5);
    jstring jmd5_n64 = jni_string(env,r->n64_md5_n64);
    jstring jgoodname = jni_string(env,"");
    jstring jsha256  = jni_string(env,r->n64_sha256);
    jstring jgopher64 = jni_string(env,r->n64_gopher64_name);
    jstring jxbox    = jni_string(env,r->xbox_signature_key);
    jstring jtitle_h = jni_string(env,r->header_title);

    return (*env)->NewObject(env, g_result_class, g_result_ctor,
                             jtitle, jraw, jsave_id, jslug,
                             (jint)r->source, (jint)r->usage,
                             r->experimental ? JNI_TRUE : JNI_FALSE,
                             (jint)r->features,
                             (jint)r->switch_content_type,
                             (jlong)r->title_version,
                             jheader, jmd5, jmd5_n64, jgoodname, jsha256, jgopher64, jxbox, jtitle_h,
                             (jlong)r->genesis_ram_type, (jlong)r->genesis_ram_start, (jlong)r->genesis_ram_end,
                             (jint)r->disc_number, (jint)r->disc_count);
}

/* The path, platform and options an extract call passes, held until
 * extract_args_close. `opts.support` points into the struct, so it stays
 * where extract_args_open filled it. */
typedef struct {
    const char    *path;
    const char    *slug;
    const char    *prod_keys;
    jbyteArray     jkeys_text;
    jbyte         *keys_text;
    uint8_t        header_key[32];
    sigil_support  sup;
    sigil_options  opts;
} extract_args;

static void extract_args_close(JNIEnv *env, extract_args *a) {
    if (a->path)      jni_free(a->path);
    if (a->slug)      jni_free(a->slug);
    if (a->prod_keys) jni_free(a->prod_keys);
    if (a->keys_text) (*env)->ReleaseByteArrayElements(env, a->jkeys_text, a->keys_text, JNI_ABORT);
}

/* SIGIL_OK, or the code to throw with nothing left to close. */
static int extract_args_open(JNIEnv *env, extract_args *a, jstring jpath, jstring jplatform_slug,
                             jstring jprod_keys_path, jbyteArray jprod_keys_text, jbyteArray jheader_key,
                             jint flags) {
    memset(a, 0, sizeof(*a));
    if (!jpath) return SIGIL_ERR_INVALID_ARG;
    a->path = jni_utf8(env, jpath);
    if (!a->path) return SIGIL_ERR_OOM;

    a->slug = jplatform_slug ? jni_utf8(env, jplatform_slug) : NULL;
    a->prod_keys = jprod_keys_path ? jni_utf8(env, jprod_keys_path) : NULL;
    a->jkeys_text = jprod_keys_text;
    a->keys_text = jprod_keys_text ? (*env)->GetByteArrayElements(env, jprod_keys_text, NULL) : NULL;
    jsize keys_text_len = jprod_keys_text ? (*env)->GetArrayLength(env, jprod_keys_text) : 0;
    bool has_header_key = jheader_key && (*env)->GetArrayLength(env, jheader_key) == 32;
    if (has_header_key) (*env)->GetByteArrayRegion(env, jheader_key, 0, 32, (jbyte *)a->header_key);

    a->sup = (sigil_support){
        .struct_version = SIGIL_SUPPORT_V1,
        .switch_header_key = has_header_key ? a->header_key : NULL,
        .switch_prod_keys_path = a->prod_keys,
        .switch_prod_keys_text = (const char *)a->keys_text,
        .switch_prod_keys_text_len = (size_t)keys_text_len,
    };
    bool need_support = has_header_key || a->prod_keys || a->keys_text;
    a->opts = (sigil_options){
        .struct_version = SIGIL_OPTIONS_V1,
        .support = need_support ? &a->sup : NULL,
        .flags = (uint32_t)flags,
    };
    return SIGIL_OK;
}

JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeExtract(JNIEnv *env, jclass clazz,
                                          jstring jpath,
                                          jstring jplatform_slug,
                                          jstring jprod_keys_path,
                                          jbyteArray jprod_keys_text,
                                          jbyteArray jheader_key,
                                          jint flags) {
    (void)clazz;
    extract_args a;
    int rc = extract_args_open(env, &a, jpath, jplatform_slug, jprod_keys_path, jprod_keys_text, jheader_key, flags);
    if (rc != SIGIL_OK) { throw_sigil(env, rc); return NULL; }

    sigil_result r;
    memset(&r, 0, sizeof(r));
    r.struct_version = SIGIL_RESULT_V7;
    rc = sigil_extract_from_path(a.path, sigil_platform_from_slug(a.slug), &a.opts, &r);
    extract_args_close(env, &a);

    if (rc != SIGIL_OK) { throw_sigil(env, rc); return NULL; }
    return new_result(env, &r);
}

JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeExtractDiscs(JNIEnv *env, jclass clazz,
                                               jstring jpath,
                                               jstring jplatform_slug,
                                               jstring jprod_keys_path,
                                               jbyteArray jprod_keys_text,
                                               jbyteArray jheader_key,
                                               jint flags) {
    (void)clazz;
    load_profile_classes(env);
    if (!profile_classes_ready()) { throw_binding_broken(env, "ArrayList"); return NULL; }
    extract_args a;
    int rc = extract_args_open(env, &a, jpath, jplatform_slug, jprod_keys_path, jprod_keys_text, jheader_key, flags);
    if (rc != SIGIL_OK) { throw_sigil(env, rc); return NULL; }

    sigil_result *discs = NULL;
    size_t count = 0;
    rc = sigil_extract_discs(a.path, sigil_platform_from_slug(a.slug), &a.opts, &discs, &count);
    extract_args_close(env, &a);
    if (rc != SIGIL_OK) { throw_sigil(env, rc); return NULL; }

    jobject list = (*env)->NewObject(env, g_list_class, g_list_ctor);
    for (size_t i = 0; list && i < count; i++) {
        jobject result = new_result(env, &discs[i]);
        if (result) (*env)->CallBooleanMethod(env, list, g_list_add, result);
        (*env)->DeleteLocalRef(env, result);
        if (!result || (*env)->ExceptionCheck(env)) {
            (*env)->DeleteLocalRef(env, list);
            list = NULL;
        }
    }
    sigil_discs_free(discs);
    return list;
}

JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeResultFromId(JNIEnv *env, jclass clazz,
                                              jstring jplatform_slug, jstring jgame_id) {
    (void)clazz;
    if (!jplatform_slug || !jgame_id) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return NULL; }

    const char *slug = jni_utf8(env, jplatform_slug);
    const char *game_id = jni_utf8(env, jgame_id);
    int rc = SIGIL_ERR_OOM;
    sigil_result r;
    memset(&r, 0, sizeof(r));
    r.struct_version = SIGIL_RESULT_V7;
    if (slug && game_id) rc = sigil_result_from_id(sigil_platform_from_slug(slug), game_id, &r);
    if (slug)    jni_free(slug);
    if (game_id) jni_free(game_id);

    if (rc != SIGIL_OK) { throw_sigil(env, rc); return NULL; }
    return new_result(env, &r);
}

/* ---- save units ------------------------------------------------------------ */

/* The caller's SigilFileAccess and the save root its calls are relative to.
 * Every file sigil opens, writes or removes goes through it. `streams` is set
 * when the access is a SigilStreamFileAccess, which opens and writes files in
 * chunks instead of whole. */
/* With `posix` (PosixFileAccess, a real folder) sigil reaches the files through the C save
 * folder's callbacks in `direct` instead of calling back into the JVM; `folder` is NULL when the
 * folder wouldn't open, and every call then fails. */
typedef struct {
    JNIEnv *env;
    jobject access;
    jstring root;
    bool streams;
    bool renames;
    bool makes_folders;
    bool posix;
    sigil_save_folder *folder;
    sigil_sync_request direct;
} access_ctx;

static jclass g_access_class = NULL;
static jmethodID g_access_read = NULL;
static jmethodID g_access_write = NULL;
static jmethodID g_access_remove = NULL;

static bool load_access_class(JNIEnv *env) {
    if (g_access_read && g_access_write && g_access_remove) return true;
    if (!g_access_class) g_access_class = global_class(env, "com/nendo/sigil/SigilFileAccess");
    if (!g_access_class) return false;
    g_access_read = find_method(env, g_access_class, "read", "(Ljava/lang/String;Ljava/lang/String;)[B");
    g_access_write = find_method(env, g_access_class, "write", "(Ljava/lang/String;Ljava/lang/String;[B)Z");
    g_access_remove = find_method(env, g_access_class, "remove", "(Ljava/lang/String;Ljava/lang/String;)Z");
    return g_access_read && g_access_write && g_access_remove;
}

/* SigilPartFileAccess, looked up only for a restore that asks for part writes, so an access
 * that implements SigilFileAccess alone is never asked for a method it doesn't have. */
static jclass g_part_access_class = NULL;
static jmethodID g_part_access_write_at = NULL;

static bool load_part_access_class(JNIEnv *env) {
    if (g_part_access_write_at) return true;
    if (!g_part_access_class) g_part_access_class = global_class(env, "com/nendo/sigil/SigilPartFileAccess");
    if (!g_part_access_class) return false;
    g_part_access_write_at = find_method(env, g_part_access_class, "writeAt", "(Ljava/lang/String;Ljava/lang/String;J[B)Z");
    return g_part_access_write_at != NULL;
}

/* SigilRenameFileAccess, looked up only to tell whether an access renames, so a restore through it
 * stages its writes and commits them all or none. */
static jclass g_rename_access_class = NULL;
static jmethodID g_rename_access_rename = NULL;

static bool access_renames(JNIEnv *env, jobject access) {
    if (!g_rename_access_class) g_rename_access_class = global_class(env, "com/nendo/sigil/SigilRenameFileAccess");
    if (!g_rename_access_class) return false;
    if (!g_rename_access_rename) {
        g_rename_access_rename = find_method(env, g_rename_access_class, "rename",
            "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)Z");
    }
    return g_rename_access_rename && (*env)->IsInstanceOf(env, access, g_rename_access_class);
}

/* SigilFolderFileAccess, looked up only to tell whether an access makes folders. */
static jclass g_folder_access_class = NULL;
static jmethodID g_folder_access_make = NULL;

static bool access_makes_folders(JNIEnv *env, jobject access) {
    if (!g_folder_access_class) g_folder_access_class = global_class(env, "com/nendo/sigil/SigilFolderFileAccess");
    if (!g_folder_access_class) return false;
    if (!g_folder_access_make) {
        g_folder_access_make = find_method(env, g_folder_access_class, "makeFolder",
            "(Ljava/lang/String;Ljava/lang/String;)Z");
    }
    return g_folder_access_make && (*env)->IsInstanceOf(env, access, g_folder_access_class);
}

/* A failed or throwing call is an I/O error to sigil; the Java exception is
 * cleared so the native call can finish and raise SIGIL_ERR_IO itself. */
static bool access_threw(JNIEnv *env) {
    if (!(*env)->ExceptionCheck(env)) return false;
    (*env)->ExceptionClear(env);
    return true;
}

typedef struct {
    uint8_t *data;
    size_t len;
} bytes_io;

static int bytes_read(void *ctx, uint64_t off, void *buf, size_t len) {
    bytes_io *b = (bytes_io *)ctx;
    if (off >= b->len) return 0;
    size_t n = len < b->len - (size_t)off ? len : b->len - (size_t)off;
    memcpy(buf, b->data + off, n);
    return (int)n;
}

static int64_t bytes_size(void *ctx) { return (int64_t)((bytes_io *)ctx)->len; }

static void bytes_close(void *ctx) {
    bytes_io *b = (bytes_io *)ctx;
    free(b->data);
    free(b);
}

/* SigilStreamFileAccess, SigilReadable and the Sigil.NativeReadable that hands sigil's streams
 * to writeFrom, looked up only to tell whether an access streams. */
static jclass g_stream_access_class = NULL;
static jmethodID g_stream_open = NULL;
static jmethodID g_stream_write_from = NULL;
static jclass g_readable_class = NULL;
static jmethodID g_readable_size = NULL;
static jmethodID g_readable_read = NULL;
static jmethodID g_readable_close = NULL;
static jclass g_native_readable_class = NULL;
static jmethodID g_native_readable_ctor = NULL;

static bool stream_classes_ready(void) {
    return g_stream_open && g_stream_write_from && g_readable_size && g_readable_read && g_readable_close &&
           g_native_readable_ctor;
}

static bool load_stream_classes(JNIEnv *env) {
    if (stream_classes_ready()) return true;
    if (!g_stream_access_class) g_stream_access_class = global_class(env, "com/nendo/sigil/SigilStreamFileAccess");
    if (!g_readable_class) g_readable_class = global_class(env, "com/nendo/sigil/SigilReadable");
    if (!g_native_readable_class) g_native_readable_class = global_class(env, "com/nendo/sigil/Sigil$NativeReadable");
    if (!g_stream_access_class || !g_readable_class || !g_native_readable_class) return false;
    g_stream_open = find_method(env, g_stream_access_class, "open",
        "(Ljava/lang/String;Ljava/lang/String;)Lcom/nendo/sigil/SigilReadable;");
    g_stream_write_from = find_method(env, g_stream_access_class, "writeFrom",
        "(Ljava/lang/String;Ljava/lang/String;Lcom/nendo/sigil/SigilReadable;)Z");
    g_readable_size = find_method(env, g_readable_class, "getSize", "()J");
    g_readable_read = find_method(env, g_readable_class, "read", "(J[BII)I");
    g_readable_close = find_method(env, g_readable_class, "close", "()V");
    g_native_readable_ctor = find_method(env, g_native_readable_class, "<init>", "(JJ)V");
    return stream_classes_ready();
}

static void unload_stream_classes(JNIEnv *env) {
    if (g_stream_access_class) (*env)->DeleteGlobalRef(env, g_stream_access_class);
    if (g_readable_class) (*env)->DeleteGlobalRef(env, g_readable_class);
    if (g_native_readable_class) (*env)->DeleteGlobalRef(env, g_native_readable_class);
    g_stream_access_class = NULL;
    g_readable_class = NULL;
    g_native_readable_class = NULL;
    g_stream_open = NULL;
    g_stream_write_from = NULL;
    g_readable_size = NULL;
    g_readable_read = NULL;
    g_readable_close = NULL;
    g_native_readable_ctor = NULL;
}

static jclass g_posix_access_class = NULL;

/* `access` is PosixFileAccess, whose files are a real folder sigil can reach itself. */
static bool is_posix_access(JNIEnv *env, jobject access) {
    if (!g_posix_access_class) g_posix_access_class = global_class(env, "com/nendo/sigil/PosixFileAccess");
    return access && g_posix_access_class && (*env)->IsInstanceOf(env, access, g_posix_access_class);
}

/* The callbacks' context for `access` under `root`. Release it with access_done. A folder that
 * won't open leaves `folder` NULL with `direct` empty, so every call through it fails. */
static access_ctx access_for(JNIEnv *env, jobject access, jstring root) {
    access_ctx a;
    memset(&a, 0, sizeof(a));
    a.env = env;
    a.access = access;
    a.root = root;
    if (is_posix_access(env, access)) {
        static const char *const no_listing[1] = { NULL };
        const char *path = root ? jni_utf8(env, root) : NULL;
        a.posix = true;
        a.streams = true;
        a.renames = true;
        a.makes_folders = true;
        a.direct.struct_version = SIGIL_SYNC_REQUEST_V5;
        a.direct.save.struct_version = SIGIL_SAVE_REQUEST_V1;
        a.direct.save.listing = no_listing;
        if (path) sigil_sync_folder_open(path, &a.direct, &a.folder);
        if (path) jni_free(path);
        return a;
    }
    a.streams = access && load_stream_classes(env) && (*env)->IsInstanceOf(env, access, g_stream_access_class);
    a.renames = access && access_renames(env, access);
    a.makes_folders = access && access_makes_folders(env, access);
    return a;
}

static void access_done(access_ctx *a) {
    sigil_save_folder_free(a->folder);
    a->folder = NULL;
}

/* Closes a SigilReadable; what close throws is cleared, as the file was read or written already. */
static void close_readable(JNIEnv *env, jobject readable) {
    access_threw(env);
    (*env)->CallVoidMethod(env, readable, g_readable_close);
    access_threw(env);
}

/* The largest piece a stream moves between Java and sigil in one call. */
#define STREAM_CHUNK (1 << 20)

/* A SigilReadable as a sigil_io: each read calls SigilReadable.read through one reused array. */
typedef struct {
    JNIEnv *env;
    jobject readable;
    jbyteArray chunk;
    jsize chunk_len;
    int64_t size;
} readable_io;

static int readable_read(void *ctx, uint64_t off, void *buf, size_t len) {
    readable_io *r = (readable_io *)ctx;
    JNIEnv *env = r->env;
    if (len > (size_t)INT32_MAX) len = (size_t)INT32_MAX;
    size_t done = 0;
    while (done < len) {
        jsize want = len - done < (size_t)r->chunk_len ? (jsize)(len - done) : r->chunk_len;
        jint got = (*env)->CallIntMethod(env, r->readable, g_readable_read, (jlong)(off + done), r->chunk, (jint)0,
                                         (jint)want);
        if (access_threw(env) || got > want) return -1;
        if (got <= 0) break;
        (*env)->GetByteArrayRegion(env, r->chunk, 0, got, (jbyte *)buf + done);
        done += (size_t)got;
    }
    return (int)done;
}

static int64_t readable_size(void *ctx) { return ((readable_io *)ctx)->size; }

static void readable_close(void *ctx) {
    readable_io *r = (readable_io *)ctx;
    JNIEnv *env = r->env;
    close_readable(env, r->readable);
    (*env)->DeleteGlobalRef(env, r->readable);
    (*env)->DeleteGlobalRef(env, r->chunk);
    free(r);
}

static sigil_io *open_member_stream(access_ctx *a, const char *relative_path) {
    JNIEnv *env = a->env;
    jstring jpath = jni_string(env, relative_path);
    jobject readable = jpath ? (*env)->CallObjectMethod(env, a->access, g_stream_open, a->root, jpath) : NULL;
    if (jpath) (*env)->DeleteLocalRef(env, jpath);
    if (access_threw(env) || !readable) return NULL;
    jlong size = (*env)->CallLongMethod(env, readable, g_readable_size);
    bool sized = !access_threw(env) && size >= 0;
    jsize chunk_len = size > 0 && size < STREAM_CHUNK ? (jsize)size : size > 0 ? STREAM_CHUNK : 1;
    jbyteArray chunk = sized ? (*env)->NewByteArray(env, chunk_len) : NULL;
    readable_io *r = chunk ? (readable_io *)calloc(1, sizeof(*r)) : NULL;
    sigil_io *io = r ? (sigil_io *)calloc(1, sizeof(*io)) : NULL;
    jobject global_readable = io ? (*env)->NewGlobalRef(env, readable) : NULL;
    jobject global_chunk = global_readable ? (*env)->NewGlobalRef(env, chunk) : NULL;
    if (access_threw(env) || !global_chunk) {
        if (global_readable) (*env)->DeleteGlobalRef(env, global_readable);
        close_readable(env, readable);
        if (chunk) (*env)->DeleteLocalRef(env, chunk);
        (*env)->DeleteLocalRef(env, readable);
        free(r);
        free(io);
        return NULL;
    }
    (*env)->DeleteLocalRef(env, chunk);
    (*env)->DeleteLocalRef(env, readable);
    r->env = env;
    r->readable = global_readable;
    r->chunk = (jbyteArray)global_chunk;
    r->chunk_len = chunk_len;
    r->size = (int64_t)size;
    io->read = readable_read;
    io->size = readable_size;
    io->close = readable_close;
    io->ctx = r;
    return io;
}

static sigil_io *open_member(void *ctx, const char *relative_path) {
    access_ctx *a = (access_ctx *)ctx;
    if (a->posix) return a->folder ? a->direct.save.open(a->direct.save.open_ctx, relative_path) : NULL;
    if (a->streams) return open_member_stream(a, relative_path);
    JNIEnv *env = a->env;
    jstring jpath = jni_string(env, relative_path);
    jbyteArray data = jpath ? (jbyteArray)(*env)->CallObjectMethod(env, a->access, g_access_read, a->root, jpath) : NULL;
    if (jpath) (*env)->DeleteLocalRef(env, jpath);
    if (access_threw(env) || !data) return NULL;
    jsize len = (*env)->GetArrayLength(env, data);
    bytes_io *b = (bytes_io *)calloc(1, sizeof(*b));
    sigil_io *io = (sigil_io *)calloc(1, sizeof(*io));
    if (b) b->data = (uint8_t *)malloc(len ? (size_t)len : 1);
    if (!b || !io || !b->data) {
        if (b) free(b->data);
        free(b);
        free(io);
        (*env)->DeleteLocalRef(env, data);
        return NULL;
    }
    (*env)->GetByteArrayRegion(env, data, 0, len, (jbyte *)b->data);
    (*env)->DeleteLocalRef(env, data);
    b->len = (size_t)len;
    io->read = bytes_read;
    io->size = bytes_size;
    io->close = bytes_close;
    io->ctx = b;
    return io;
}

static jobject member_list(JNIEnv *env, const sigil_save_member *members, size_t count) {
    jobject list = (*env)->NewObject(env, g_array_list_class, g_array_list_ctor);
    if (!list) return NULL;
    for (size_t i = 0; i < count; i++) {
        jstring jpath  = jni_string(env,members[i].path);
        jstring jentry = jni_string(env,members[i].entry);
        jobject m = (*env)->NewObject(env, g_member_class, g_member_ctor,
                                      jpath, jentry, (jint)members[i].role,
                                      members[i].present ? JNI_TRUE : JNI_FALSE, (jint)members[i].area);
        if (m) (*env)->CallBooleanMethod(env, list, g_array_list_add, m);
        (*env)->DeleteLocalRef(env, jpath);
        (*env)->DeleteLocalRef(env, jentry);
        if (m) (*env)->DeleteLocalRef(env, m);
    }
    return list;
}

static jobject string_list(JNIEnv *env, char (*items)[SIGIL_SAVE_PATH_MAX], size_t count) {
    jobject list = (*env)->NewObject(env, g_array_list_class, g_array_list_ctor);
    if (!list) return NULL;
    for (size_t i = 0; i < count; i++) {
        jstring s = jni_string(env,items[i]);
        (*env)->CallBooleanMethod(env, list, g_array_list_add, s);
        (*env)->DeleteLocalRef(env, s);
    }
    return list;
}

/* An ArrayList of SigilSaveAlternate, or NULL with an exception pending. */
static jobject alternate_list(JNIEnv *env, const sigil_save_alternate *alternates, size_t count) {
    jobject list = (*env)->NewObject(env, g_array_list_class, g_array_list_ctor);
    for (size_t i = 0; list && i < count; i++) {
        const sigil_save_alternate *a = &alternates[i];
        jstring jpath = jni_string(env,a->path);
        jobject keys = (*env)->NewObject(env, g_array_list_class, g_array_list_ctor);
        jobject values = (*env)->NewObject(env, g_array_list_class, g_array_list_ctor);
        for (size_t o = 0; keys && values && o < a->option_count; o++) {
            jstring k = jni_string(env,a->options[o].key);
            jstring v = jni_string(env,a->options[o].value);
            (*env)->CallBooleanMethod(env, keys, g_array_list_add, k);
            (*env)->CallBooleanMethod(env, values, g_array_list_add, v);
            (*env)->DeleteLocalRef(env, k);
            (*env)->DeleteLocalRef(env, v);
        }
        jobject alt = jpath && keys && values && !(*env)->ExceptionCheck(env)
                          ? (*env)->NewObject(env, g_alternate_class, g_alternate_ctor, jpath,
                                              a->shared ? JNI_TRUE : JNI_FALSE, keys, values)
                          : NULL;
        if (alt) (*env)->CallBooleanMethod(env, list, g_array_list_add, alt);
        (*env)->DeleteLocalRef(env, jpath);
        (*env)->DeleteLocalRef(env, keys);
        (*env)->DeleteLocalRef(env, values);
        if (!alt || (*env)->ExceptionCheck(env)) return NULL;
        (*env)->DeleteLocalRef(env, alt);
    }
    return list;
}

/* NULL-terminated copy of a Java String[]; free with release_strings. */
static const char **borrow_strings(JNIEnv *env, jobjectArray arr, jsize *out_count) {
    jsize count = arr ? (*env)->GetArrayLength(env, arr) : 0;
    const char **out = (const char **)calloc((size_t)count + 1, sizeof(char *));
    if (!out) { *out_count = 0; return NULL; }
    for (jsize i = 0; i < count; i++) {
        jstring s = (jstring)(*env)->GetObjectArrayElement(env, arr, i);
        out[i] = jni_utf8(env, s);
        if (s) (*env)->DeleteLocalRef(env, s);
    }
    *out_count = count;
    return out;
}

static void release_strings(const char **strings, jsize count) {
    if (!strings) return;
    for (jsize i = 0; i < count; i++) jni_free(strings[i]);
    free((void *)strings);
}

/* The stored fields one platform has, SigilResult.platformFields: the N64
 * header, md5, md5_n64, sha256 and Gopher64 name, the Xbox signature key and
 * the disc header's title into `result`, and the N64 goodname, the last,
 * returned for the request, freed by the caller; NULL when it is empty. */
static char *copy_platform_fields(JNIEnv *env, jobjectArray jfields, sigil_result *result) {
    jsize count = 0;
    const char **stored = borrow_strings(env, jfields, &count);
    char *fields[] = { result->n64_header, result->n64_md5, result->n64_md5_n64, result->n64_sha256,
                       result->n64_gopher64_name, result->xbox_signature_key, result->header_title };
    size_t caps[] = { sizeof(result->n64_header), sizeof(result->n64_md5), sizeof(result->n64_md5_n64),
                      sizeof(result->n64_sha256), sizeof(result->n64_gopher64_name),
                      sizeof(result->xbox_signature_key), sizeof(result->header_title) };
    uint32_t *numbers[] = { &result->genesis_ram_type, &result->genesis_ram_start, &result->genesis_ram_end };
    const jsize kept = (jsize)(sizeof(fields) / sizeof(fields[0]));
    const jsize counted = kept + (jsize)(sizeof(numbers) / sizeof(numbers[0]));
    for (jsize i = 0; stored && i < count && i < kept; i++) {
        if (stored[i]) snprintf(fields[i], caps[i], "%s", stored[i]);
    }
    for (jsize i = kept; stored && i < count && i < counted; i++) {
        if (stored[i]) *numbers[i - kept] = (uint32_t)strtoul(stored[i], NULL, 10);
    }
    char *goodname = stored && count > counted && stored[counted] && stored[counted][0] ? strdup(stored[counted])
                                                                                       : NULL;
    release_strings(stored, count);
    return goodname;
}

JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeLocateSaves(JNIEnv *env, jclass clazz,
                                              jstring jlayout, jstring jplatform,
                                              jstring jcontent, jstring jtitle_id, jstring jraw_serial,
                                              jstring jsave_id, jint features, jobjectArray jplatform_fields,
                                              jobjectArray jopt_keys, jobjectArray jopt_values,
                                              jobjectArray jlisting, jstring jroot, jstring jprofile,
                                              jobject jaccess) {
    (void)clazz;
    if (!jlayout || !jcontent || !jaccess) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return NULL; }
    if (!load_access_class(env)) { throw_binding_broken(env, "SigilFileAccess"); return NULL; }

    const char *layout   = jni_utf8(env, jlayout);
    const char *platform = jplatform ? jni_utf8(env, jplatform) : NULL;
    const char *content  = jni_utf8(env, jcontent);
    const char *title_id = jtitle_id ? jni_utf8(env, jtitle_id) : NULL;
    const char *raw_serial = jraw_serial ? jni_utf8(env, jraw_serial) : NULL;
    const char *save_id  = jsave_id ? jni_utf8(env, jsave_id) : NULL;
    const char *root     = jroot ? jni_utf8(env, jroot) : NULL;
    const char *profile  = jprofile ? jni_utf8(env, jprofile) : NULL;

    jsize key_count = 0, value_count = 0, listing_count = 0;
    const char **keys    = borrow_strings(env, jopt_keys, &key_count);
    const char **values  = borrow_strings(env, jopt_values, &value_count);
    const char **listing = borrow_strings(env, jlisting, &listing_count);

    sigil_save_option *options = NULL;
    size_t option_count = 0;
    if (keys && values && key_count == value_count && key_count > 0) {
        options = (sigil_save_option *)calloc((size_t)key_count, sizeof(*options));
        if (options) {
            for (jsize i = 0; i < key_count; i++) {
                options[i].key = keys[i];
                options[i].value = values[i];
            }
            option_count = (size_t)key_count;
        }
    }

    sigil_result result;
    memset(&result, 0, sizeof(result));
    result.struct_version = SIGIL_RESULT_V7;
    result.features = (uint32_t)features;
    if (title_id) strncpy(result.title_id, title_id, sizeof(result.title_id) - 1);
    if (raw_serial) strncpy(result.raw_serial, raw_serial, sizeof(result.raw_serial) - 1);
    if (save_id)  strncpy(result.save_id, save_id, sizeof(result.save_id) - 1);
    char *goodname = copy_platform_fields(env, jplatform_fields, &result);

    sigil_save_request req;
    memset(&req, 0, sizeof(req));
    req.struct_version = SIGIL_SAVE_REQUEST_V1;
    req.layout = layout;
    req.platform = platform;
    req.content_path = content;
    req.result = &result;
    req.features = (uint32_t)features;
    req.options = options;
    req.option_count = option_count;
    req.listing = listing;
    req.listing_count = (size_t)listing_count;
    req.root_path = root;
    req.profile = profile;
    req.n64_goodname = goodname;
    access_ctx actx = access_for(env, jaccess, jroot);
    if (root && sigil_save_layout_top(layout)) {
        req.open = open_member;
        req.open_ctx = &actx;
    }

    sigil_save_unit *unit = NULL;
    int rc = sigil_save_resolve(&req, &unit);
    access_done(&actx);

    jobject out = NULL;
    bool binding_broken = false;
    if (rc == SIGIL_OK && unit) {
        load_unit_classes(env);
        binding_broken = !unit_classes_ready();
        if (!binding_broken) {
            jstring jkey      = jni_string(env,unit->key);
            jstring jartifact = jni_string(env,unit->artifact);
            jstring jhash     = jni_string(env,unit->content_hash);
            jstring jidentity = jni_string(env,unit->identity_hash);
            jobject members   = member_list(env, unit->members, unit->member_count);
            jobject expected  = member_list(env, unit->expected, unit->expected_count);
            jobject unkeyed   = string_list(env, unit->unkeyed, unit->unkeyed_count);
            jobject alternates = alternate_list(env, unit->alternates, unit->alternate_count);
            if (members && expected && unkeyed && alternates) {
                out = (*env)->NewObject(env, g_unit_class, g_unit_ctor,
                                        jkey, (jint)unit->shape, members, expected, unkeyed,
                                        jartifact, jhash, jidentity, alternates);
            }
        }
    }
    sigil_save_unit_free(unit);

    free(options);
    release_strings(keys, key_count);
    release_strings(values, value_count);
    release_strings(listing, listing_count);
    jni_free(layout);
    if (platform) jni_free(platform);
    jni_free(content);
    if (title_id) jni_free(title_id);
    if (raw_serial) jni_free(raw_serial);
    if (save_id)  jni_free(save_id);
    if (root)     jni_free(root);
    if (profile)  jni_free(profile);
    free(goodname);

    if (rc != SIGIL_OK) throw_sigil(env, rc);
    else if (binding_broken) throw_binding_broken(env, "SigilSaveMember or SigilSaveUnit");
    else if (!out && !(*env)->ExceptionCheck(env)) throw_sigil(env, SIGIL_ERR_OOM);
    return out;
}

JNIEXPORT jobjectArray JNICALL
Java_com_nendo_sigil_Sigil_nativeHashSaves(JNIEnv *env, jclass clazz,
                                            jstring jroot, jstring jkey, jint shape,
                                            jobjectArray jpaths, jobjectArray jentries,
                                            jintArray jroles, jobject jaccess) {
    (void)clazz;
    jclass string_class = (*env)->FindClass(env, "java/lang/String");
    if (!jroot || !jkey || !jpaths || !jentries || !jroles || !jaccess || !string_class) {
        throw_sigil(env, SIGIL_ERR_INVALID_ARG);
        return NULL;
    }
    if (!load_access_class(env)) { throw_binding_broken(env, "SigilFileAccess"); return NULL; }

    jsize path_count = 0, entry_count = 0;
    const char **paths   = borrow_strings(env, jpaths, &path_count);
    const char **entries = borrow_strings(env, jentries, &entry_count);
    jsize role_count = (*env)->GetArrayLength(env, jroles);
    jint *roles = (*env)->GetIntArrayElements(env, jroles, NULL);
    const char *root = jni_utf8(env, jroot);
    const char *key  = jni_utf8(env, jkey);

    int rc = SIGIL_ERR_INVALID_ARG;
    sigil_save_unit unit;
    memset(&unit, 0, sizeof(unit));
    if (paths && entries && roles && path_count == entry_count && path_count == role_count) {
        unit.struct_version = SIGIL_SAVE_UNIT_V1;
        unit.shape = (int)shape;
        strncpy(unit.key, key, SIGIL_SAVE_ENTRY_MAX - 1);
        unit.members = (sigil_save_member *)calloc((size_t)path_count, sizeof(sigil_save_member));
        if (!unit.members) {
            rc = SIGIL_ERR_OOM;
        } else {
            for (jsize i = 0; i < path_count; i++) {
                strncpy(unit.members[i].path, paths[i] ? paths[i] : "", SIGIL_SAVE_PATH_MAX - 1);
                strncpy(unit.members[i].entry, entries[i] ? entries[i] : "", SIGIL_SAVE_ENTRY_MAX - 1);
                unit.members[i].role = (int)roles[i];
                unit.members[i].present = 1;
            }
            unit.member_count = (size_t)path_count;
            access_ctx actx = access_for(env, jaccess, jroot);
            rc = sigil_save_hash(&unit, open_member, &actx);
            access_done(&actx);
        }
    }

    jobjectArray out = NULL;
    if (rc == SIGIL_OK) {
        out = (*env)->NewObjectArray(env, 2, string_class, NULL);
        jstring jhash     = jni_string(env,unit.content_hash);
        jstring jidentity = jni_string(env,unit.identity_hash);
        (*env)->SetObjectArrayElement(env, out, 0, jhash);
        (*env)->SetObjectArrayElement(env, out, 1, jidentity);
        (*env)->DeleteLocalRef(env, jhash);
        (*env)->DeleteLocalRef(env, jidentity);
    }

    free(unit.members);
    release_strings(paths, path_count);
    release_strings(entries, entry_count);
    if (roles) (*env)->ReleaseIntArrayElements(env, jroles, roles, JNI_ABORT);
    jni_free(root);
    jni_free(key);

    if (rc != SIGIL_OK) throw_sigil(env, rc);
    return out;
}

/* ---- memory cards ---------------------------------------------------------- */

static bool card_classes_ready(void) {
    return g_card_entry_class && g_card_entry_ctor && g_card_listing_class && g_card_listing_ctor
        && g_array_list_class && g_array_list_ctor && g_array_list_add;
}

static void load_card_classes(JNIEnv *env) {
    if (card_classes_ready()) return;
    if (!g_card_entry_class) g_card_entry_class = global_class(env, "com/nendo/sigil/SigilCardEntry");
    if (!g_card_listing_class) g_card_listing_class = global_class(env, "com/nendo/sigil/SigilCardListing");
    if (!g_array_list_class) g_array_list_class = global_class(env, "java/util/ArrayList");
    if (!g_card_entry_class || !g_card_listing_class || !g_array_list_class) return;
    /* SigilCardEntry(name, ownerId, blocks, firstBlock) */
    g_card_entry_ctor = find_method(env, g_card_entry_class, "<init>",
        "(Ljava/lang/String;Ljava/lang/String;II)V");
    /* SigilCardListing(formatCode, totalBlocks, freeBlocks, freeSlots, corruptCount, entries, corruptEntries) */
    g_card_listing_ctor = find_method(env, g_card_listing_class, "<init>",
        "(IIIIILjava/util/List;Ljava/util/List;)V");
    if (!g_array_list_ctor) g_array_list_ctor = find_method(env, g_array_list_class, "<init>", "()V");
    if (!g_array_list_add) g_array_list_add = find_method(env, g_array_list_class, "add", "(Ljava/lang/Object;)Z");
}

static jstring save_name_string(JNIEnv *env, const char *raw) {
    char escaped[3 * SIGIL_CARD_NAME_MAX + 1];
    sigil_save_name_escape(raw, escaped, sizeof(escaped));
    return jni_string(env,escaped);
}

/* An ArrayList of SigilCardEntry for `count` entries, or NULL with an exception pending. */
static jobject card_entry_list(JNIEnv *env, const sigil_card_entry *entries, size_t count) {
    jobject list = (*env)->NewObject(env, g_array_list_class, g_array_list_ctor);
    for (size_t i = 0; list && i < count; i++) {
        const sigil_card_entry *e = &entries[i];
        jstring jname  = save_name_string(env, e->name);
        jstring jowner = save_name_string(env, e->owner_id);
        jobject je = (*env)->NewObject(env, g_card_entry_class, g_card_entry_ctor,
                                       jname, jowner, (jint)e->blocks, (jint)e->first_block);
        if (je) (*env)->CallBooleanMethod(env, list, g_array_list_add, je);
        (*env)->DeleteLocalRef(env, jname);
        (*env)->DeleteLocalRef(env, jowner);
        if (je) (*env)->DeleteLocalRef(env, je);
    }
    return list;
}

JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeListCard(JNIEnv *env, jclass clazz, jstring jroot, jstring jname,
                                          jobject jaccess) {
    (void)clazz;
    if (!jroot || !jname || !jaccess) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return NULL; }
    if (!load_access_class(env)) { throw_binding_broken(env, "SigilFileAccess"); return NULL; }
    const char *name = jni_utf8(env, jname);
    access_ctx actx = access_for(env, jaccess, jroot);
    sigil_io *io = name ? open_member(&actx, name) : NULL;
    access_done(&actx);
    if (name) jni_free(name);
    if (!io) { throw_sigil(env, SIGIL_ERR_IO); return NULL; }

    sigil_card_listing *listing = NULL;
    int rc = sigil_card_list(io, &listing);
    sigil_io_close(io);
    if (rc != SIGIL_OK) { throw_sigil(env, rc); return NULL; }

    load_card_classes(env);
    if (!card_classes_ready()) {
        sigil_card_listing_free(listing);
        throw_binding_broken(env, "SigilCardEntry or SigilCardListing");
        return NULL;
    }

    jobject out = NULL;
    jobject entries = card_entry_list(env, listing->entries, listing->entry_count);
    jobject corrupt = entries ? card_entry_list(env, listing->corrupt_entries, listing->corrupt_entry_count) : NULL;
    if (entries && corrupt) {
        out = (*env)->NewObject(env, g_card_listing_class, g_card_listing_ctor,
                                (jint)listing->format, (jint)listing->total_blocks,
                                (jint)listing->free_blocks, (jint)listing->free_slots,
                                (jint)listing->corrupt_count, entries, corrupt);
    }
    sigil_card_listing_free(listing);
    if (!out && !(*env)->ExceptionCheck(env)) throw_sigil(env, SIGIL_ERR_OOM);
    return out;
}

static jclass g_repair_entry_class = NULL;
static jmethodID g_repair_entry_ctor = NULL;
static jclass g_repair_class = NULL;
static jmethodID g_repair_ctor = NULL;

static bool repair_classes_ready(void) {
    return g_repair_entry_class && g_repair_entry_ctor && g_repair_class && g_repair_ctor && g_array_list_class &&
           g_array_list_ctor && g_array_list_add;
}

static void load_repair_classes(JNIEnv *env) {
    if (repair_classes_ready()) return;
    load_card_classes(env);
    if (!g_repair_entry_class) g_repair_entry_class = global_class(env, "com/nendo/sigil/SigilCardRepairEntry");
    if (!g_repair_class) g_repair_class = global_class(env, "com/nendo/sigil/SigilCardRepair");
    if (!g_repair_entry_class || !g_repair_class) return;
    /* SigilCardRepairEntry(name, ownerId, firstBlock, damageCode, repaired) */
    g_repair_entry_ctor = find_method(env, g_repair_entry_class, "<init>",
        "(Ljava/lang/String;Ljava/lang/String;IIZ)V");
    /* SigilCardRepair(formatCode, data, entries) */
    g_repair_ctor = find_method(env, g_repair_class, "<init>", "(I[BLjava/util/List;)V");
}

/* The report as a SigilCardRepair, or NULL with an exception pending. */
static jobject repair_object(JNIEnv *env, const sigil_card_repair_report *report) {
    jobject list = (*env)->NewObject(env, g_array_list_class, g_array_list_ctor);
    for (size_t i = 0; list && i < report->entry_count; i++) {
        const sigil_card_repair_entry *e = &report->entries[i];
        jstring jname = save_name_string(env, e->name);
        jstring jowner = save_name_string(env, e->owner_id);
        jobject je = jname && jowner ? (*env)->NewObject(env, g_repair_entry_class, g_repair_entry_ctor, jname, jowner,
                                                         (jint)e->first_block, (jint)e->damage,
                                                         (jboolean)(e->repaired != 0))
                                     : NULL;
        if (je) (*env)->CallBooleanMethod(env, list, g_array_list_add, je);
        (*env)->DeleteLocalRef(env, jname);
        (*env)->DeleteLocalRef(env, jowner);
        (*env)->DeleteLocalRef(env, je);
        if (!je || (*env)->ExceptionCheck(env)) {
            (*env)->DeleteLocalRef(env, list);
            return NULL;
        }
    }
    jbyteArray data = NULL;
    if (list && report->data) {
        data = (*env)->NewByteArray(env, (jsize)report->len);
        if (data) (*env)->SetByteArrayRegion(env, data, 0, (jsize)report->len, (const jbyte *)report->data);
    }
    jobject out = list && (!report->data || data)
        ? (*env)->NewObject(env, g_repair_class, g_repair_ctor, (jint)report->format, data, list)
        : NULL;
    (*env)->DeleteLocalRef(env, data);
    (*env)->DeleteLocalRef(env, list);
    return out;
}

JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeRepairCard(JNIEnv *env, jclass clazz, jstring jroot, jstring jname,
                                            jobject jaccess) {
    (void)clazz;
    if (!jroot || !jname || !jaccess) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return NULL; }
    if (!load_access_class(env)) { throw_binding_broken(env, "SigilFileAccess"); return NULL; }
    load_repair_classes(env);
    if (!repair_classes_ready()) { throw_binding_broken(env, "SigilCardRepair or SigilCardRepairEntry"); return NULL; }
    const char *name = jni_utf8(env, jname);
    access_ctx actx = access_for(env, jaccess, jroot);
    sigil_io *io = name ? open_member(&actx, name) : NULL;
    access_done(&actx);
    if (name) jni_free(name);
    if (!io) { throw_sigil(env, SIGIL_ERR_IO); return NULL; }

    sigil_card_repair_report *report = NULL;
    int rc = sigil_card_repair(io, &report);
    sigil_io_close(io);
    if (rc != SIGIL_OK) { throw_sigil(env, rc); return NULL; }
    jobject out = repair_object(env, report);
    sigil_card_repair_report_free(report);
    if (!out && !(*env)->ExceptionCheck(env)) throw_sigil(env, SIGIL_ERR_OOM);
    else if (!out) oom_as_sigil(env);
    return out;
}

/* ---- sync ------------------------------------------------------------------ */

static void load_sync_result_class(JNIEnv *env) {
    if (g_sync_result_class && g_sync_result_ctor && g_other_id_ctor && alternate_class_ready()) return;
    load_alternate_class(env);
    if (!g_sync_result_class) g_sync_result_class = global_class(env, "com/nendo/sigil/SigilSyncResult");
    if (!g_other_id_class) g_other_id_class = global_class(env, "com/nendo/sigil/SigilOtherId");
    if (!g_array_list_class) g_array_list_class = global_class(env, "java/util/ArrayList");
    if (!g_sync_result_class || !g_other_id_class || !g_array_list_class) return;
    /* SigilSyncResult(artifact, shapeCode, data, contentHash, identityHash, changed, state,
     *                 unowned, restoreAgain, otherIds, profiles, profile, alternates, hardcoreMarker,
     *                 unownedChanged, makerProfile, unitSize) */
    g_sync_result_ctor = find_method(env, g_sync_result_class, "<init>",
        "(Ljava/lang/String;I[BLjava/lang/String;Ljava/lang/String;Z[BLjava/util/List;ZLjava/util/List;Ljava/util/List;Ljava/lang/String;Ljava/util/List;ZILjava/lang/String;J)V");
    /* SigilOtherId(id, saves) */
    g_other_id_ctor = find_method(env, g_other_id_class, "<init>", "(Ljava/lang/String;I)V");
    if (!g_array_list_ctor) g_array_list_ctor = find_method(env, g_array_list_class, "<init>", "()V");
    if (!g_array_list_add) g_array_list_add = find_method(env, g_array_list_class, "add", "(Ljava/lang/Object;)Z");
}

static jobject name_list(JNIEnv *env, char (*items)[SIGIL_CARD_NAME_MAX], size_t count) {
    jobject list = (*env)->NewObject(env, g_array_list_class, g_array_list_ctor);
    if (!list) return NULL;
    for (size_t i = 0; i < count; i++) {
        jstring s = save_name_string(env, items[i]);
        (*env)->CallBooleanMethod(env, list, g_array_list_add, s);
        (*env)->DeleteLocalRef(env, s);
    }
    return list;
}

static jbyteArray byte_array(JNIEnv *env, const uint8_t *data, size_t len) {
    if (len > (size_t)INT32_MAX) {
        jclass oom = find_class(env, "java/lang/OutOfMemoryError");
        if (oom) (*env)->ThrowNew(env, oom, "sigil: array longer than a Java array can hold");
        return NULL;
    }
    jbyteArray out = (*env)->NewByteArray(env, (jsize)len);
    if (out && len) (*env)->SetByteArrayRegion(env, out, 0, (jsize)len, (const jbyte *)data);
    return out;
}

static int write_member(void *ctx, const char *relative_path, const uint8_t *data, size_t len) {
    access_ctx *a = (access_ctx *)ctx;
    if (a->posix) return a->folder ? a->direct.write(a->direct.write_ctx, relative_path, data, len) : -1;
    JNIEnv *env = a->env;
    jstring jpath = jni_string(env, relative_path);
    jbyteArray jdata = jpath ? byte_array(env, data, len) : NULL;
    jboolean ok = jdata ? (*env)->CallBooleanMethod(env, a->access, g_access_write, a->root, jpath, jdata) : JNI_FALSE;
    if (jpath) (*env)->DeleteLocalRef(env, jpath);
    if (jdata) (*env)->DeleteLocalRef(env, jdata);
    return !access_threw(env) && ok ? 0 : -1;
}

static int write_member_at(void *ctx, const char *relative_path, uint64_t offset, const uint8_t *data, size_t len) {
    access_ctx *a = (access_ctx *)ctx;
    if (a->posix) return a->folder ? a->direct.write_at(a->direct.write_ctx, relative_path, offset, data, len) : -1;
    JNIEnv *env = a->env;
    jstring jpath = jni_string(env, relative_path);
    jbyteArray jdata = jpath ? byte_array(env, data, len) : NULL;
    jboolean ok = jdata ? (*env)->CallBooleanMethod(env, a->access, g_part_access_write_at, a->root, jpath, (jlong)offset,
                                                    jdata)
                        : JNI_FALSE;
    if (jpath) (*env)->DeleteLocalRef(env, jpath);
    if (jdata) (*env)->DeleteLocalRef(env, jdata);
    return !access_threw(env) && ok ? 0 : -1;
}

static int remove_member(void *ctx, const char *relative_path) {
    access_ctx *a = (access_ctx *)ctx;
    if (a->posix) return a->folder ? a->direct.remove(a->direct.write_ctx, relative_path) : -1;
    JNIEnv *env = a->env;
    jstring jpath = jni_string(env, relative_path);
    jboolean ok = jpath ? (*env)->CallBooleanMethod(env, a->access, g_access_remove, a->root, jpath) : JNI_FALSE;
    if (jpath) (*env)->DeleteLocalRef(env, jpath);
    return !access_threw(env) && ok ? 0 : -1;
}

static int rename_member(void *ctx, const char *from, const char *to) {
    access_ctx *a = (access_ctx *)ctx;
    if (a->posix) return a->folder ? a->direct.rename(a->direct.write_ctx, from, to) : -1;
    JNIEnv *env = a->env;
    jstring jfrom = jni_string(env, from);
    jstring jto = jfrom ? jni_string(env, to) : NULL;
    jboolean ok = jto ? (*env)->CallBooleanMethod(env, a->access, g_rename_access_rename, a->root, jfrom, jto)
                      : JNI_FALSE;
    if (jfrom) (*env)->DeleteLocalRef(env, jfrom);
    if (jto) (*env)->DeleteLocalRef(env, jto);
    return !access_threw(env) && ok ? 0 : -1;
}

static int make_member_dir(void *ctx, const char *relative_path) {
    access_ctx *a = (access_ctx *)ctx;
    if (a->posix) return a->folder ? a->direct.make_dir(a->direct.write_ctx, relative_path) : -1;
    JNIEnv *env = a->env;
    jstring jpath = jni_string(env, relative_path);
    jboolean ok = jpath ? (*env)->CallBooleanMethod(env, a->access, g_folder_access_make, a->root, jpath) : JNI_FALSE;
    if (jpath) (*env)->DeleteLocalRef(env, jpath);
    return !access_threw(env) && ok ? 0 : -1;
}

/* Hands `src` to SigilStreamFileAccess.writeFrom as a Sigil.NativeReadable, closed once writeFrom
 * returns, since `src` is valid only for this call. */
static int write_member_from(void *ctx, const char *relative_path, const sigil_io *src) {
    access_ctx *a = (access_ctx *)ctx;
    if (a->posix) return a->folder ? a->direct.write_from(a->direct.write_ctx, relative_path, src) : -1;
    JNIEnv *env = a->env;
    int64_t size = src->size ? src->size(src->ctx) : -1;
    if (size < 0) return -1;
    jstring jpath = jni_string(env, relative_path);
    jobject readable = NULL;
    if (jpath) {
        readable = (*env)->NewObject(env, g_native_readable_class, g_native_readable_ctor, (jlong)(intptr_t)src,
                                     (jlong)size);
    }
    jboolean ok = readable ? (*env)->CallBooleanMethod(env, a->access, g_stream_write_from, a->root, jpath, readable)
                           : JNI_FALSE;
    bool threw = access_threw(env);
    if (readable) {
        close_readable(env, readable);
        (*env)->DeleteLocalRef(env, readable);
    }
    if (jpath) (*env)->DeleteLocalRef(env, jpath);
    return !threw && ok ? 0 : -1;
}

/* Reads up to `length` bytes at `position` of the sigil_io at `handle` into `buffer` from `offset`, for
 * Sigil.NativeReadable, which checks the range and that the stream is still open. */
JNIEXPORT jint JNICALL
Java_com_nendo_sigil_Sigil_nativeStreamRead(JNIEnv *env, jclass clazz, jlong handle, jlong position, jbyteArray buffer,
                                            jint offset, jint length) {
    (void)clazz;
    const sigil_io *io = (const sigil_io *)(intptr_t)handle;
    if (length <= 0) return 0;
    size_t want = length < STREAM_CHUNK ? (size_t)length : (size_t)STREAM_CHUNK;
    uint8_t *chunk = (uint8_t *)malloc(want);
    if (!chunk) {
        jclass oom = find_class(env, "java/lang/OutOfMemoryError");
        if (oom) (*env)->ThrowNew(env, oom, "sigil: no memory for a stream read");
        return -1;
    }
    int got = io->read(io->ctx, (uint64_t)position, chunk, want);
    if (got > 0) (*env)->SetByteArrayRegion(env, buffer, offset, (jsize)got, (const jbyte *)chunk);
    free(chunk);
    if (got < 0) {
        jclass io_error = find_class(env, "java/io/IOException");
        if (io_error) (*env)->ThrowNew(env, io_error, "sigil: the stream failed to read");
        return -1;
    }
    return got == 0 ? -1 : (jint)got;
}

/* The unit file nativeCollectTo writes, through sigil_unit_sink. */
static int unit_file_write_at(void *ctx, uint64_t offset, const void *data, size_t len) {
    int fd = *(const int *)ctx;
    const uint8_t *at = (const uint8_t *)data;
    while (len > 0) {
        ssize_t n = pwrite(fd, at, len, (off_t)offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        at += n;
        offset += (uint64_t)n;
        len -= (size_t)n;
    }
    return 0;
}

typedef struct {
    jobjectArray ids_array;
    const char **ids;
    jsize        id_count;
} borrowed_companion;

/* Borrows each companion's ids; NULL when memory runs out. */
static sigil_sync_companion *borrow_companions(JNIEnv *env, jobjectArray jids, borrowed_companion **out_borrowed,
                                               jsize *out_count) {
    *out_borrowed = NULL;
    *out_count = 0;
    jsize count = jids ? (*env)->GetArrayLength(env, jids) : 0;
    sigil_sync_companion *companions = calloc((size_t)count + 1, sizeof(*companions));
    borrowed_companion *borrowed = calloc((size_t)count + 1, sizeof(*borrowed));
    if (!companions || !borrowed) { free(companions); free(borrowed); return NULL; }
    *out_borrowed = borrowed;
    for (jsize i = 0; i < count; i++) {
        borrowed_companion *b = &borrowed[i];
        b->ids_array = (jobjectArray)(*env)->GetObjectArrayElement(env, jids, i);
        b->ids = borrow_strings(env, b->ids_array, &b->id_count);
        *out_count = i + 1;
        if (!b->ids) { free(companions); return NULL; }
        companions[i].game_ids = b->ids;
        companions[i].game_id_count = (size_t)b->id_count;
    }
    return companions;
}

static void release_companions(JNIEnv *env, borrowed_companion *borrowed, jsize count) {
    if (!borrowed) return;
    for (jsize i = 0; i < count; i++) {
        borrowed_companion *b = &borrowed[i];
        release_strings(b->ids, b->id_count);
        if (b->ids_array) (*env)->DeleteLocalRef(env, b->ids_array);
    }
    free(borrowed);
}

static jobject other_id_list(JNIEnv *env, const sigil_sync_other_id *items, size_t count) {
    jobject list = (*env)->NewObject(env, g_array_list_class, g_array_list_ctor);
    if (!list) return NULL;
    for (size_t i = 0; i < count; i++) {
        jstring jid = jni_string(env, items[i].id);
        jobject item = jni_pending(env) ? NULL
                     : (*env)->NewObject(env, g_other_id_class, g_other_id_ctor, jid, (jint)items[i].saves);
        if (item) (*env)->CallBooleanMethod(env, list, g_array_list_add, item);
        if (jid) (*env)->DeleteLocalRef(env, jid);
        if (!item || (*env)->ExceptionCheck(env)) return NULL;
        (*env)->DeleteLocalRef(env, item);
    }
    return list;
}

/* The parameters every sync native takes after its unit, in the order Sigil.kt passes them. */
typedef struct {
    jstring root, layout, platform, content, title_id, raw_serial, save_id, profile, unit_name;
    jint features;
    jobjectArray platform_fields, opt_keys, opt_values, listing, game_ids, claimed, companion_ids;
    jbyteArray state;
    jboolean overwrite_local, repair, writes_parts;
    jobject access;
} sync_args;

/* A sync native's parameters as sync_args; every sync native names them alike. */
#define SYNC_ARGS                                                                                                  \
    {                                                                                                              \
        .root = jroot, .layout = jlayout, .platform = jplatform, .content = jcontent, .title_id = jtitle_id,        \
        .raw_serial = jraw_serial, .save_id = jsave_id, .profile = jprofile, .features = features,         \
        .platform_fields = jplatform_fields,                                                                       \
        .opt_keys = jopt_keys, .opt_values = jopt_values, .listing = jlisting, .game_ids = jgame_ids,              \
        .claimed = jclaimed, .companion_ids = jcompanion_ids,                                                      \
        .state = jstate, .overwrite_local = overwrite_local, .repair = repair,                                     \
        .writes_parts = writes_parts, .access = jaccess, .unit_name = junit_name                                   \
    }

/* A sync request and everything it borrows from Java; sync_finish releases it. */
typedef struct {
    access_ctx actx;
    const char *root, *profile, *layout, *platform, *content, *title_id, *raw_serial, *save_id, *unit_name;
    char *goodname;
    const char **keys, **values, **listing, **ids, **claimed, **claim_names;
    jsize key_count, value_count, listing_count, id_count, claimed_count, borrowed_count;
    jbyteArray jstate;
    jbyte *state;
    sigil_save_option *options;
    char (*claim_bytes)[SIGIL_CARD_NAME_MAX];
    borrowed_companion *borrowed;
    sigil_sync_companion *companions;
    bool valid;
    sigil_result result;
    sigil_sync_request req;
} sync_call;

/* Builds the request `a` describes into `c`, a SIGIL_SYNC_REQUEST_V5 whose write_from streams when
 * the access is a SigilStreamFileAccess, whose write_at writes a drive image's changed parts
 * alone when `a` asks for part writes (Sigil.restore allows that only with a SigilPartFileAccess),
 * and whose unit_name is the name the unit was stored under, or NULL.
 * Returns false with an exception thrown, and nothing borrowed, for a missing argument or class.
 * c->valid is false when the claimed names or the companions don't hold together. */
static bool sync_begin(JNIEnv *env, const sync_args *a, sync_call *c) {
    memset(c, 0, sizeof(*c));
    if (!a->root || !a->layout || !a->content || !a->access) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return false; }
    if (!load_access_class(env)) { throw_binding_broken(env, "SigilFileAccess"); return false; }
    if (a->writes_parts && !load_part_access_class(env)) {
        throw_binding_broken(env, "SigilPartFileAccess");
        return false;
    }

    c->root       = jni_utf8(env, a->root);
    c->profile    = a->profile ? jni_utf8(env, a->profile) : NULL;
    c->layout     = jni_utf8(env, a->layout);
    c->platform   = a->platform ? jni_utf8(env, a->platform) : NULL;
    c->content    = jni_utf8(env, a->content);
    c->title_id   = a->title_id ? jni_utf8(env, a->title_id) : NULL;
    c->raw_serial = a->raw_serial ? jni_utf8(env, a->raw_serial) : NULL;
    c->save_id    = a->save_id ? jni_utf8(env, a->save_id) : NULL;
    c->unit_name  = a->unit_name ? jni_utf8(env, a->unit_name) : NULL;

    c->keys    = borrow_strings(env, a->opt_keys, &c->key_count);
    c->values  = borrow_strings(env, a->opt_values, &c->value_count);
    c->listing = borrow_strings(env, a->listing, &c->listing_count);
    c->ids     = borrow_strings(env, a->game_ids, &c->id_count);
    c->claimed = borrow_strings(env, a->claimed, &c->claimed_count);
    c->jstate = a->state;
    c->state = a->state ? (*env)->GetByteArrayElements(env, a->state, NULL) : NULL;
    jsize state_len = c->state ? (*env)->GetArrayLength(env, a->state) : 0;

    size_t option_count = 0;
    if (c->keys && c->values && c->key_count == c->value_count && c->key_count > 0) {
        c->options = (sigil_save_option *)calloc((size_t)c->key_count, sizeof(*c->options));
        if (c->options) {
            for (jsize i = 0; i < c->key_count; i++) {
                c->options[i].key = c->keys[i];
                c->options[i].value = c->values[i];
            }
            option_count = (size_t)c->key_count;
        }
    }

    sigil_result *result = &c->result;
    result->struct_version = SIGIL_RESULT_V7;
    result->features = (uint32_t)a->features;
    result->platform = sigil_platform_from_slug(c->platform);
    if (c->title_id) strncpy(result->title_id, c->title_id, sizeof(result->title_id) - 1);
    if (c->raw_serial) strncpy(result->raw_serial, c->raw_serial, sizeof(result->raw_serial) - 1);
    if (c->save_id) strncpy(result->save_id, c->save_id, sizeof(result->save_id) - 1);
    c->goodname = copy_platform_fields(env, a->platform_fields, result);

    c->actx = access_for(env, a->access, a->root);
    sigil_sync_request *req = &c->req;
    req->struct_version = SIGIL_SYNC_REQUEST_V5;
    req->unit_name = c->unit_name;
    req->save.struct_version = SIGIL_SAVE_REQUEST_V1;
    req->save.layout = c->layout;
    req->save.platform = c->platform;
    req->save.content_path = c->content;
    req->save.result = result;
    req->save.features = (uint32_t)a->features;
    req->save.options = c->options;
    req->save.option_count = option_count;
    req->save.listing = c->listing;
    req->save.listing_count = (size_t)c->listing_count;
    req->save.open = open_member;
    req->save.open_ctx = &c->actx;
    req->save.root_path = c->root;
    req->save.profile = c->profile;
    req->save.n64_goodname = c->goodname;
    req->game_ids = c->ids;
    req->game_id_count = (size_t)c->id_count;

    c->claim_bytes = calloc((size_t)c->claimed_count + 1, SIGIL_CARD_NAME_MAX);
    c->claim_names = (const char **)calloc((size_t)c->claimed_count + 1, sizeof(char *));
    bool claims_valid = c->claim_bytes && c->claim_names;
    for (jsize i = 0; i < c->claimed_count && claims_valid; i++) {
        claims_valid = c->claimed[i] && sigil_save_name_unescape(c->claimed[i], c->claim_bytes[i], SIGIL_CARD_NAME_MAX);
        c->claim_names[i] = c->claim_bytes[i];
    }
    req->claimed = c->claim_names;
    req->claimed_count = (size_t)c->claimed_count;
    c->companions = borrow_companions(env, a->companion_ids, &c->borrowed, &c->borrowed_count);
    req->companions = c->companions;
    req->companion_count = c->companions ? (size_t)c->borrowed_count : 0;
    req->state = (const uint8_t *)c->state;
    req->state_len = (size_t)state_len;
    req->overwrite_local = a->overwrite_local ? 1 : 0;
    req->repair = a->repair ? 1 : 0;
    req->write = write_member;
    req->remove = remove_member;
    req->write_ctx = &c->actx;
    req->write_at = a->writes_parts ? write_member_at : NULL;
    req->write_from = c->actx.streams ? write_member_from : NULL;
    req->rename = c->actx.renames ? rename_member : NULL;
    req->make_dir = c->actx.makes_folders ? make_member_dir : NULL;
    c->valid = claims_valid && c->companions != NULL;
    return true;
}

/* The SigilSyncResult for `rc` and `r`, or NULL with an exception thrown. Frees `r` and everything
 * `c` borrowed. */
static jobject sync_finish(JNIEnv *env, sync_call *c, int rc, sigil_sync_result *r) {
    jobject out = NULL;
    bool binding_broken = false;
    if (rc == SIGIL_OK && r) {
        load_sync_result_class(env);
        binding_broken = !g_sync_result_class || !g_sync_result_ctor || !g_other_id_class
                      || !g_other_id_ctor || !alternate_class_ready();
        if (!binding_broken) {
            jstring jartifact = jni_string(env,r->artifact);
            jstring jhash     = jni_pending(env) ? NULL : jni_string(env,r->content_hash);
            jstring jidentity = jni_pending(env) ? NULL : jni_string(env,r->identity_hash);
            jbyteArray jdata  = jni_pending(env) || !r->data ? NULL : byte_array(env, r->data, r->len);
            jbyteArray jnew   = jni_pending(env) ? NULL : byte_array(env, r->state, r->state_len);
            jobject junowned  = jni_pending(env) ? NULL : name_list(env, r->unowned, r->unowned_count);
            jobject jother_ids = junowned ? other_id_list(env, r->other_ids, r->other_id_count) : NULL;
            jobject jprofiles = jother_ids ? profile_list(env, r->profiles, r->profile_count) : NULL;
            jstring jprofile_id = jprofiles ? jni_string(env,r->profile) : NULL;
            binding_broken = jother_ids && !jprofiles && !(*env)->ExceptionCheck(env);
            jobject jalternates = jprofile_id ? alternate_list(env, r->alternates, r->alternate_count) : NULL;
            jstring jmaker = jalternates ? jni_string(env, r->maker_profile) : NULL;
            if (jmaker) {
                out = (*env)->NewObject(env, g_sync_result_class, g_sync_result_ctor,
                                        jartifact, (jint)r->shape, jdata, jhash, jidentity,
                                        r->changed ? JNI_TRUE : JNI_FALSE, jnew,
                                        junowned, r->restore_again ? JNI_TRUE : JNI_FALSE, jother_ids,
                                        jprofiles, jprofile_id, jalternates,
                                        r->hardcore_marker ? JNI_TRUE : JNI_FALSE, (jint)r->unowned_changed,
                                        jmaker, (jlong)r->unit_size);
            }
        }
    }
    char problem[SIGIL_SAVE_PATH_MAX] = "";
    uint32_t blocks_short = 0;
    sigil_save_profile *profiles = NULL;
    size_t profile_count = 0;
    jbyteArray jfailed_state = NULL;
    if (rc != SIGIL_OK && r) {
        if (r->state && !jni_pending(env)) jfailed_state = byte_array(env, r->state, r->state_len);
        memcpy(problem, r->problem, sizeof(problem));
        problem[sizeof(problem) - 1] = '\0';
        blocks_short = r->blocks_short;
        profiles = r->profiles;
        profile_count = r->profile_count;
        r->profiles = NULL;
    }
    sigil_sync_result_free(r);
    access_done(&c->actx);
    release_companions(env, c->borrowed, c->borrowed_count);
    free(c->companions);
    free(c->options);
    if (c->state) (*env)->ReleaseByteArrayElements(env, c->jstate, c->state, JNI_ABORT);
    release_strings(c->keys, c->key_count);
    release_strings(c->values, c->value_count);
    release_strings(c->listing, c->listing_count);
    release_strings(c->ids, c->id_count);
    release_strings(c->claimed, c->claimed_count);
    free(c->claim_bytes);
    free(c->claim_names);
    jni_free(c->root);
    jni_free(c->profile);
    jni_free(c->layout);
    jni_free(c->platform);
    jni_free(c->content);
    jni_free(c->title_id);
    jni_free(c->raw_serial);
    jni_free(c->save_id);
    jni_free(c->unit_name);
    free(c->goodname);

    if (rc != SIGIL_OK) throw_sigil_problem(env, rc, problem, blocks_short, profiles, profile_count, jfailed_state);
    free(profiles);
    if (rc != SIGIL_OK) return NULL;
    if (binding_broken) throw_binding_broken(env, "SigilSyncResult or SigilProfile");
    else if (!out && !(*env)->ExceptionCheck(env)) throw_sigil(env, SIGIL_ERR_OOM);
    else if (!out) oom_as_sigil(env);
    return out;
}

JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeSync(JNIEnv *env, jclass clazz,
                                       jbyteArray junit, jstring jroot, jstring jlayout,
                                       jstring jplatform, jstring jcontent, jstring jtitle_id,
                                       jstring jraw_serial, jstring jsave_id, jint features, jobjectArray jplatform_fields,
                                       jobjectArray jopt_keys, jobjectArray jopt_values,
                                       jobjectArray jlisting, jobjectArray jgame_ids,
                                       jbyteArray jstate, jboolean overwrite_local,
                                       jobjectArray jclaimed, jobjectArray jcompanion_ids,
                                       jboolean repair, jstring jprofile,
                                       jboolean writes_parts, jobject jaccess, jstring junit_name) {
    (void)clazz;
    sync_args args = SYNC_ARGS;
    sync_call call;
    if (!sync_begin(env, &args, &call)) return NULL;
    jbyte *unit = junit ? (*env)->GetByteArrayElements(env, junit, NULL) : NULL;
    jsize unit_len = unit ? (*env)->GetArrayLength(env, junit) : 0;
    sigil_sync_result *r = NULL;
    int rc = !call.valid    ? SIGIL_ERR_INVALID_ARG
           : junit && !unit ? SIGIL_ERR_OOM
           : unit           ? sigil_restore(&call.req, (const uint8_t *)unit, (size_t)unit_len, &r)
                            : sigil_collect(&call.req, &r);
    if (unit) (*env)->ReleaseByteArrayElements(env, junit, unit, JNI_ABORT);
    return sync_finish(env, &call, rc, r);
}

/* sigil_collect_to with the unit written to the file at `junit_path`, created or emptied first and
 * synced before the call returns; a null path collects hashes alone. */
JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeCollectTo(JNIEnv *env, jclass clazz,
                                            jstring junit_path, jstring jroot, jstring jlayout,
                                            jstring jplatform, jstring jcontent, jstring jtitle_id,
                                            jstring jraw_serial, jstring jsave_id, jint features, jobjectArray jplatform_fields,
                                            jobjectArray jopt_keys, jobjectArray jopt_values,
                                            jobjectArray jlisting, jobjectArray jgame_ids,
                                            jbyteArray jstate, jboolean overwrite_local,
                                            jobjectArray jclaimed, jobjectArray jcompanion_ids,
                                            jboolean repair, jstring jprofile,
                                            jboolean writes_parts, jobject jaccess, jstring junit_name) {
    (void)clazz;
    sync_args args = SYNC_ARGS;
    sync_call call;
    if (!sync_begin(env, &args, &call)) return NULL;
    const char *unit_path = junit_path ? jni_utf8(env, junit_path) : NULL;
    bool path_lost = junit_path && !unit_path;
    int fd = unit_path ? open(unit_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666) : -1;
    jni_free(unit_path);
    sigil_unit_sink sink = { .struct_version = SIGIL_UNIT_SINK_V1, .write_at = unit_file_write_at, .ctx = &fd };
    sigil_sync_result *r = NULL;
    int rc = !call.valid           ? SIGIL_ERR_INVALID_ARG
           : path_lost             ? SIGIL_ERR_OOM
           : junit_path && fd < 0 ? SIGIL_ERR_IO
                                  : sigil_collect_to(&call.req, junit_path ? &sink : NULL, &r);
    if (fd >= 0) {
        if (rc == SIGIL_OK && fsync(fd) != 0) rc = SIGIL_ERR_IO;
        if (close(fd) != 0 && rc == SIGIL_OK) rc = SIGIL_ERR_IO;
    }
    return sync_finish(env, &call, rc, r);
}

/* sigil_restore_from with the unit read from the file at `junit_path`. */
JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeRestoreFrom(JNIEnv *env, jclass clazz,
                                              jstring junit_path, jstring jroot, jstring jlayout,
                                              jstring jplatform, jstring jcontent, jstring jtitle_id,
                                              jstring jraw_serial, jstring jsave_id, jint features, jobjectArray jplatform_fields,
                                              jobjectArray jopt_keys, jobjectArray jopt_values,
                                              jobjectArray jlisting, jobjectArray jgame_ids,
                                              jbyteArray jstate, jboolean overwrite_local,
                                              jobjectArray jclaimed, jobjectArray jcompanion_ids,
                                              jboolean repair, jstring jprofile,
                                              jboolean writes_parts, jobject jaccess, jstring junit_name) {
    (void)clazz;
    if (!junit_path) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return NULL; }
    sync_args args = SYNC_ARGS;
    sync_call call;
    if (!sync_begin(env, &args, &call)) return NULL;
    const char *unit_path = jni_utf8(env, junit_path);
    bool path_lost = !unit_path;
    sigil_io *unit = unit_path ? sigil_io_open_file(unit_path) : NULL;
    jni_free(unit_path);
    sigil_sync_result *r = NULL;
    int rc = !call.valid ? SIGIL_ERR_INVALID_ARG
           : path_lost   ? SIGIL_ERR_OOM
           : !unit       ? SIGIL_ERR_IO
                         : sigil_restore_from(&call.req, unit, &r);
    sigil_io_close(unit);
    return sync_finish(env, &call, rc, r);
}

JNIEXPORT jobjectArray JNICALL
Java_com_nendo_sigil_Sigil_nativeSaveBase(JNIEnv *env, jclass clazz, jstring jlayout, jstring jpath) {
    (void)clazz;
    jclass string_class = (*env)->FindClass(env, "java/lang/String");
    if (!jlayout || !jpath || !string_class) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return NULL; }
    const char *layout = jni_utf8(env, jlayout);
    const char *path = jni_utf8(env, jpath);
    char base[4096], profile[SIGIL_PROFILE_ID_MAX];
    int rc = sigil_save_base(layout, path, base, sizeof(base), profile, sizeof(profile));
    jni_free(layout);
    jni_free(path);
    if (rc != SIGIL_OK) { throw_sigil(env, rc); return NULL; }
    jobjectArray out = (*env)->NewObjectArray(env, 2, string_class, NULL);
    jstring jbase = jni_string(env,base);
    jstring jprofile = jni_string(env,profile);
    if (out) {
        (*env)->SetObjectArrayElement(env, out, 0, jbase);
        (*env)->SetObjectArrayElement(env, out, 1, jprofile);
    }
    (*env)->DeleteLocalRef(env, jbase);
    (*env)->DeleteLocalRef(env, jprofile);
    return out;
}

JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeListProfiles(JNIEnv *env, jclass clazz, jstring jlayout, jstring jroot,
                                               jobjectArray jlisting, jobject jaccess) {
    (void)clazz;
    if (!jlayout || !jroot || !jaccess) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return NULL; }
    if (!load_access_class(env)) { throw_binding_broken(env, "SigilFileAccess"); return NULL; }
    const char *layout = jni_utf8(env, jlayout);
    const char *root = jni_utf8(env, jroot);
    jsize listing_count = 0;
    const char **listing = borrow_strings(env, jlisting, &listing_count);

    access_ctx actx = access_for(env, jaccess, jroot);
    sigil_save_request req;
    memset(&req, 0, sizeof(req));
    req.struct_version = SIGIL_SAVE_REQUEST_V1;
    req.layout = layout;
    req.listing = listing;
    req.listing_count = (size_t)listing_count;
    req.root_path = root;
    req.open = open_member;
    req.open_ctx = &actx;
    sigil_save_profile *profiles = NULL;
    size_t count = 0;
    int rc = listing ? sigil_save_profiles(&req, &profiles, &count) : SIGIL_ERR_OOM;
    access_done(&actx);

    release_strings(listing, listing_count);
    jni_free(layout);
    jni_free(root);
    jobject out = rc == SIGIL_OK ? profile_list(env, profiles, count) : NULL;
    sigil_save_profiles_free(profiles);
    if (rc != SIGIL_OK) throw_sigil(env, rc);
    else if (!out && !(*env)->ExceptionCheck(env)) throw_binding_broken(env, "SigilProfile");
    return out;
}

/* The C save folder's listing of the real folder `jroot` for `jlayout`, as PosixFileAccess lists it. */
JNIEXPORT jobjectArray JNICALL
Java_com_nendo_sigil_Sigil_nativeListSaveRoot(JNIEnv *env, jclass clazz, jstring jroot, jstring jlayout) {
    (void)clazz;
    jclass string_class = (*env)->FindClass(env, "java/lang/String");
    if (!jroot || !jlayout || !string_class) { throw_sigil(env, SIGIL_ERR_INVALID_ARG); return NULL; }
    const char *root = jni_utf8(env, jroot);
    const char *layout = jni_utf8(env, jlayout);
    sigil_save_request req;
    memset(&req, 0, sizeof(req));
    req.struct_version = SIGIL_SAVE_REQUEST_V1;
    req.layout = layout;
    sigil_save_folder *folder = NULL;
    int rc = root && layout ? sigil_save_folder_open(root, &req, &folder) : SIGIL_ERR_OOM;
    jobjectArray out = rc == SIGIL_OK ? (*env)->NewObjectArray(env, (jsize)req.listing_count, string_class, NULL) : NULL;
    for (size_t i = 0; out && i < req.listing_count; i++) {
        jstring s = jni_string(env, req.listing[i]);
        if (!s) {
            (*env)->DeleteLocalRef(env, out);
            out = NULL;
            break;
        }
        (*env)->SetObjectArrayElement(env, out, (jsize)i, s);
        (*env)->DeleteLocalRef(env, s);
    }
    sigil_save_folder_free(folder);
    jni_free(root);
    jni_free(layout);
    if (rc != SIGIL_OK) throw_sigil(env, rc);
    else if (!out && !(*env)->ExceptionCheck(env)) throw_sigil(env, SIGIL_ERR_OOM);
    else if (!out) oom_as_sigil(env);
    return out;
}

/* An ArrayList of an option's values, or NULL with an exception pending. */
static jobject value_list(JNIEnv *env, const char (*items)[32], size_t count) {
    jobject list = (*env)->NewObject(env, g_list_class, g_list_ctor);
    for (size_t i = 0; list && i < count; i++) {
        jstring s = jni_string(env, items[i]);
        if (s) (*env)->CallBooleanMethod(env, list, g_list_add, s);
        (*env)->DeleteLocalRef(env, s);
        if (!s || (*env)->ExceptionCheck(env)) return NULL;
    }
    return list;
}

static jobject layout_option(JNIEnv *env, jclass cls, jmethodID ctor, const sigil_layout_option *o) {
    jstring jkey = jni_string(env, o->key);
    jobject jvalues = value_list(env, o->values, o->value_count);
    jstring jdefault = jni_string(env, o->default_value);
    jobject out = jkey && jvalues && jdefault ? (*env)->NewObject(env, cls, ctor, jkey, jvalues, jdefault) : NULL;
    (*env)->DeleteLocalRef(env, jkey);
    (*env)->DeleteLocalRef(env, jvalues);
    (*env)->DeleteLocalRef(env, jdefault);
    return out;
}

static jobject layout_object(JNIEnv *env, jclass cls, jmethodID ctor, jclass option_cls, jmethodID option_ctor,
                             const sigil_layout_info *info) {
    jobject joptions = (*env)->NewObject(env, g_list_class, g_list_ctor);
    for (size_t i = 0; joptions && i < info->option_count; i++) {
        jobject o = layout_option(env, option_cls, option_ctor, &info->options[i]);
        if (o) (*env)->CallBooleanMethod(env, joptions, g_list_add, o);
        (*env)->DeleteLocalRef(env, o);
        if (!o || (*env)->ExceptionCheck(env)) {
            (*env)->DeleteLocalRef(env, joptions);
            return NULL;
        }
    }
    jstring jid = jni_string(env, info->id);
    jstring jplatform = jni_string(env, info->platform);
    jstring jregion = jni_string(env, info->region_option);
    jobject out = joptions && jid && jplatform && jregion
        ? (*env)->NewObject(env, cls, ctor, jid, jplatform, joptions, jregion, (jboolean)(info->profiles != 0),
                            (jboolean)(info->needs_existing != 0))
        : NULL;
    (*env)->DeleteLocalRef(env, joptions);
    (*env)->DeleteLocalRef(env, jid);
    (*env)->DeleteLocalRef(env, jplatform);
    (*env)->DeleteLocalRef(env, jregion);
    return out;
}

JNIEXPORT jobject JNICALL
Java_com_nendo_sigil_Sigil_nativeLayouts(JNIEnv *env, jclass clazz, jstring jplatform) {
    (void)clazz;
    load_profile_classes(env);
    jclass cls = find_class(env, "com/nendo/sigil/SigilLayout");
    jclass option_cls = find_class(env, "com/nendo/sigil/SigilLayoutOption");
    /* SigilLayout(id, platform, options, regionOption, profiles, needsExisting) */
    jmethodID ctor = cls ? find_method(env, cls, "<init>",
        "(Ljava/lang/String;Ljava/lang/String;Ljava/util/List;Ljava/lang/String;ZZ)V") : NULL;
    /* SigilLayoutOption(key, values, default) */
    jmethodID option_ctor = option_cls ? find_method(env, option_cls, "<init>",
        "(Ljava/lang/String;Ljava/util/List;Ljava/lang/String;)V") : NULL;
    if (!profile_classes_ready() || !ctor || !option_ctor) {
        throw_binding_broken(env, "SigilLayout");
        return NULL;
    }
    const char *platform = jplatform ? jni_utf8(env, jplatform) : NULL;
    sigil_layout_info *info = NULL;
    size_t count = 0;
    int rc = sigil_layouts(platform, &info, &count);
    jni_free(platform);
    if (rc != SIGIL_OK) {
        throw_sigil(env, rc);
        return NULL;
    }
    jobject list = (*env)->NewObject(env, g_list_class, g_list_ctor);
    for (size_t i = 0; list && i < count; i++) {
        jobject layout = layout_object(env, cls, ctor, option_cls, option_ctor, &info[i]);
        if (layout) (*env)->CallBooleanMethod(env, list, g_list_add, layout);
        (*env)->DeleteLocalRef(env, layout);
        if (!layout || (*env)->ExceptionCheck(env)) {
            (*env)->DeleteLocalRef(env, list);
            list = NULL;
        }
    }
    sigil_layouts_free(info);
    return list;
}

JNIEXPORT jstring JNICALL
Java_com_nendo_sigil_Sigil_nativeLayoutTop(JNIEnv *env, jclass clazz, jstring jlayout) {
    (void)clazz;
    if (!jlayout) return NULL;
    const char *layout = jni_utf8(env, jlayout);
    const char *top = sigil_save_layout_top(layout);
    jni_free(layout);
    return top ? jni_string(env,top) : NULL;
}

JNIEXPORT jobjectArray JNICALL
Java_com_nendo_sigil_Sigil_nativeLayoutSubdirs(JNIEnv *env, jclass clazz, jstring jlayout) {
    (void)clazz;
    jclass string_class = (*env)->FindClass(env, "java/lang/String");
    if (!jlayout || !string_class) return (*env)->NewObjectArray(env, 0, string_class, NULL);

    const char *layout = jni_utf8(env, jlayout);
    const char *subdirs[16];
    size_t count = sigil_save_layout_subdirs(layout, subdirs, 16);
    jni_free(layout);

    jobjectArray out = (*env)->NewObjectArray(env, (jsize)count, string_class, NULL);
    for (size_t i = 0; i < count; i++) {
        jstring s = jni_string(env,subdirs[i]);
        (*env)->SetObjectArrayElement(env, out, (jsize)i, s);
        (*env)->DeleteLocalRef(env, s);
    }
    return out;
}
