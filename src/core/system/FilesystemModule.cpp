/// The persistence engine: writes control values to `/.config/*.json` and restores them on boot. Public surface and class layout live in FilesystemModule.h.
#include "core/util/format.h"   // formatTo: nonblocking formatting into a fixed buffer
#include "core/system/FilesystemModule.h"

#include "core/module/Control.h"
#include "core/util/JsonSink.h"   // the growable sink the save and the boot conversion write into
#include "core/util/JsonUtil.h"
#include "core/util/ModuleFactory.h"
#include "core/module/Scheduler.h"
#include "core/module/StateDocument.h"
#include "platform/platform_clock.h"   // millis
#include "platform/platform_heap.h"   // alloc, free
#include "platform/platform_fs.h"   // isSdPath, fsRemove, fsList

#include <cctype>   // tolower: a config path matched case aside
#include <cstdio>
#include <new>      // placement new: removeTree's heap DirLevel
#include <cstring>

namespace mm {

namespace {

/// One directory level, read out before it is acted on, since removing a file inside fsList's callback mutates the open walk, which LittleFS does not promise to survive.
struct DirLevel {
    static constexpr uint8_t kMax = 64;   ///< entries per level; a deeper listing is deleted in passes
    char names[kMax][40];
    bool isDir[kMax];
    uint8_t count = 0;
    bool truncated = false;
};

void collectEntry(const char* name, bool isDir, uint32_t, void* user) {
    auto* lvl = static_cast<DirLevel*>(user);
    if (lvl->count >= DirLevel::kMax) { lvl->truncated = true; return; }
    if (!name || std::strlen(name) >= sizeof(lvl->names[0])) return;
    std::snprintf(lvl->names[lvl->count], sizeof(lvl->names[0]), "%s", name);
    lvl->isDir[lvl->count] = isDir;
    lvl->count++;
}

// True for a mount's root, which removeTree refuses to wipe; counted in significant segments, as the filesystems skip repeated slashes and ".": "//" is the flash root, "/sd//" the card's.
bool isMountRoot(const char* path) {
    if (!path || path[0] != '/') return false;
    uint8_t segments = 0;
    bool firstIsSd = false;
    for (const char* p = path; *p;) {
        while (*p == '/') p++;
        const char* start = p;
        while (*p && *p != '/') p++;
        const size_t len = static_cast<size_t>(p - start);
        if (len == 0 || (len == 1 && *start == '.')) continue;
        if (++segments == 1) firstIsSd = len == 2 && start[0] == 's' && start[1] == 'd';
    }
    return segments == 0 || (segments == 1 && firstIsSd && platform::isSdPath("/sd"));   // the card's root only where "/sd" is the card
}

}  // namespace

// Depth-first, because a directory goes only once empty; `depth` bounds the recursion since a user shapes this tree on the render task.
bool FilesystemModule::removeTree(const char* path, uint8_t depth) {
    if (depth == 0 && isMountRoot(path)) return false;   // refuse to wipe an entire mount, flash or SD, before touching anything inside it
    if (depth > 8) return false;
    if (platform::fsRemove(path)) return true;   // a file, or an already-empty directory

    // The listing lives on the heap: a DirLevel is ~2.6 KB, users nest folders freely, and the main task has 12 KB of stack (CONFIG_ESP_MAIN_TASK_STACK_SIZE).
    auto* raw = platform::alloc(sizeof(DirLevel));
    if (!raw) return false;                      // no room to list: report failure, delete nothing
    // Placement new rather than assigning the two fields by hand: DirLevel already declares its defaults, and a copy here silently skips whatever member is added to it next.
    DirLevel* lvlp = new (raw) DirLevel;
    DirLevel& lvl = *lvlp;
    struct Freer { DirLevel* p; ~Freer() { p->~DirLevel(); platform::free(p); } } freer{lvlp};
    platform::fsList(path, &collectEntry, &lvl);
    if (lvl.count == 0) return false;            // not a directory, or unreadable: the failure stands

    bool ok = true;
    for (uint8_t i = 0; i < lvl.count; i++) {
        char child[192];
        // A truncated child path names a different file than the one listed, so a length at or past the buffer skips it.
        const int n = std::snprintf(child, sizeof(child), "%s/%s", path, lvl.names[i]);
        if (n < 0 || static_cast<size_t>(n) >= sizeof(child)) { ok = false; continue; }
        if (!removeTree(child, static_cast<uint8_t>(depth + 1))) ok = false;
    }
    // A level wider than kMax leaves entries behind, so the directory is still not empty. Report the failure rather than a false success: the caller can delete again to take the next batch.
    if (!ok || lvl.truncated) return false;
    return platform::fsRemove(path);
}

FilesystemModule::~FilesystemModule() {
    if (instance_ == this) instance_ = nullptr;
    platform::free(skippedStr_);
}

void FilesystemModule::setScheduler(Scheduler* s) {
    scheduler_ = s;
    instance_ = this;
    // Before the lifecycle's first phase: a module binding its controls may list its scripts, as Drivers lists its palettes.
    mountStorage();
    if (s) {
        s->setLoadAllHook(&loadAllHookTrampoline_);
        // Scheduler::setControl calls this after a mutation so a control set from anywhere (IR, WLED bridge, /api/control) schedules the same debounced save. noteDirty is a static. A plain function pointer suffices, no trampoline needed.
        s->setNoteDirtyHook(&FilesystemModule::noteDirty);
    }
}

bool FilesystemModule::mountStorage() {
    if (!mounted_) mounted_ = platform::fsMount() && platform::fsMkdir(CONFIG_DIR);
    return mounted_;
}

void FilesystemModule::setup() {
    // A failure names the directory and reports once here, because a failed save per module per change would bury the one fact that explains it.
    if (!mountStorage()) {
        std::printf("FilesystemModule: cannot use %s%s, persistence disabled\n",
                    platform::fsRootPath(), CONFIG_DIR);
        return;
    }
    std::printf("FilesystemModule: mounted, %zu / %zu bytes used\n",
                platform::filesystemUsed(), platform::filesystemTotal());
}

// No controls and no card: FileManagerModule shows the "last saved" status via lastSavedStr() and the filesystem-usage gauge.

void FilesystemModule::tick1s() MM_NONBLOCKING {
    if (!mounted_ || !scheduler_) return;
    updateLastSavedStr();
    if (!dirtyPending_) return;
    const uint32_t now = platform::millis();
    // Either saves: the debounce coalesces a burst of edits, and the ceiling bounds the wait because a control driven at 50 Hz never goes quiet.
    if (now - lastDirtyMs_ < DEBOUNCE_MS && now - firstDirtyMs_ < MAX_DEFER_MS) return;
    flush();
}

// Refresh the "lastSaved" display string, "never" before the first save, otherwise how long ago the last successful write happened.
void FilesystemModule::updateLastSavedStr() {
    if (!everSaved_) {
        mm::formatTo(lastSaveStr_, sizeof(lastSaveStr_), "never");
        return;
    }
    uint32_t agoSec = (platform::millis() - lastSaveMs_) / 1000;
    if (agoSec < 60) {
        mm::formatTo(lastSaveStr_, sizeof(lastSaveStr_), "%us ago",
                      static_cast<unsigned>(agoSec));
    } else if (agoSec < 3600) {
        mm::formatTo(lastSaveStr_, sizeof(lastSaveStr_), "%um ago",
                      static_cast<unsigned>(agoSec / 60));
    } else {
        mm::formatTo(lastSaveStr_, sizeof(lastSaveStr_), "%uh ago",
                      static_cast<unsigned>(agoSec / 3600));
    }
}

void FilesystemModule::flush() {
    if (!mounted_ || !scheduler_) return;
    bool allSaved = true;
    for (uint8_t i = 0; i < scheduler_->moduleCount(); i++) {
        MoonModule* m = scheduler_->module(i);
        if (!m || m == this) continue;
        if (subtreeDirty(m)) {
            // Only clear the dirty flag when the write actually succeeded, otherwise a failed write would silently drop the pending change.
            if (saveSubtree(m)) {
                clearSubtreeDirty(m);
                lastSaveMs_ = platform::millis();
                everSaved_ = true;
            } else {
                allSaved = false;
            }
        }
    }
    // Keep dirtyPending_ set if anything failed, so tick1s retries.
    dirtyPending_ = !allSaved;
}

void FilesystemModule::flushPending() {
    if (instance_) instance_->flush();
}

void FilesystemModule::noteDirty() {
    if (!instance_) return;
    const uint32_t now = platform::millis();
    // The FIRST mark of a pending save starts the ceiling clock; later marks only move the debounce. Stamping both on every mark is what let a continuous writer defer the save forever.
    if (!instance_->dirtyPending_) instance_->firstDirtyMs_ = now;
    instance_->lastDirtyMs_ = now;
    instance_->dirtyPending_ = true;
}

// ---- Scheduler hook trampoline (C-style for typedef compatibility) ----
void FilesystemModule::loadAllHookTrampoline_(Scheduler* s) {
    if (instance_) instance_->loadAll(s);
}

void FilesystemModule::loadAll(Scheduler* s) {
    if (!mountStorage()) return;   // setup() reports it
    for (uint8_t i = 0; i < s->moduleCount(); i++) {
        MoonModule* m = s->module(i);
        if (!m || m == this) continue;
        loadSubtree(*s, m);
    }
}

// ---- Load ----

// No fixed ceiling, so a large saved config loads in full, mirroring the streaming save (saveSubtree).
char* FilesystemModule::readWholeFile(const char* path) {
    const int64_t size = platform::fsSize(path);
    if (size <= 0) return nullptr;
    char* buf = static_cast<char*>(platform::alloc(static_cast<size_t>(size) + 1));
    if (!buf) { std::printf("FilesystemModule: out of memory loading %s (%lld bytes)\n", path, static_cast<long long>(size)); return nullptr; }
    const int n = platform::fsRead(path, buf, static_cast<size_t>(size) + 1);
    if (n <= 0) { platform::free(buf); return nullptr; }
    buf[n] = '\0';                       // parsed as a C-string
    return buf;
}


// The file is the module's state document, applied as boot's load: what this build cannot place is skipped and logged.
void FilesystemModule::loadSubtree(Scheduler& s, MoonModule* m) {
    char path[MAX_PATH];
    if (!pathFor(m, path, sizeof(path))) return;
    char* buf = readWholeFile(path);
    if (!buf) return;
    // Temporary, see MIGRATING: a file in the flat format of builds before 2026-10-08 is read as the document it describes, and saved as one.
    JsonSink converted;
    const bool flat = flatToStateDocument(buf, *m, converted);
    const StateDocumentResult r = applyStateDocument(s, flat ? converted.data() : buf, StateSource::Boot);
    if (!r.ok) std::printf("FilesystemModule: %s not loaded: %s\n", path, r.error);
    // The board leaves migration to MIGRATING: the first module it drops is named until the next boot, and the entry says per release whether its settings are worth a backup, which only the file before the next save holds. Allocated only then.
    constexpr size_t kSkippedLen = 192;   // the 64-byte path, the reason and the hint
    // The first skip is the one named, so a message that found no memory leaves the warning out rather than naming a later module.
    if (r.skipped && !skipSeen_) {
        skipSeen_ = true;
        skippedStr_ = static_cast<char*>(platform::alloc(kSkippedLen));
        if (skippedStr_) std::snprintf(skippedStr_, kSkippedLen, "%s skipped at boot: %s; MIGRATING says what to do, before anything is saved", r.where, r.error);
    }
    if (flat && r.ok) std::printf("FilesystemModule: %s converted to a state document\n", path);
    // After the apply, so the children it created are there to name their passwords: a file from before sealing, or typed by hand, holds them sealed from here on; a seal that fails saves the module, which retries it.
    const bool sealFailed = sealWrittenConfig(path) == SealOutcome::Failed;
    // A converted file is saved again, as a state document.
    if ((flat || sealFailed) && r.ok) {
        m->markDirty();
        noteDirty();
    }
    platform::free(buf);
}

// Whether `a` and `b` hold the same `n` characters, case aside.
static bool sameAnyCase(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    return true;
}

// The type name in "/.config/<Type>.json", one level deep and case aside: its length, `type` pointing at it; 0 for any other path.
static size_t configTypeIn(const char* path, const char*& type) {
    constexpr size_t kPrefixLen = 9, kExtLen = 5;   // "/.config/", ".json"
    const size_t len = std::strlen(path);
    if (len <= kPrefixLen + kExtLen || !sameAnyCase(path, "/.config/", kPrefixLen) || !sameAnyCase(path + len - kExtLen, ".json", kExtLen)) return 0;
    type = path + kPrefixLen;
    const size_t typeLen = len - kPrefixLen - kExtLen;
    return std::memchr(type, '/', typeLen) ? 0 : typeLen;   // one level: presets/ etc. skip
}

// Case aside, since a computer's filesystem may resolve another case to the same file, which is sealed too.
int FilesystemModule::typeIndexForConfigPath(const char* path) {
    const char* type = nullptr;
    const size_t typeLen = scheduler_ && path ? configTypeIn(path, type) : 0;
    for (uint8_t i = 0; typeLen && i < scheduler_->moduleCount(); i++) {
        MoonModule* m = scheduler_->module(i);
        // m != this: the engine itself has no controls and persists no file, same exclusion the flush loop makes.
        if (m && m != this && std::strlen(m->typeName()) == typeLen && sameAnyCase(m->typeName(), type, typeLen)) return i;
    }
    return -1;   // no module of this type (a foreign file named like one): leave the tree alone
}

int FilesystemModule::moduleIndexForConfigPath(const char* path) {
    const int i = typeIndexForConfigPath(path);
    if (i < 0) return -1;
    MoonModule* m = scheduler_->module(static_cast<uint8_t>(i));
    char exact[MAX_PATH];   // only the spelling the boot load reads applies live
    if (!pathFor(m, exact, sizeof(exact)) || std::strcmp(exact, path) != 0) return -1;
    return m->appliesConfigLive() ? i : -1;   // opted out: the file applies at next boot
}

// What one pass over a file sealed: anything, and any value it failed to seal.
struct SealTally {
    bool changed = false;
    bool failed = false;
    void add(SealOutcome o) { changed |= o == SealOutcome::Sealed; failed |= o == SealOutcome::Failed; }
};

static void sealObject(json::JsonDoc& doc, const json::JsonNode* node, MoonModule& m, SealTally& tally);

// The control of `m` named `key`, or null.
static const ControlDescriptor* controlOf(MoonModule& m, const char* key) {
    for (uint8_t i = 0; i < m.controls().count(); i++)
        if (std::strcmp(m.controls()[i].name, key) == 0) return &m.controls()[i];
    return nullptr;
}

// The child of `m` named `name`, or null.
static MoonModule* childNamed(MoonModule& m, const char* name) {
    for (uint8_t i = 0; i < m.childCount(); i++)
        if (m.child(i) && std::strcmp(m.child(i)->name(), name) == 0) return m.child(i);
    return nullptr;
}

// A secret-holding list's rows, each sealed by the list, which knows its rows' slots.
static void sealRows(json::JsonDoc& doc, const json::JsonNode* arr, const ListSource& list, SealTally& tally) {
    for (int r = arr->firstChild; list.listHoldsSecrets() && r >= 0; r = doc.nodes[r].next) tally.add(list.sealSavedRow(doc, &doc.nodes[r]));
}

// One member of module `m`'s object: a Password control's plain value, a list's rows, or a child module's object.
static void sealMember(json::JsonDoc& doc, const json::JsonNode* v, MoonModule& m, SealTally& tally) {
    const ControlDescriptor* c = controlOf(m, v->key);
    if (c && c->type == ControlType::Password) {
        if (v->type == json::JsonType::String) tally.add(sealSecretNode(doc, v, c->name));
        return;
    }
    if (c && c->type == ControlType::List) {
        if (v->type == json::JsonType::Array && c->ptr) sealRows(doc, v, *static_cast<const ListSource*>(c->ptr), tally);
        return;
    }
    MoonModule* child = v->type == json::JsonType::Object ? childNamed(m, v->key) : nullptr;
    if (child) sealObject(doc, v, *child, tally);
}

// Seal the plain passwords in object `node` of `doc`, whose module is `m`, member by member: every node, so a repeated member name is sealed too.
static void sealObject(json::JsonDoc& doc, const json::JsonNode* node, MoonModule& m, SealTally& tally) {
    for (int k = node->firstChild; k >= 0; k = doc.nodes[k].next) sealMember(doc, &doc.nodes[k], m, tally);
}

// The root holds module `m` under its name, as the saved state document writes it: every member of that name, so a repeated one is sealed too.
static void sealModuleObjects(json::JsonDoc& doc, MoonModule& m, SealTally& tally) {
    for (int k = doc.nodes[doc.root].firstChild; k >= 0; k = doc.nodes[k].next) {
        const json::JsonNode* v = &doc.nodes[k];
        if (v->type == json::JsonType::Object && v->key && std::strcmp(v->key, m.name()) == 0) sealObject(doc, v, m, tally);
    }
}

// A config file's `text` parsed into `doc`, the text freed; false when it is no object.
static bool parseConfig(char* text, json::JsonDoc& doc) {
    const bool parsed = json::parse(text, doc);
    platform::free(text);
    return parsed && doc.root >= 0 && doc.nodes[doc.root].type == json::JsonType::Object;
}

SealOutcome FilesystemModule::sealWrittenConfig(const char* path) {
    const int idx = typeIndexForConfigPath(path);
    if (idx < 0) return SealOutcome::Unchanged;
    MoonModule& m = *scheduler_->module(static_cast<uint8_t>(idx));
    char* text = readWholeFile(path);
    if (!text) return SealOutcome::Unchanged;   // no file
    json::JsonDoc doc;
    if (!parseConfig(text, doc)) return SealOutcome::Failed;   // its passwords cannot be found
    SealTally tally;
    sealModuleObjects(doc, m, tally);
    if (tally.failed) return SealOutcome::Failed;   // a value left plain: the caller keeps the file from being read
    if (!tally.changed) return SealOutcome::Unchanged;
    JsonSink sink;
    json::write(sink, doc, &doc.nodes[doc.root]);
    return !sink.overflowed() && platform::fsWriteAtomic(path, sink.data(), sink.size()) ? SealOutcome::Sealed : SealOutcome::Failed;
}

void FilesystemModule::discardWrittenConfig(const char* path) {
    platform::fsRemove(path);
    const int idx = typeIndexForConfigPath(path);
    if (idx < 0) return;
    scheduler_->module(static_cast<uint8_t>(idx))->markDirty();
    noteDirty();
}

// See the header. The path names the module: the filename stem IS the top-level typeName (the same contract pathFor writes with).
bool FilesystemModule::applyConfigFile(const char* path) {
    const int idx = moduleIndexForConfigPath(path);
    if (idx < 0) return false;
    char* buf = readWholeFile(path);
    if (!buf) return false;
    // Applied as a stored file: lenient where this build differs, with the lifecycle, the prepare and the save a running tree needs.
    const StateDocumentResult r = applyStateDocument(*scheduler_, buf, StateSource::Stored);
    platform::free(buf);
    if (!r.ok) std::printf("FilesystemModule: %s not applied: %s\n", path, r.error);
    return r.ok;
}

// See the header: queue for the render task; one bit per top-level module coalesces a multi-file upload to one apply each.
bool FilesystemModule::requestConfigApply(const char* path) {
    const int idx = moduleIndexForConfigPath(path);
    if (idx < 0 || idx >= 32) return false;
    pendingApplyMask_.fetch_or(1u << idx, std::memory_order_relaxed);
    return true;
}

void FilesystemModule::tick20ms() MM_NONBLOCKING {
    uint32_t mask = pendingApplyMask_.exchange(0, std::memory_order_relaxed);
    if (!mask || !scheduler_) return;
    for (uint8_t i = 0; i < 32 && mask; i++, mask >>= 1) {
        if (!(mask & 1)) continue;
        MoonModule* m = scheduler_->module(i);
        char path[MAX_PATH];
        if (m && pathFor(m, path, sizeof(path))) applyConfigFile(path);
    }
    scheduler_->requestPrepareTree();   // one sweep for the whole batch, next tick
}

// ---- Save ----
// Returns true only when the file was written. On failure (path/overflow/write error) the caller must keep the subtree dirty so the change isn't lost.
bool FilesystemModule::saveSubtree(MoonModule* m) {
    char path[MAX_PATH];
    if (!pathFor(m, path, sizeof(path))) return false;
    // The module's state document, secrets included since the file is the device's own; a growable sink with no ceiling, written atomically once complete.
    JsonSink sink;
    sink.append("{");
    writeStateMember(sink, *m, /*withSecrets=*/true);
    sink.append("}");
    if (sink.overflowed()) {
        std::printf("FilesystemModule: %s not saved: the document is incomplete (out of memory, or a password that could not be sealed)\n", path);
        return false;
    }
    if (platform::fsWriteAtomic(path, sink.data(), sink.size())) {
        std::printf("FilesystemModule: saved %s (%zu bytes)\n", path, sink.size());
        return true;
    }
    std::printf("FilesystemModule: write failed for %s\n", path);
    return false;
}

// ---- Dirty walking ----
bool FilesystemModule::subtreeDirty(MoonModule* m) {
    if (!m) return false;
    if (m->dirty()) return true;
    for (uint8_t i = 0; i < m->childCount(); i++) {
        if (subtreeDirty(m->child(i))) return true;
    }
    return false;
}

void FilesystemModule::clearSubtreeDirty(MoonModule* m) {
    if (!m) return;
    m->clearDirty();
    for (uint8_t i = 0; i < m->childCount(); i++) clearSubtreeDirty(m->child(i));
}

// ---- Paths ----
// Filename = "/.config/<TypeName>.json". Single instance assumed; multi-instance gets a .N suffix when that becomes a requirement (item 12, module switching).
bool FilesystemModule::pathFor(MoonModule* m, char* out, size_t n) {
    if (!m || m->typeName()[0] == 0) return false;
    int w = mm::formatTo(out, n, "%s/%s.json", CONFIG_DIR, m->typeName());
    return w > 0 && static_cast<size_t>(w) < n;
}

} // namespace mm
