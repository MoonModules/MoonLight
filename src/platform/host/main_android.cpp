/// The Android app's entry: the two JNI calls the app's service makes, the counterpart of main_host.cpp's main().
///
/// The firmware is the host's, unchanged; this file gives it a data folder, a log, and a way to stop.

#include <android/log.h>
#include <jni.h>
#include <unistd.h>

#include "host_mdns.h"           // setHostMdns: Android's NsdManager as the platform's mDNS
#include "host_update.h"         // setHostInstaller: Android's PackageInstaller as the program's own update
#include "main.h"                // mm_main
#include "platform/platform.h"   // fsSetRoot

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

namespace {

std::atomic<bool> running{true};   // the service thread clears it, the program thread reads it; once per process, so a stop before the start holds

// stdout and stderr into logcat, a line at a time under the tag MoonLight, since an app has no terminal: what a host prints there, `adb logcat -s MoonLight` shows.
void logToLogcat() {
    static int fds[2] = {-1, -1};
    if (fds[0] >= 0 || ::pipe(fds) != 0) return;   // once per process
    ::dup2(fds[1], STDOUT_FILENO);
    ::dup2(fds[1], STDERR_FILENO);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    std::thread([] {
        char buf[512];
        std::string line;
        ssize_t n;
        while ((n = ::read(fds[0], buf, sizeof(buf))) > 0) {
            for (ssize_t i = 0; i < n; i++) {
                if (buf[i] != '\n') { line += buf[i]; continue; }
                __android_log_write(ANDROID_LOG_INFO, "MoonLight", line.c_str());
                line.clear();
            }
        }
    }).detach();
}

// The app's mDNS, the Kotlin object Mdns over NsdManager, reached from whichever thread the firmware calls on.
JavaVM* vm_ = nullptr;
jclass mdnsClass_ = nullptr;
jmethodID mdnsBegin_ = nullptr, mdnsAdvertise_ = nullptr, mdnsWithdraw_ = nullptr, mdnsEnd_ = nullptr, mdnsError_ = nullptr;

// A thread this file attached detaches as it ends, since the runtime aborts one that exits attached.
struct AttachedThread {
    bool attached = false;
    ~AttachedThread() { if (attached) vm_->DetachCurrentThread(); }
};

JNIEnv* threadEnv() {
    thread_local AttachedThread guard;
    JNIEnv* env = nullptr;
    if (vm_->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED) {
        vm_->AttachCurrentThread(&env, nullptr);
        guard.attached = true;
    }
    return env;
}

// Whether the call into Kotlin threw: the exception is logged and cleared, since one left pending aborts the process at the next JNI call.
bool threw(JNIEnv* env) {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionDescribe();
    env->ExceptionClear();
    return true;
}

std::atomic<bool> beginThrew_{false};   // the last Mdns.begin threw, which nsdError names

bool nsdBegin(const char* deviceName) {
    JNIEnv* env = threadEnv();
    jstring name = env->NewStringUTF(deviceName);
    env->CallStaticVoidMethod(mdnsClass_, mdnsBegin_, name);
    env->DeleteLocalRef(name);
    beginThrew_ = threw(env);
    return !beginThrew_;   // false shows on the Network card with nsdError's reason, as a board's failed mDNS does
}

void nsdAdvertise(const char* type, const char* proto, uint16_t port, const char* txt) {
    JNIEnv* env = threadEnv();
    jstring t = env->NewStringUTF(type);
    jstring p = env->NewStringUTF(proto);
    jstring x = env->NewStringUTF(txt);
    env->CallStaticVoidMethod(mdnsClass_, mdnsAdvertise_, t, p, static_cast<jint>(port), x);
    env->DeleteLocalRef(t);
    env->DeleteLocalRef(p);
    env->DeleteLocalRef(x);
    threw(env);
}

void nsdWithdraw(const char* type, const char* proto) {
    JNIEnv* env = threadEnv();
    jstring t = env->NewStringUTF(type);
    jstring p = env->NewStringUTF(proto);
    env->CallStaticVoidMethod(mdnsClass_, mdnsWithdraw_, t, p);
    env->DeleteLocalRef(t);
    env->DeleteLocalRef(p);
    threw(env);
}

void nsdEnd() {
    JNIEnv* env = threadEnv();
    env->CallStaticVoidMethod(mdnsClass_, mdnsEnd_);
    threw(env);
}

// What NsdManager refused since the last begin, which NetworkModule shows on the card and retries with backoff; copied per calling thread, as the platform's error lives past the call.
const char* nsdError() {
    if (beginThrew_) return "the app's mDNS did not start";
    thread_local char why[96];
    JNIEnv* env = threadEnv();
    auto refused = static_cast<jstring>(env->CallStaticObjectMethod(mdnsClass_, mdnsError_));
    if (threw(env) || !refused) return "";
    const char* text = env->GetStringUTFChars(refused, nullptr);   // null when the VM is out of memory
    std::snprintf(why, sizeof(why), "%s", text ? text : "");
    if (text) env->ReleaseStringUTFChars(refused, text);
    env->DeleteLocalRef(refused);
    return why;
}

// The app's installer, the Kotlin object Updater over PackageInstaller.
jclass updaterClass_ = nullptr;
jmethodID updaterInstall_ = nullptr;

bool installPackage(const char* path, char* status, size_t statusLen) {
    JNIEnv* env = threadEnv();
    jstring p = env->NewStringUTF(path);
    auto failure = static_cast<jstring>(env->CallStaticObjectMethod(updaterClass_, updaterInstall_, p));
    env->DeleteLocalRef(p);
    if (threw(env)) { std::snprintf(status, statusLen, "error: the installer failed"); return false; }
    if (!failure) return true;
    const char* why = env->GetStringUTFChars(failure, nullptr);   // null when the VM is out of memory
    std::snprintf(status, statusLen, "error: %s", why ? why : "the installer failed");
    if (why) env->ReleaseStringUTFChars(failure, why);
    env->DeleteLocalRef(failure);
    return false;
}

// Lend the app's installer, found on the app's thread as Mdns is.
void lendInstaller(JNIEnv* env) {
    jclass local = env->FindClass("org/moonmodules/moonlight/Updater");
    if (!local) { env->ExceptionClear(); return; }
    updaterClass_ = static_cast<jclass>(env->NewGlobalRef(local));
    env->DeleteLocalRef(local);
    updaterInstall_ = env->GetStaticMethodID(updaterClass_, "install", "(Ljava/lang/String;)Ljava/lang/String;");
    if (!updaterInstall_) { env->ExceptionClear(); return; }
    mm::platform::setHostInstaller(installPackage);
}

// Find the Kotlin object on the app's thread, whose class loader knows it, and lend it to the platform.
void lendMdns(JNIEnv* env) {
    env->GetJavaVM(&vm_);
    jclass local = env->FindClass("org/moonmodules/moonlight/Mdns");
    if (!local) { env->ExceptionClear(); return; }
    mdnsClass_ = static_cast<jclass>(env->NewGlobalRef(local));
    env->DeleteLocalRef(local);
    mdnsBegin_ = env->GetStaticMethodID(mdnsClass_, "begin", "(Ljava/lang/String;)V");
    mdnsAdvertise_ = env->GetStaticMethodID(mdnsClass_, "advertise", "(Ljava/lang/String;Ljava/lang/String;ILjava/lang/String;)V");
    mdnsWithdraw_ = env->GetStaticMethodID(mdnsClass_, "withdraw", "(Ljava/lang/String;Ljava/lang/String;)V");
    mdnsEnd_ = env->GetStaticMethodID(mdnsClass_, "end", "()V");
    mdnsError_ = env->GetStaticMethodID(mdnsClass_, "error", "()Ljava/lang/String;");
    if (!mdnsBegin_ || !mdnsAdvertise_ || !mdnsWithdraw_ || !mdnsEnd_ || !mdnsError_) { env->ExceptionClear(); return; }
    mm::platform::setHostMdns({nsdBegin, nsdAdvertise, nsdWithdraw, nsdEnd, nullptr, nsdError});   // no hostName: Android keeps its own
}

}  // namespace

/// Run MoonLight until stop(): the service calls it on a thread of its own, with the app's files folder as the data folder.
extern "C" JNIEXPORT void JNICALL Java_org_moonmodules_moonlight_MoonLightService_run(JNIEnv* env, jclass, jstring dataDir, jint httpPort) {
    const char* dir = env->GetStringUTFChars(dataDir, nullptr);
    // The data folder is decided when the library loads, before this call, so it is set here: MoonLight/ in the app's files, as Linux keeps it in ~/.local/share/MoonLight.
    const std::filesystem::path root = std::filesystem::path(dir) / "MoonLight";
    std::filesystem::create_directories(root);
    mm::platform::fsSetRoot(root.c_str());
    ::setenv("HOME", dir, 1);   // a home for anything else that asks
    env->ReleaseStringUTFChars(dataDir, dir);
    logToLogcat();
    lendMdns(env);
    lendInstaller(env);
    mm_main(running, static_cast<uint16_t>(httpPort));
}

/// Ask run() to return: the loop ends at its next pass, as a host's Ctrl+C ends it.
extern "C" JNIEXPORT void JNICALL Java_org_moonmodules_moonlight_MoonLightService_stop(JNIEnv*, jclass) {
    running = false;
}
