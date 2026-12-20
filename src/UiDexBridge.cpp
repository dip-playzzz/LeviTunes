#include "UiDexBridge.hpp"
#include "JniBridge.hpp"
#include "UiDex.inc"   // generated: kUiDex / kUiDexSize

static constexpr const char* LogTag = "LeviTunes";

namespace uidex {
namespace {

jni::JClass gBridge{};
jni::JMethodId gInstall{};
jni::JMethodId gShow{};
jni::JMethodId gHide{};
jni::JMethodId gSetRows{};
jni::JMethodId gUpdate{};
jni::JMethodId gToast{};
jni::JMethodId gTakeAction{};
bool gReady{};

bool step(jni::Env* env, const char* what, const void* value) {
    if (value && !jni::checkAndClearException(env, what)) return true;
    levi_log(LOG_ERROR_VALUE, LogTag, "ui dex: %s failed", what);
    jni::checkAndClearException(env, what);
    return false;
}

} // namespace

bool isReady() { return gReady; }

bool init() {
    if (gReady) return true;
    if (kUiDexSize < 64) {
        levi_log(LOG_WARN_VALUE, LogTag, "ui dex: no embedded dex (build step skipped)");
        return false;
    }
    jni::Vm* vm = jni::javaVm();
    if (!vm) return false;
    jni::EnvScope scope(vm);
    jni::Env* env = scope.get();
    if (!env) return false;

    jni::JClass activityThread = jni::findClass(env, "android/app/ActivityThread");
    if (!step(env, "find ActivityThread", activityThread)) return false;
    jni::JMethodId currentApplication = jni::getStaticMethodId(
        env, activityThread, "currentApplication", "()Landroid/app/Application;");
    if (!step(env, "find currentApplication", currentApplication)) return false;
    jni::JObject application = jni::callStaticObjectMethodA(env, activityThread, currentApplication, nullptr);
    if (!step(env, "currentApplication", application)) return false;

    jni::JClass applicationClass = jni::getObjectClass(env, application);
    jni::JMethodId getClassLoader = jni::getMethodId(env, applicationClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
    if (!step(env, "find getClassLoader", getClassLoader)) return false;
    jni::JObject parent = jni::callObjectMethodA(env, application, getClassLoader, nullptr);
    if (!step(env, "getClassLoader", parent)) return false;

    jni::JByteArray bytes = jni::newByteArray(env, static_cast<jni::JSize>(kUiDexSize));
    if (!step(env, "allocate dex array", bytes)) return false;
    jni::setByteArrayRegion(env, bytes, 0, static_cast<jni::JSize>(kUiDexSize),
                            reinterpret_cast<const jni::JByte*>(kUiDex));
    jni::JClass bufferClass = jni::findClass(env, "java/nio/ByteBuffer");
    if (!step(env, "find ByteBuffer", bufferClass)) return false;
    jni::JMethodId wrap = jni::getStaticMethodId(env, bufferClass, "wrap", "([B)Ljava/nio/ByteBuffer;");
    if (!step(env, "find ByteBuffer.wrap", wrap)) return false;
    jni::JValue wrapArg{}; wrapArg.l = bytes;
    jni::JObject buffer = jni::callStaticObjectMethodA(env, bufferClass, wrap, &wrapArg);
    if (!step(env, "ByteBuffer.wrap", buffer)) return false;

    jni::JClass loaderClass = jni::findClass(env, "dalvik/system/InMemoryDexClassLoader");
    if (!step(env, "find InMemoryDexClassLoader", loaderClass)) return false;
    jni::JMethodId loaderCtor = jni::getMethodId(env, loaderClass, "<init>", "(Ljava/nio/ByteBuffer;Ljava/lang/ClassLoader;)V");
    if (!step(env, "find InMemoryDexClassLoader.<init>", loaderCtor)) return false;
    jni::JValue loaderArgs[2]{}; loaderArgs[0].l = buffer; loaderArgs[1].l = parent;
    jni::JObject loader = jni::newObjectA(env, loaderClass, loaderCtor, loaderArgs);
    if (!step(env, "create InMemoryDexClassLoader", loader)) return false;

    jni::JClass classLoaderClass = jni::findClass(env, "java/lang/ClassLoader");
    jni::JMethodId loadClass = jni::getMethodId(env, classLoaderClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    if (!step(env, "find ClassLoader.loadClass", loadClass)) return false;
    jni::JString className = jni::newStringUtf(env, "com.levitunes.ui.UiBridge");
    jni::JValue nameArg{}; nameArg.l = className;
    jni::JObject bridge = jni::callObjectMethodA(env, loader, loadClass, &nameArg);
    if (!step(env, "load ui class", bridge)) return false;
    jni::JClass bridgeGlobal = static_cast<jni::JClass>(jni::newGlobalRef(env, bridge));
    if (!step(env, "pin ui class", bridgeGlobal)) return false;

    gInstall = jni::getStaticMethodId(env, bridgeGlobal, "install", "(Landroid/app/Application;)V");
    gShow = jni::getStaticMethodId(env, bridgeGlobal, "show", "()V");
    gHide = jni::getStaticMethodId(env, bridgeGlobal, "hide", "()V");
    gSetRows = jni::getStaticMethodId(env, bridgeGlobal, "setRows", "(Ljava/lang/String;)V");
    gUpdate = jni::getStaticMethodId(env, bridgeGlobal, "update", "(Ljava/lang/String;)V");
    gToast = jni::getStaticMethodId(env, bridgeGlobal, "toast", "(Ljava/lang/String;)V");
    gTakeAction = jni::getStaticMethodId(env, bridgeGlobal, "takeAction", "()Ljava/lang/String;");
    if (!step(env, "find ui methods", (gInstall && gShow && gHide && gSetRows && gUpdate && gToast && gTakeAction) ? (const void*)gInstall : nullptr))
        return false;

    jni::JValue installArg{}; installArg.l = application;
    jni::callStaticVoidMethodA(env, bridgeGlobal, gInstall, &installArg);
    if (jni::checkAndClearException(env, "install ui")) return false;

    gBridge = bridgeGlobal;
    gReady = true;
    levi_log(LOG_INFO_VALUE, LogTag, "ui dex: embedded Android View UI ready");
    return true;
}

void show() {
    if (!gReady) return; jni::Vm* vm = jni::javaVm(); if (!vm) return; jni::EnvScope s(vm); jni::Env* e = s.get(); if (!e) return;
    jni::callStaticVoidMethodA(e, gBridge, gShow, nullptr); jni::checkAndClearException(e, "ui show");
}
void hide() {
    if (!gReady) return; jni::Vm* vm = jni::javaVm(); if (!vm) return; jni::EnvScope s(vm); jni::Env* e = s.get(); if (!e) return;
    jni::callStaticVoidMethodA(e, gBridge, gHide, nullptr); jni::checkAndClearException(e, "ui hide");
}
void update(const char* jsonState) {
    if (!gReady) return; jni::Vm* vm = jni::javaVm(); if (!vm) return; jni::EnvScope s(vm); jni::Env* e = s.get(); if (!e) return;
    jni::JString js = jni::newStringUtf(e, jsonState ? jsonState : "{}");
    jni::JValue arg{}; arg.l = js;
    jni::callStaticVoidMethodA(e, gBridge, gUpdate, &arg); jni::checkAndClearException(e, "ui update");
    jni::deleteLocalRef(e, js);
}
void toast(const char* message) {
    if (!gReady) return; jni::Vm* vm = jni::javaVm(); if (!vm) return; jni::EnvScope s(vm); jni::Env* e = s.get(); if (!e) return;
    jni::JString js = jni::newStringUtf(e, message ? message : "");
    jni::JValue arg{}; arg.l = js;
    jni::callStaticVoidMethodA(e, gBridge, gToast, &arg); jni::checkAndClearException(e, "ui toast");
    jni::deleteLocalRef(e, js);
}
void setRows(const char* jsonRows) {
    if (!gReady) return; jni::Vm* vm = jni::javaVm(); if (!vm) return; jni::EnvScope s(vm); jni::Env* e = s.get(); if (!e) return;
    jni::JString js = jni::newStringUtf(e, jsonRows ? jsonRows : "[]");
    jni::JValue arg{}; arg.l = js;
    jni::callStaticVoidMethodA(e, gBridge, gSetRows, &arg); jni::checkAndClearException(e, "ui setRows");
    jni::deleteLocalRef(e, js);
}

bool pollAction(char* action, usize actionCap, char* arg, usize argCap) {
    if (action && actionCap) action[0] = 0;
    if (arg && argCap) arg[0] = 0;
    if (!gReady) return false;
    jni::Vm* vm = jni::javaVm(); if (!vm) return false; jni::EnvScope s(vm); jni::Env* e = s.get(); if (!e) return false;
    jni::JObject str = jni::callStaticObjectMethodA(e, gBridge, gTakeAction, nullptr);
    if (jni::checkAndClearException(e, "ui takeAction") || !str) return false;
    const char* raw = jni::getStringUtfChars(e, reinterpret_cast<jni::JString>(str), nullptr);
    if (!raw) { jni::deleteLocalRef(e, str); return false; }
    // format: action\narg
    const char* nl = raw;
    while (*nl && *nl != '\n') ++nl;
    usize aLen = static_cast<usize>(nl - raw);
    if (action && actionCap) { if (aLen >= actionCap) aLen = actionCap - 1; memcpy(action, raw, aLen); action[aLen] = 0; }
    if (*nl == '\n') {
        const char* av = nl + 1;
        if (arg && argCap) { copyString(arg, argCap, av); }
    }
    jni::releaseStringUtfChars(e, reinterpret_cast<jni::JString>(str), raw);
    jni::deleteLocalRef(e, str);
    return action && action[0] != 0;
}

} // namespace uidex
