/// @module Scheduler

#include "doctest.h"
#include "core/module/Scheduler.h"
#include "core/module/MoonModule.h"
#include "platform/platform_heap.h"   // alloc: a document queued for the frame boundary

#include <cstdio>
#include <cstring>
#include <string>

// Pins how far a reshaping control change reaches. A show moving a modifier 50 times a second re-prepared the whole tree each time.

namespace {

// Counts its prepares, and reshapes on its one control at the scope it is given.
struct Node : public mm::MoonModule {
    explicit Node(const char* n, mm::PrepareScope s = mm::PrepareScope::Tree) : scope(s) { setName(n); }
    void defineControls() override { controls_.addControl("x", x); MoonModule::defineControls(); }
    void prepare() override { prepares++; }
    void quiesce() override { quiesces++; }
    bool affectsPrepare(const char*) const override { return true; }
    mm::PrepareScope prepareScope() const MM_NONBLOCKING override { return scope; }
    mm::PrepareScope scope;
    uint8_t x = 0;
    int prepares = 0;
    int quiesces = 0;
};

// Containers under one top module, each holding a leaf that reshapes its container only.
struct Tree {
    static constexpr int kContainers = 5;   // one more than a frame holds as separate scopes
    mm::Scheduler s;
    Node top{"top"};
    Node box[kContainers] = {Node{"c0"}, Node{"c1"}, Node{"c2"}, Node{"c3"}, Node{"c4"}};
    Node leaf[kContainers] = {Node{"l0", mm::PrepareScope::Parent}, Node{"l1", mm::PrepareScope::Parent}, Node{"l2", mm::PrepareScope::Parent},
                              Node{"l3", mm::PrepareScope::Parent}, Node{"l4", mm::PrepareScope::Parent}};
    Tree() {
        for (int i = 0; i < kContainers; i++) { box[i].addChild(&leaf[i]); top.addChild(&box[i]); }
        s.addModule(&top);
        top.defineControls();
        s.setup();
    }
    void zero() {
        top.prepares = top.quiesces = 0;
        for (int i = 0; i < kContainers; i++) box[i].prepares = leaf[i].prepares = box[i].quiesces = 0;
    }
    void move(int i, int v = 5) {
        char name[4] = {'l', static_cast<char>('0' + i), 0, 0};
        char json[24];
        std::snprintf(json, sizeof(json), "{\"value\":%d}", v);
        REQUIRE(s.setControl(name, "x", json) == mm::Scheduler::SetControlResult::Ok);
    }
};

}  // namespace

TEST_CASE("a control that reshapes its container prepares that container alone") {
    Tree t;
    t.zero();
    t.move(0);
    t.s.tick();
    CHECK(t.box[0].prepares == 1);
    CHECK(t.leaf[0].prepares == 1);
    CHECK(t.box[1].prepares == 0);   // the sibling container is untouched
    CHECK(t.top.prepares == 0);      // and so is the tree above it
}

TEST_CASE("the same container asked twice in one frame is prepared once") {
    Tree t;
    t.zero();
    t.move(0, 5);
    t.move(0, 6);
    t.s.tick();
    CHECK(t.box[0].prepares == 1);
    CHECK(t.top.prepares == 0);
}

// hpwit's show moves two windows in two layers every frame.
TEST_CASE("two containers asked in one frame are each prepared alone") {
    Tree t;
    t.zero();
    t.move(0);
    t.move(1);
    t.s.tick();
    CHECK(t.box[0].prepares == 1);
    CHECK(t.box[1].prepares == 1);
    CHECK(t.box[2].prepares == 0);
    CHECK(t.top.prepares == 0);
}

TEST_CASE("more containers in one frame than the scheduler holds widen the rebuild to the tree") {
    Tree t;
    t.zero();
    for (int i = 0; i < Tree::kContainers; i++) t.move(i);
    t.s.tick();
    CHECK(t.top.prepares == 1);
    for (int i = 0; i < Tree::kContainers; i++) CHECK(t.box[i].prepares == 1);   // the tree, once each
}

TEST_CASE("a container removed before the frame is not touched, and the tree is rebuilt instead") {
    Tree t;
    t.zero();
    t.move(1);
    t.top.removeChild(&t.box[1]);   // gone before the frame boundary, as a delete through the API would be
    t.s.tick();
    CHECK(t.top.prepares == 1);
    CHECK(t.box[1].prepares == 0);
}

TEST_CASE("a control whose module names the tree still rebuilds the tree") {
    Tree t;
    t.zero();
    REQUIRE(t.s.setControl("c0", "x", "{\"value\":5}") == mm::Scheduler::SetControlResult::Ok);   // a container keeps the default scope
    t.s.tick();
    CHECK(t.top.prepares == 1);
}

