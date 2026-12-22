/// @module PresetPrefetch

/// A file read ahead on a background task: handed over once to the path asked for, dropped for another, and left out on a short heap or where no task starts.

#include "doctest.h"

#include "core/system/PresetPrefetch.h"
#include "platform/platform_clock.h"   // delayMs: the worker's read takes a moment
#include "platform/platform_fs.h"      // fsSetRoot, fsWriteAtomic
#include "platform/platform_heap.h"    // free, setTestFreeHeap, HEAP_RESERVE
#include "platform/platform_tasks.h"   // setTestSpawnFails
#include "unit/system_temp_dir.h"      // uniqueTempDir

#include <cstring>
#include <filesystem>
#include <string>

namespace {

// An isolated filesystem holding two files, a and b.
struct Files {
    std::string root = mm::uniqueTempDir("mm_prefetch_test");
    Files() {
        std::filesystem::remove_all(root);
        mm::platform::fsSetRoot(root.c_str());
        REQUIRE(mm::platform::fsWriteAtomic("/a.json", "{\"a\":1}", 7));
        REQUIRE(mm::platform::fsWriteAtomic("/b.json", "{\"b\":2}", 7));
    }
    ~Files() {
        mm::platform::setTestFreeHeap(0);
        mm::platform::setTestSpawnFails(false);
        std::filesystem::remove_all(root);
    }
};

/// Wait for the worker's read, as a loop that keeps rendering does; false when none arrives within two seconds.
bool settled(const mm::PresetPrefetch& p) {
    for (int i = 0; i < 200 && !p.ready(); i++) mm::platform::delayMs(10);
    return p.ready();
}

}  // namespace

TEST_CASE("PresetPrefetch reads a file ahead on its worker and hands it over once, to the path it was asked for") {
    Files f;
    mm::PresetPrefetch p;
    p.request("/a.json", 1024);
    REQUIRE(settled(p));
    CHECK(p.running());
    char* body = p.take("/a.json");
    REQUIRE(body != nullptr);
    CHECK(std::strcmp(body, "{\"a\":1}") == 0);
    mm::platform::free(body);
    CHECK(p.take("/a.json") == nullptr);   // handed over once
}

TEST_CASE("PresetPrefetch drops a file read ahead when another is applied, and a new request replaces the one before") {
    Files f;
    mm::PresetPrefetch p;
    p.request("/a.json", 1024);
    REQUIRE(settled(p));
    CHECK(p.take("/b.json") == nullptr);
    CHECK_FALSE(p.ready());   // the read for a is dropped with the miss
    p.request("/a.json", 1024);
    REQUIRE(settled(p));
    p.request("/b.json", 1024);
    REQUIRE(settled(p));
    char* body = p.take("/b.json");
    REQUIRE(body != nullptr);
    CHECK(std::strcmp(body, "{\"b\":2}") == 0);
    mm::platform::free(body);
}

TEST_CASE("PresetPrefetch stopped frees its worker and what it read, and the next request starts it again") {
    Files f;
    mm::PresetPrefetch p;
    p.request("/a.json", 1024);
    REQUIRE(settled(p));
    p.stop();
    CHECK_FALSE(p.running());
    CHECK_FALSE(p.ready());
    p.request("/a.json", 1024);
    CHECK(settled(p));
}

TEST_CASE("PresetPrefetch stopped while it reads waits for its worker and frees what the read brings") {
    Files f;
    mm::PresetPrefetch p;
    for (int i = 0; i < 20; i++) {   // a stop lands before, during or after the read
        REQUIRE(p.request("/a.json", 1024));
        p.stop();
        CHECK_FALSE(p.running());
        CHECK_FALSE(p.ready());
    }
    REQUIRE(p.request("/a.json", 1024));
    CHECK(settled(p));
}

TEST_CASE("PresetPrefetch skips the read ahead on a heap under its reserve, or where no task starts") {
    Files f;
    mm::PresetPrefetch p;
    mm::platform::setTestFreeHeap(mm::platform::HEAP_RESERVE - 1);
    CHECK_FALSE(p.request("/a.json", 1024));
    CHECK_FALSE(p.running());
    mm::platform::setTestFreeHeap(0);
    mm::platform::setTestSpawnFails(true);
    CHECK_FALSE(p.request("/a.json", 1024));
    CHECK_FALSE(p.running());
    CHECK(p.take("/a.json") == nullptr);
}