// A service script drives its values rather than configuring them, so a show writing 50 times a second wrote the configuration to flash about once a second.
TEST_CASE("a live write marks nothing dirty, and the same write from a person does") {
    Tree t;
    t.s.setControl("l0", "x", "{\"value\":7}", /*live=*/true);
    CHECK_FALSE(t.leaf[0].dirty());
    t.s.setControl("l0", "x", "{\"value\":8}");
    CHECK(t.leaf[0].dirty());
    t.leaf[1].clearDirty();
    t.s.setControl("l1", "enabled", "{\"value\":false}", /*live=*/true);   // a switch a service flips
    CHECK_FALSE(t.leaf[1].dirty());
    t.s.setControl("l1", "enabled", "{\"value\":false}");   // a person writing the value the service left: saved, or a reboot brings back the old one
    CHECK(t.leaf[1].dirty());
}

// A module re-acquiring what it alone owns, as Drivers re-engages its split after a stall, must leave its children's peripherals alone.
TEST_CASE("a module asking for its own prepare is prepared at the frame boundary, its children left as they are") {
    Tree t;
    t.zero();
    t.s.requestPrepareSelf(&t.box[2]);
    t.s.preparePending();
    CHECK(t.box[2].prepares == 1);
    CHECK(t.leaf[2].prepares == 0);   // its child keeps its state
    CHECK(t.top.prepares == 0);
    t.s.preparePending();
    CHECK(t.box[2].prepares == 1);    // asked once, prepared once
}

TEST_CASE("a module prepared on its own request is quiesced first, with the rest of the tree") {
    Tree t;
    t.zero();
    t.s.requestPrepareSelf(&t.box[1]);
    t.s.preparePending();
    CHECK(t.box[1].prepares == 1);
    CHECK(t.box[1].quiesces == 1);   // its readers have parked before it frees or moves a buffer
    CHECK(t.top.quiesces == 1);
}

TEST_CASE("a module removed after asking for its own prepare is left alone") {
    Tree t;
    t.zero();
    t.s.requestPrepareSelf(&t.box[3]);
    t.top.removeChild(&t.box[3]);
    t.s.preparePending();
    CHECK(t.box[3].prepares == 0);
}

// Applying a preset sets each control, which asks for its container's rebuild, then rebuilds the tree at once, which covers every rebuild those asked for.
TEST_CASE("a rebuild of the whole tree covers the containers and modules asked for before it, so the next frame prepares none of them again") {
    Tree t;
    t.zero();
    t.move(0);
    t.s.requestPrepareSelf(&t.box[2]);
    t.s.prepareTree();
    CHECK(t.box[0].prepares == 1);
    CHECK(t.box[2].prepares == 1);
    t.s.preparePending();
    CHECK(t.box[0].prepares == 1);
    CHECK(t.leaf[0].prepares == 1);
    CHECK(t.box[2].prepares == 1);
}

// A queued document may delete a module and build another at its address, which the tree check cannot tell apart, so the calls run against the tree they were asked for.
TEST_CASE("Scheduler runs the calls asked for at the frame boundary before a queued document, so a call reaches the module it was asked for") {
    Tree t;
    static int runs = 0;
    runs = 0;
    auto* doomed = new Node("doomed");   // on the heap: the document deletes it
    t.top.addChild(doomed);
    REQUIRE(t.s.callAtFrameBoundary(*doomed, [](mm::MoonModule&) { runs++; }));
    const std::string doc = R"({"top":{"doomed":null}})";
    char* text = static_cast<char*>(mm::platform::alloc(doc.size() + 1));
    REQUIRE(text != nullptr);
    std::memcpy(text, doc.c_str(), doc.size() + 1);
    REQUIRE(t.s.applyAtFrameBoundary(text, nullptr, 0, mm::StateSource::Request));
    t.s.preparePending();
    CHECK(runs == 1);
    CHECK(t.s.firstByName("doomed") == nullptr);   // and the document removed it after
}

// Bench (2026-12-22): every look a playlist stepped to rebuilt the whole tree, since its document writes `enabled` on each module it names, to the value it holds.
TEST_CASE("enabled written with the value it holds keeps the tree as it is, and a flip rebuilds as far as its module reaches") {
    Tree t;
    t.zero();
    REQUIRE(t.s.setControl("l0", "enabled", "{\"value\":true}") == mm::Scheduler::SetControlResult::Ok);
    t.s.tick();
    CHECK(t.top.prepares == 0);
    CHECK(t.box[0].prepares == 0);
    REQUIRE(t.s.setControl("l0", "enabled", "{\"value\":false}") == mm::Scheduler::SetControlResult::Ok);
    t.s.tick();
    CHECK(t.box[0].prepares == 1);   // the leaf reaches its container
    CHECK(t.top.prepares == 0);
}

// Bench (review 2026-12-22): an audio effect, which prepares itself alone for a control, switched off held its layer's last frame, since only the layer's prepare clears it.
TEST_CASE("a module that prepares itself alone for a control reaches its container when switched on or off") {
    Tree t;
    t.leaf[1].scope = mm::PrepareScope::Self;
    t.zero();
    t.move(1);
    t.s.tick();
    CHECK(t.leaf[1].prepares == 1);
    CHECK(t.box[1].prepares == 0);   // a control stays with the module
    t.zero();
    REQUIRE(t.s.setControl("l1", "enabled", "{\"value\":false}") == mm::Scheduler::SetControlResult::Ok);
    t.s.tick();
    CHECK(t.box[1].prepares == 1);   // the container composes one module less
    CHECK(t.top.prepares == 0);
}
