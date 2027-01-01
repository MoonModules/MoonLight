/// @module Scheduler

#include "doctest.h"
#include "core/module/StateDocument.h"
#include "core/module/MoonModule.h"
#include "core/module/Scheduler.h"
#include "dirty_hook.h"   // DirtyHookGuard
#include "core/util/ModuleFactory.h"
#include "core/util/JsonSink.h"
#include "platform/platform_heap.h"   // alloc, free

#include <cstdio>
#include <cstring>
#include <string>

namespace {

struct SdKnob : public mm::MoonModule {
    uint8_t value = 10;
    char label[16] = "init";
    void defineControls() override {
        controls_.addControl("value", value, 0, 100);
        controls_.addText("label", label, sizeof(label));
    }
};
struct SdSecret : public mm::MoonModule {
    char pass[16] = "hunter2";
    char note[16] = "visible";
    void defineControls() override {
        controls_.addPassword("pass", pass, sizeof(pass));
        controls_.addText("note", note, sizeof(note));
    }
};
// A module whose controls appear once prepare has compiled its source, as a MoonLive script's do; a new module has no source yet.
struct SdScript : public mm::MoonModule {
    char source[16] = "";
    char compiledFrom[16] = "";
    uint8_t late = 1;
    void defineControls() override {
        controls_.addText("source", source, sizeof(source));
        if (compiledFrom[0]) controls_.addControl("late", late, 0, 100);
    }
    bool declaresControlsAtPrepare() const override { return true; }
    bool affectsPrepare(const char* key) const override { return std::strcmp(key, "source") == 0; }
    void prepare() override {
        if (std::strcmp(compiledFrom, source) == 0) return;
        std::snprintf(compiledFrom, sizeof(compiledFrom), "%s", source);
        rebuildControls();
    }
};
// A by-name pick, as a screen is, that hears a saved label missing from its options.
struct SdPick : public mm::MoonModule {
    static constexpr const char* kOptions[] = {"auto", "one"};
    uint8_t pick = 0;
    std::string unlisted;
    void defineControls() override {
        controls_.addSelect("pick", pick, kOptions, 2);
        controls_.setPersistLabel(controls_.count() - 1);
    }
    void onUnlistedLabel(const char* control, const char* label) override { unlisted = std::string(control) + "=" + label; }
};
struct SdCount : public mm::MoonModule {
    int prepares = 0;
    void prepare() override { prepares++; }
};
struct SdOther : public mm::MoonModule {
    uint8_t speed = 1;
    void defineControls() override { controls_.addControl("speed", speed, 0, 9); }
};
struct SdBox : public mm::MoonModule {
    const char* acceptsChildRoles() const override { return "generic,effect"; }
};
// A module the user cannot remove or replace, as Improv provisioning is.
struct SdFixed : public SdBox {
    bool userEditable() const override { return false; }
};
struct SdDriver : public mm::MoonModule {
    mm::ModuleRole role() const MM_NONBLOCKING override { return mm::ModuleRole::Driver; }
};

void registerTypes() {
    static bool done = false;
    if (done) return;
    mm::ModuleFactory::registerType<SdKnob>("SdKnob");
    mm::ModuleFactory::registerType<SdOther>("SdOther");
    mm::ModuleFactory::registerType<SdSecret>("SdSecret");
    mm::ModuleFactory::registerType<SdScript>("SdScript");
    mm::ModuleFactory::registerType<SdCount>("SdCount");
    mm::ModuleFactory::registerType<SdBox>("SdBox");
    mm::ModuleFactory::registerType<SdDriver>("SdDriver");
    mm::ModuleFactory::registerType<SdFixed>("SdFixed");
    mm::ModuleFactory::registerType<SdPick>("SdPick");
    mm::ModuleFactory::registerCompiledOut("SdLeftOut");   // a type this build leaves out, as a -lite firmware does SdCardService
    done = true;
}

// A tree with one top-level container, Effects, as main.cpp wires its own.
struct Tree {
    mm::Scheduler s;
    SdBox* effects = new SdBox();
    Tree() {
        registerTypes();
        effects->setName("Effects");
        s.addModule(effects);
    }
    ~Tree() { s.release(); }
    mm::StateDocumentResult apply(const char* json) { return mm::applyStateDocument(s, json); }
    mm::MoonModule* find(const char* name) { return s.firstByName(name); }
    /// A module the firmware wires, added in code as createTopLevel does, since a document adds none.
    mm::MoonModule* wireFixed(const char* name) {
        auto* f = new SdFixed();
        f->setName(name);
        effects->addChild(f);
        f->markWiredByCode();
        return f;
    }
    std::string children(mm::MoonModule* m) {
        std::string out;
        for (uint8_t i = 0; i < m->childCount(); i++) out += std::string(i ? "," : "") + m->child(i)->name();
        return out;
    }
};

uint8_t valueOf(mm::MoonModule* m) { return static_cast<SdKnob*>(m)->value; }

// A module that keeps another module's name, as a control binding does, and hears a rename.
struct SdWatcher : public mm::MoonModule {
    std::string target = "Knob.value";
    void onModuleRenamed(const char* from, const char* to) override {
        const std::string prefix = std::string(from) + ".";
        if (target.starts_with(prefix)) target = std::string(to) + "." + target.substr(prefix.size());
    }
};

// The tree the rename cases start from: a Layer holding a Knob at 42, and a watcher keeping the Knob's name.
SdWatcher* seedRename(Tree& t) {
    auto* watcher = new SdWatcher();
    watcher->setName("Watcher");
    t.s.addModule(watcher);
    REQUIRE(t.apply(R"({"Effects": {"Layer": {"type": "SdBox", "Knob": {"type": "SdKnob", "value": 42}}}})").ok);
    return watcher;
}

}  // namespace

TEST_CASE("a state document creates a module with its controls in one go") {
    Tree t;
    auto r = t.apply(R"({"Effects": {"Layer": {"type": "SdBox", "Knob": {"type": "SdKnob", "value": 42, "label": "hi"}}}})");
    REQUIRE(r.ok);
    REQUIRE(t.find("Knob") != nullptr);
    CHECK(valueOf(t.find("Knob")) == 42);
    CHECK(std::string(static_cast<SdKnob*>(t.find("Knob"))->label) == "hi");
    CHECK(t.children(t.effects) == "Layer");
    CHECK(r.changes == 4);   // two modules, two controls
}

TEST_CASE("a state document sets a control of an existing module and leaves the rest alone") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Knob": {"type": "SdKnob", "value": 5}, "Other": {"type": "SdOther", "speed": 3}}})").ok);
    REQUIRE(t.apply(R"({"Effects": {"Knob": {"value": 77}}})").ok);
    CHECK(valueOf(t.find("Knob")) == 77);
    CHECK(static_cast<SdOther*>(t.find("Other"))->speed == 3);
    CHECK(t.children(t.effects) == "Knob,Other");
}

TEST_CASE("a state document names the first failure and where it is") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Knob": {"type": "SdKnob"}}})").ok);
    auto r = t.apply(R"({"Effects": {"Knob": {"nope": 1}}})");
    CHECK_FALSE(r.ok);
    CHECK(std::string(r.error) == "no such control");
    CHECK(std::string(r.where) == "Effects.Knob.nope");

    r = t.apply(R"({"Effects": {"Ghost": {"value": 1}}})");
    CHECK(std::string(r.error) == "no such module, and no type to create it");
    CHECK(std::string(r.where) == "Effects.Ghost");

    r = t.apply(R"({"Effects": {"Knob": {"value": 200}}})");
    CHECK(std::string(r.error) == "value out of range");

    r = t.apply(R"({"Nowhere": {}})");
    CHECK(std::string(r.error) == "no such top-level module");

    r = t.apply(R"({"Effects": {"Thing": {"type": "NoSuchType"}}})");
    CHECK(std::string(r.error) == "unknown type");
}

TEST_CASE("a state document that does not parse changes nothing") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Knob": {"type": "SdKnob", "value": 5}}})").ok);
    auto r = t.apply(R"({"Effects": {"Knob": {"value": 9})");
    CHECK_FALSE(r.ok);
    CHECK(std::string(r.error) == "malformed JSON");
    CHECK(valueOf(t.find("Knob")) == 5);
    CHECK(t.apply("[1,2]").error == std::string("a document is a JSON object"));
}

TEST_CASE("null removes a module, and removing an absent one is no error") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Knob": {"type": "SdKnob"}, "Other": {"type": "SdOther"}}})").ok);
    REQUIRE(t.apply(R"({"Effects": {"Knob": null, "Missing": null}})").ok);
    CHECK(t.find("Knob") == nullptr);
    CHECK(t.children(t.effects) == "Other");
}

TEST_CASE("$patch replace keeps exactly the listed children, in the document's order") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"A": {"type": "SdKnob"}, "B": {"type": "SdKnob"}, "C": {"type": "SdKnob"}}})").ok);
    REQUIRE(t.apply(R"({"Effects": {"$patch": "replace", "C": {}, "New": {"type": "SdOther"}, "A": {"value": 3}}})").ok);
    CHECK(t.children(t.effects) == "C,New,A");
    CHECK(t.find("B") == nullptr);
    CHECK(valueOf(t.find("A")) == 3);
}

TEST_CASE("key order is creation order") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Z": {"type": "SdKnob"}, "M": {"type": "SdKnob"}, "A": {"type": "SdKnob"}}})").ok);
    CHECK(t.children(t.effects) == "Z,M,A");
}

TEST_CASE("a different type replaces the module in place, under the same name") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"First": {"type": "SdKnob"}, "Slot": {"type": "SdKnob"}, "Last": {"type": "SdKnob"}}})").ok);
    REQUIRE(t.apply(R"({"Effects": {"Slot": {"type": "SdOther", "speed": 4}}})").ok);
    REQUIRE(t.find("Slot") != nullptr);
    CHECK(std::string(t.find("Slot")->typeName()) == "SdOther");
    CHECK(static_cast<SdOther*>(t.find("Slot"))->speed == 4);
    CHECK(t.children(t.effects) == "First,Slot,Last");
}

TEST_CASE("a state document keeps the tree's rules: roles, unique names, name length") {
    Tree t;
    auto r = t.apply(R"({"Effects": {"Drv": {"type": "SdDriver"}}})");
    CHECK(std::string(r.error) == "a module of this role cannot go here");
    CHECK(t.find("Drv") == nullptr);

    REQUIRE(t.apply(R"({"Effects": {"Layer": {"type": "SdBox", "Knob": {"type": "SdKnob"}}}})").ok);
    r = t.apply(R"({"Effects": {"Knob": {"type": "SdKnob"}}})");
    CHECK(std::string(r.error) == "that name is used elsewhere in the tree");

    r = t.apply(R"({"Effects": {"ANameLongerThanFifteen": {"type": "SdKnob"}}})");
    CHECK(std::string(r.error) == "a module name has 1 to 15 characters");
    r = t.apply(R"({"Effects": {"": {"type": "SdKnob"}}})");   // nothing could address it afterwards
    CHECK(std::string(r.error) == "a module name has 1 to 15 characters");
}

// A clash found halfway would leave a replaced container half rebuilt, so every rule the apply pass enforces is checked before anything changes.
TEST_CASE("a state document that breaks a tree rule anywhere changes nothing") {
    Tree t;
    t.wireFixed("Old");
    REQUIRE(t.apply(R"({"Effects": {"Old": {"Knob": {"type": "SdKnob"}}}})").ok);

    auto r = t.apply(R"({"Effects": {"$patch": "replace", "A": {"type": "SdBox", "Area": {"type": "SdKnob"}}, "B": {"type": "SdBox", "Area": {"type": "SdKnob"}}}})");
    CHECK(std::string(r.error) == "that name is used twice in the document");
    CHECK(std::string(r.where) == "Effects.A.Area");
    CHECK(r.changes == 0);
    CHECK(t.children(t.effects) == "Old");

    // Old.Knob stays: the document neither removes nor replaces Old.
    r = t.apply(R"({"Effects": {"$patch": "replace", "Old": {}, "New": {"type": "SdBox", "Knob": {"type": "SdKnob"}}}})");
    CHECK(std::string(r.error) == "that name is used elsewhere in the tree");
    CHECK(t.children(t.effects) == "Old");

    r = t.apply(R"({"Effects": {"Old": null}})");
    CHECK(std::string(r.error) == "this module cannot be removed");
    r = t.apply(R"({"Effects": {"Old": {"type": "SdKnob"}}})");
    CHECK(std::string(r.error) == "this module cannot be replaced");
    CHECK(t.children(t.find("Old")) == "Knob");
}

// A look saved with an effect named Picture-2 was refused once a Picture service took that name: a preset replaces its containers, so its modules come back under the next free name.
TEST_CASE("under a parent the document replaces, a new module whose name is held elsewhere takes the next free name, in the document's order, and a second apply gives the same tree") {
    Tree t;
    auto* services = new SdBox();
    services->setName("Services");
    t.s.addModule(services);
    REQUIRE(t.apply(R"({"Services": {"Knob": {"type": "SdKnob"}}, "Effects": {"Last": {"type": "SdOther"}, "First": {"type": "SdOther"}}})").ok);

    const char* look = R"({"Effects": {"$patch": "replace", "First": {"type": "SdOther"}, "Knob": {"type": "SdKnob", "value": 7}, "Last": {"type": "SdOther"}}})";
    for (int pass = 0; pass < 2; pass++) {
        const auto r = t.apply(look);
        CAPTURE(pass);
        REQUIRE(r.ok);
        CHECK(t.children(t.effects) == "First,Knob-2,Last");   // where the document lists it, between the two it moved
        CHECK(valueOf(t.find("Knob-2")) == 7);                 // and its values land on it
        CHECK(t.children(services) == "Knob");                 // the holder keeps its name
        CHECK(valueOf(t.find("Knob")) == 10);
    }

    // A free name steers clear of the names the document gives its own modules, so each member lands on its own module.
    const char* pair = R"({"Effects": {"$patch": "replace", "Knob": {"type": "SdKnob", "value": 7}, "Knob-2": {"type": "SdKnob", "value": 9}}})";
    for (int pass = 0; pass < 2; pass++) {
        CAPTURE(pass);
        REQUIRE(t.apply(pair).ok);
        CHECK(t.children(t.effects) == "Knob-3,Knob-2");
        CHECK(valueOf(t.find("Knob-3")) == 7);
        CHECK(valueOf(t.find("Knob-2")) == 9);
    }
    REQUIRE(t.apply(look).ok);

    // A merge keeps its refusal: applied twice it would add a second module, since the name it gives is the holder's.
    const auto r = t.apply(R"({"Effects": {"Knob": {"type": "SdKnob"}}})");
    CHECK(std::string(r.error) == "that name is used elsewhere in the tree");
    CHECK(t.children(t.effects) == "First,Knob-2,Last");
}

// A module the user may not remove is one the firmware wires once: an add from the picker or a document is refused, and a stored second one is skipped at boot.
TEST_CASE("a document adds no module of a type the firmware wires once") {
    Tree t;
    t.wireFixed("Fixed");
    auto r = t.apply(R"({"Effects": {"Fixed2": {"type": "SdFixed"}}})");
    CHECK_FALSE(r.ok);
    CHECK(std::string(r.error) == "the firmware wires this module once");
    CHECK(t.children(t.effects) == "Fixed");

    // Refused before the prune pass, so a replacing document that would add one keeps every sibling it leaves out.
    REQUIRE(t.apply(R"({"Effects": {"Knob": {"type": "SdKnob"}}})").ok);
    r = t.apply(R"({"Effects": {"$patch": "replace", "Extra": {"type": "SdFixed"}}})");
    CHECK_FALSE(r.ok);
    CHECK(std::string(r.error) == "the firmware wires this module once");
    CHECK(r.changes == 0);
    CHECK(t.children(t.effects) == "Fixed,Knob");
}

// Re-typing is adding too: a module the user owns does not become one the firmware wires once.
TEST_CASE("a document re-types no module to a type the firmware wires once") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Knob": {"type": "SdKnob"}}})").ok);
    const auto r = t.apply(R"({"Effects": {"Knob": {"type": "SdFixed"}}})");
    CHECK_FALSE(r.ok);
    CHECK(std::string(r.error) == "the firmware wires this module once");
    CHECK(std::string(t.find("Knob")->typeName()) == "SdKnob");
}

// A saved label missing from the options, a display unplugged at boot, keeps the value and goes to the module, which may list it again.
TEST_CASE("a stored label that names no option keeps the value and is handed to the module") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Pick": {"type": "SdPick"}}})").ok);
    auto* pick = static_cast<SdPick*>(t.find("Pick"));
    for (const auto source : {mm::StateSource::Stored, mm::StateSource::Boot}) {   // a file the device wrote; a request names an option it lists
        pick->unlisted.clear();
        const auto r = mm::applyStateDocument(t.s, R"({"Effects": {"Pick": {"pick": "two"}}})", source);
        REQUIRE_MESSAGE(r.ok, std::string(r.error), " at ", std::string(r.where));
        CHECK(pick->pick == 0);
        CHECK(pick->unlisted == "pick=two");
    }
    pick->unlisted.clear();
    REQUIRE(t.apply(R"({"Effects": {"Pick": {"pick": "one"}}})").ok);
    CHECK(pick->pick == 1);
    CHECK(pick->unlisted.empty());
}

TEST_CASE("a name the same document frees, by removal or a re-typed parent, can be created elsewhere") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"L1": {"type": "SdBox", "Knob": {"type": "SdKnob"}}, "L2": {"type": "SdBox"}}})").ok);
    REQUIRE(t.apply(R"({"Effects": {"L2": {"Knob": {"type": "SdKnob", "value": 7}}, "L1": {"type": "SdOther"}}})").ok);
    CHECK(t.children(t.find("L2")) == "Knob");
    CHECK(valueOf(t.find("Knob")) == 7);
    REQUIRE(t.apply(R"({"Effects": {"L1": {"type": "SdBox", "Knob": {"type": "SdKnob"}}, "L2": {"Knob": null}}})").ok);
    CHECK(t.children(t.find("L1")) == "Knob");
}

TEST_CASE("a module can move to another branch under the same name") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"L1": {"type": "SdBox"}, "L2": {"type": "SdBox", "Knob": {"type": "SdKnob", "value": 5}}}})").ok);
    // L1 comes first in the document, so its Knob is created before L2 is walked: every removal happens before that.
    auto r = t.apply(R"({"Effects": {"L1": {"$patch": "replace", "Knob": {"type": "SdKnob", "value": 9}}, "L2": {"$patch": "replace"}}})");
    REQUIRE(r.ok);
    CHECK(t.children(t.find("L1")) == "Knob");
    CHECK(t.children(t.find("L2")) == "");
    CHECK(valueOf(t.find("Knob")) == 9);

    // A null elsewhere in the document frees its name in the same way.
    REQUIRE(t.apply(R"({"Effects": {"L2": {"Knob": {"type": "SdOther"}}, "L1": {"Knob": null}}})").ok);
    CHECK(t.children(t.find("L2")) == "Knob");
    CHECK(t.children(t.find("L1")) == "");
}

TEST_CASE("a module written as a document applies back to the same state, rooted at its container") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Layer": {"type": "SdBox", "Knob": {"type": "SdKnob", "value": 42, "label": "hi"}, "Other": {"type": "SdOther"}}}})").ok);
    mm::JsonSink sink;
    sink.append("{");
    mm::writeStateMember(sink, *t.find("Knob"));
    sink.append("}");
    const std::string doc(sink.data(), sink.size());
    CHECK(doc.find(R"({"Effects":{"Layer":{"Knob":{"type":"SdKnob","$patch":"replace","value":42,"label":"hi")") == 0);

    static_cast<SdKnob*>(t.find("Knob"))->value = 1;
    REQUIRE(t.apply(doc.c_str()).ok);
    CHECK(valueOf(t.find("Knob")) == 42);
    CHECK(t.children(t.find("Layer")) == "Knob,Other");   // the path merges, so the sibling stays
}

TEST_CASE("a document leaves a secret out, and applying it leaves the secret as it is") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Vault": {"type": "SdSecret"}}})").ok);
    mm::JsonSink sink;
    sink.append("{");
    mm::writeStateMember(sink, *t.find("Vault"));
    sink.append("}");
    const std::string doc(sink.data(), sink.size());
    CHECK(doc.find("hunter2") == std::string::npos);
    CHECK(doc.find("\"pass\"") == std::string::npos);
    CHECK(doc.find("\"note\":\"visible\"") != std::string::npos);

    REQUIRE(t.apply(doc.c_str()).ok);
    CHECK(std::string(static_cast<SdSecret*>(t.find("Vault"))->pass) == "hunter2");
}

// The table of rebuilt modules counts each once: one script written again and again leaves room for the rest, so another script's unknown control is still named.
TEST_CASE("a script written many times in one document counts once toward the rebuilt modules") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"One": {"type": "SdScript", "source": "a"}, "Two": {"type": "SdScript", "source": "a"}}})").ok);
    t.s.prepareTree();
    std::string doc = R"({"Effects": {"One": {)";
    for (int i = 0; i < 20; i++) doc += std::string(i ? "," : "") + "\"source\": \"s" + std::to_string(i) + "\"";
    doc += R"(}, "Two": {"nope": 1}}})";
    auto r = t.apply(doc.c_str());
    CHECK_FALSE(r.ok);   // Two is unchanged, so its unknown control is refused rather than deferred
}

TEST_CASE("a control a script declares waits for the rebuild, and lands after it") {
    Tree t;
    auto r = t.apply(R"({"Effects": {"Script": {"type": "SdScript", "source": "a", "late": 42}}})");
    REQUIRE(r.ok);
    CHECK(r.deferred == 1);
    t.s.prepareTree();
    CHECK(static_cast<SdScript*>(t.find("Script"))->late == 42);
}

// A show pushes a script's controls with the script: replayed after the rebuild as a plain write, they were marked to save.
TEST_CASE("a script's control a live document sets lands after the rebuild, still unsaved") {
    Tree t;
    static int saves = 0;
    saves = 0;
    mm::DirtyHookGuard hook([]() MM_NONBLOCKING { saves++; });
    auto r = mm::applyStateDocument(t.s, R"({"Effects": {"Script": {"type": "SdScript", "source": "a", "late": 42}}})", mm::StateSource::Live);
    REQUIRE(r.ok);
    CHECK(r.deferred == 1);
    t.s.prepareTree();
    CHECK(static_cast<SdScript*>(t.find("Script"))->late == 42);
    CHECK_FALSE(t.find("Script")->dirty());
    CHECK(saves == 0);
}

TEST_CASE("a mistyped control on a script the document leaves as it is is named at once") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Script": {"type": "SdScript", "source": "a"}}})").ok);
    t.s.prepareTree();
    auto r = t.apply(R"({"Effects": {"Script": {"lat": 5}}})");
    CHECK_FALSE(r.ok);
    CHECK(std::string(r.error) == "no such control");
}

TEST_CASE("a document that fails leaves no write waiting for the rebuild") {
    Tree t;
    // A value out of range is found only when it is written, after the script was created and its control deferred.
    auto r = t.apply(R"({"Effects": {"Script": {"type": "SdScript", "source": "a", "late": 42}, "Knob": {"type": "SdKnob", "value": 200}}})");
    CHECK_FALSE(r.ok);
    CHECK(r.deferred == 0);
    t.s.prepareTree();
    CHECK(static_cast<SdScript*>(t.find("Script"))->late == 1);
}

TEST_CASE("a $ key at the root of a document is ignored, as at every level, and the rest applies") {
    Tree t;
    auto r = t.apply(R"({"$slot": 3, "Effects": {"Knob": {"type": "SdKnob", "value": 9}}})");
    CHECK(r.ok);
    CHECK(r.skipped == 0);
    CHECK(static_cast<SdKnob*>(t.find("Knob"))->value == 9);
}

TEST_CASE("the answer to a document names the failure, escaped, and what waits for the rebuild") {
    mm::StateDocumentResult r;
    r.changes = 2;
    r.deferred = 1;
    mm::JsonSink ok;
    mm::writeStateResult(ok, r);
    CHECK(std::string(ok.data(), ok.size()) == R"({"ok":true,"changes":2,"deferred":1})");

    r.ok = false;
    r.error = "no such control";
    r.deferred = 0;
    std::snprintf(r.where, sizeof(r.where), "%s", std::string(63, '"').c_str());   // every character needs escaping
    mm::JsonSink bad;
    mm::writeStateResult(bad, r);
    const std::string text(bad.data(), bad.size());
    CHECK(text.find(R"({"error":"no such control","at":")") == 0);
    CHECK(text.substr(text.size() - 14) == R"(","changes":2})");   // complete, nothing cut
}

TEST_CASE("a rebuild run at once satisfies the one the document requested") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Counter": {"type": "SdCount"}}})").ok);   // structural, so it requests a rebuild
    t.s.prepareTree();
    const int after = static_cast<SdCount*>(t.find("Counter"))->prepares;
    t.s.tick();
    CHECK(static_cast<SdCount*>(t.find("Counter"))->prepares == after);
}

TEST_CASE("a type this firmware leaves out is skipped and named, and the rest of the document applies") {
    Tree t;
    auto r = t.apply(R"({"Effects": {"$patch": "replace", "A": {"type": "SdKnob", "value": 7}, "Card": {"type": "SdLeftOut"}}})");
    CHECK(r.ok);
    CHECK(r.skipped == 1);
    CHECK(std::string(r.error) == "this firmware leaves the type out");
    CHECK(std::string(r.where) == "Effects.Card");
    CHECK(t.children(t.effects) == "A");
    CHECK(valueOf(t.find("A")) == 7);
}

// A module re-typed to a type this firmware leaves out is skipped whole: what is under it stays, and so does its name.
TEST_CASE("a re-type to a left-out type keeps the module, its children and its name") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Box": {"type": "SdBox", "K": {"type": "SdKnob", "value": 3}}}})").ok);
    auto r = t.apply(R"({"Effects": {"Box": {"type": "SdLeftOut", "$name": "Renamed"}}})");
    CHECK(r.ok);
    CHECK(r.skipped == 1);
    CHECK(t.children(t.effects) == "Box");
    REQUIRE(t.find("Box") != nullptr);
    CHECK(t.children(t.find("Box")) == "K");
    CHECK(valueOf(t.find("K")) == 3);
}

// A stored file skips the validate pass, so the prune pass itself keeps what is under a module the file re-types to a type no document builds.
TEST_CASE("a stored file re-typing a module to a type the firmware wires once, or to an unknown one, keeps the module and its children") {
    for (const char* type : {"SdFixed", "SdNowhere"}) {
        CAPTURE(type);
        Tree t;
        REQUIRE(t.apply(R"({"Effects": {"Box": {"type": "SdBox", "K": {"type": "SdKnob", "value": 3}}}})").ok);
        const std::string doc = std::string(R"({"Effects": {"Box": {"type": ")") + type + R"("}}})";
        const auto r = mm::applyStateDocument(t.s, doc.c_str(), mm::StateSource::Stored);
        CHECK(r.skipped == 1);
        REQUIRE(t.find("Box") != nullptr);
        CHECK(std::string(t.find("Box")->typeName()) == "SdBox");
        CHECK(t.children(t.find("Box")) == "K");
        REQUIRE(t.find("K") != nullptr);
        CHECK(valueOf(t.find("K")) == 3);
    }
}

// A child the stored file fails to re-type keeps its old name too: the file's `$name` belongs to the module it describes, not to the one that stayed.
TEST_CASE("a stored file re-typing a module to a refused type keeps its name as well") {
    for (const char* type : {"SdFixed", "SdNowhere"}) {
        CAPTURE(type);
        Tree t;
        REQUIRE(t.apply(R"({"Effects": {"Box": {"type": "SdBox"}}})").ok);
        const std::string doc = std::string(R"({"Effects": {"Box": {"type": ")") + type + R"(", "$name": "Renamed"}}})";
        const auto r = mm::applyStateDocument(t.s, doc.c_str(), mm::StateSource::Stored);
        CHECK(r.skipped == 1);
        CHECK(t.find("Renamed") == nullptr);
        REQUIRE(t.find("Box") != nullptr);
        CHECK(std::string(t.find("Box")->typeName()) == "SdBox");
    }
}

// The names a left-out re-type keeps are still taken, so a document creating one of them elsewhere is refused before anything changes.
TEST_CASE("a left-out re-type keeps its children's names taken") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"Box": {"type": "SdBox", "K": {"type": "SdKnob", "value": 3}}}})").ok);
    auto r = t.apply(R"({"Effects": {"Box": {"type": "SdLeftOut"}, "New": {"type": "SdBox", "K": {"type": "SdKnob"}}}})");
    CHECK_FALSE(r.ok);
    CHECK(t.children(t.effects) == "Box");
    CHECK(t.children(t.find("Box")) == "K");
}

TEST_CASE("a type no build knows still refuses the whole document beside a left-out one") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"A": {"type": "SdKnob"}}})").ok);
    auto r = t.apply(R"({"Effects": {"$patch": "replace", "Card": {"type": "SdLeftOut"}, "D": {"type": "NoSuchType"}}})");
    CHECK_FALSE(r.ok);
    CHECK(std::string(r.error) == "unknown type");
    CHECK(t.children(t.effects) == "A");
}

TEST_CASE("a document that names an unknown type or container changes nothing, wherever it names it") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"A": {"type": "SdKnob"}, "B": {"type": "SdKnob"}}})").ok);
    // The removals come first in the walk, so only a check before them keeps A and B.
    auto r = t.apply(R"({"Effects": {"$patch": "replace", "C": {"type": "SdKnob"}, "D": {"type": "NoSuchType"}}})");
    CHECK(std::string(r.error) == "unknown type");
    CHECK(std::string(r.where) == "Effects.D");
    CHECK(t.children(t.effects) == "A,B");
    r = t.apply(R"({"Effects": {"$patch": "replace"}, "Nowhere": {}})");
    CHECK(std::string(r.error) == "no such top-level module");
    CHECK(t.children(t.effects) == "A,B");
}

TEST_CASE("a reorder alone is a change, saved like any other") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"A": {"type": "SdKnob"}, "B": {"type": "SdKnob"}}})").ok);
    auto r = t.apply(R"({"Effects": {"$patch": "replace", "B": {}, "A": {}}})");
    REQUIRE(r.ok);
    CHECK(t.children(t.effects) == "B,A");
    CHECK(r.changes == 1);
}

TEST_CASE("a re-typed module frees the names under it for elsewhere in the same document") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"L1": {"type": "SdBox", "Knob": {"type": "SdKnob"}}, "L2": {"type": "SdBox"}}})").ok);
    auto r = t.apply(R"({"Effects": {"L2": {"Knob": {"type": "SdKnob", "value": 7}}, "L1": {"type": "SdOther"}}})");
    REQUIRE(r.ok);
    CHECK(std::string(t.find("L1")->typeName()) == "SdOther");
    CHECK(t.children(t.find("L2")) == "Knob");
    CHECK(valueOf(t.find("Knob")) == 7);
}

namespace {
// A module with a saved setting and a live input beside it, as the Control module's save form is.
struct SdForm : public mm::MoonModule {
    uint8_t value = 1;
    uint8_t slot = 255;
    void defineControls() override {
        controls_.addControl("value", value, 0, 100);
        controls_.addControl("slot", slot, 0, 255);
        controls_.setLive(controls_.count() - 1);
    }
};
}  // namespace

// A stored file sets only what the device itself saves: a live input an older build wrote into its file stays as the device starts it, while a request may still set one.
TEST_CASE("a stored file sets only the controls the device saves, and a request sets any") {
    Tree t;
    auto* form = new SdForm();
    form->setName("Form");
    t.effects->addChild(form);
    form->defineControls();

    const char* doc = R"({"Effects":{"Form":{"value":7,"slot":0}}})";
    REQUIRE(mm::applyStateDocument(t.s, doc, mm::StateSource::Stored).ok);
    CHECK(form->value == 7);
    CHECK(form->slot == 255);
    REQUIRE(t.apply(doc).ok);
    CHECK(form->slot == 0);
}

// A device model's document lists the Ethernet card under Network with `"$patch":"replace"`; the WiFi card main.cpp wired beside it stays, since every boot puts it back.
TEST_CASE("replacing a module's children keeps the ones wired in code") {
    Tree t;
    auto* wired = new SdKnob();
    wired->setName("Wired");
    t.effects->addChild(wired);
    wired->markWiredByCode();
    REQUIRE(t.apply(R"({"Effects":{"Loose":{"type":"SdKnob"}}})").ok);

    REQUIRE(t.apply(R"({"Effects":{"$patch":"replace","Fresh":{"type":"SdKnob"}}})").ok);
    CHECK(t.children(t.effects) == "Wired,Fresh");
}

// The installer sends a device model's document over serial and may send it again; the second time changes nothing.
TEST_CASE("a state document applied twice leaves the tree as the first application did") {
    Tree t;
    const char* doc = R"({"Effects":{"$patch":"replace","A":{"type":"SdKnob","value":4},"B":{"type":"SdKnob"}}})";
    REQUIRE(t.apply(doc).ok);
    REQUIRE(t.apply(doc).ok);
    CHECK(t.children(t.effects) == "A,B");
    CHECK(valueOf(t.find("A")) == 4);
}

// A device model lists the Ethernet card under Network with `"$patch":"replace"` and leaves out the cards main.cpp wired beside it: those keep their places, and the listed ones fill their own places in the document's order.
TEST_CASE("replacing a module's children keeps the unlisted ones where they are") {
    Tree t;
    auto* wired = new SdKnob();
    wired->setName("Wired");
    t.effects->addChild(wired);
    wired->markWiredByCode();
    REQUIRE(t.apply(R"({"Effects":{"B":{"type":"SdKnob"},"A":{"type":"SdKnob"}}})").ok);
    REQUIRE(t.children(t.effects) == "Wired,B,A");
    t.effects->moveChildTo(wired, 1);
    REQUIRE(t.children(t.effects) == "B,Wired,A");

    REQUIRE(t.apply(R"({"Effects":{"$patch":"replace","A":{},"B":{}}})").ok);
    CHECK(t.children(t.effects) == "A,Wired,B");
    CHECK(t.apply(R"({"Effects":{"$patch":"replace","A":{},"B":{}}})").changes == 0);
}

TEST_CASE("a live document applies as a request does and marks nothing to save") {
    Tree t;
    static int saves = 0;
    saves = 0;
    mm::DirtyHookGuard hook([]() MM_NONBLOCKING { saves++; });
    auto r = mm::applyStateDocument(t.s, R"({"Effects": {"Knob": {"type": "SdKnob", "value": 42}}})", mm::StateSource::Live);
    REQUIRE(r.ok);
    CHECK(valueOf(t.find("Knob")) == 42);
    CHECK(saves == 0);
    CHECK_FALSE(t.effects->dirty());
    CHECK_FALSE(t.find("Knob")->dirty());
    // Checked whole as a request is: a mistake changes nothing.
    auto bad = mm::applyStateDocument(t.s, R"({"Effects": {"Knob": {"value": 7}, "X": {"type": "Nope"}}})", mm::StateSource::Live);
    CHECK_FALSE(bad.ok);
    CHECK(valueOf(t.find("Knob")) == 42);
    // Switching a module off drives the device too, so it stays unsaved.
    REQUIRE(mm::applyStateDocument(t.s, R"({"Effects": {"Knob": {"enabled": false}}})", mm::StateSource::Live).ok);
    CHECK_FALSE(t.find("Knob")->enabledSetting());
    CHECK(saves == 0);
    CHECK_FALSE(t.find("Knob")->dirty());
    // A rename configures the device, so a live document that renames is refused whole.
    auto renamed = mm::applyStateDocument(t.s, R"({"Effects": {"Knob": {"$name": "Dial"}}})", mm::StateSource::Live);
    CHECK_FALSE(renamed.ok);
    CHECK(t.find("Knob") != nullptr);
    CHECK(saves == 0);
}

TEST_CASE("a live document queued from a tick applies at the frame boundary and reports back") {
    Tree t;
    static bool reported = false;
    static uint16_t changes = 0;
    reported = false;
    const char* text = R"({"Effects": {"Knob": {"type": "SdKnob", "value": 9}}})";
    char* copy = static_cast<char*>(mm::platform::alloc(std::strlen(text) + 1));
    std::strcpy(copy, text);
    REQUIRE(t.s.applyAtFrameBoundary(copy, [](uintptr_t tag, const mm::StateDocumentResult& r) {
        reported = tag == 7 && r.ok;
        changes = r.changes;
    }, 7));
    CHECK(t.find("Knob") == nullptr);   // nothing until the boundary
    t.s.preparePending();
    REQUIRE(t.find("Knob") != nullptr);
    CHECK(valueOf(t.find("Knob")) == 9);
    CHECK(reported);
    CHECK(changes == 2);
}

TEST_CASE("the live queue refuses a fifth document rather than growing") {
    Tree t;
    char* texts[5];
    for (auto& p : texts) {
        p = static_cast<char*>(mm::platform::alloc(3));
        std::strcpy(p, "{}");
    }
    for (int i = 0; i < 4; i++) CHECK(t.s.applyAtFrameBoundary(texts[i]));
    CHECK_FALSE(t.s.applyAtFrameBoundary(texts[4]));
    mm::platform::free(texts[4]);   // refused, so still the caller's
    t.s.preparePending();
    // Applied, so there is room again.
    char* again = static_cast<char*>(mm::platform::alloc(3));
    std::strcpy(again, "{}");
    CHECK(t.s.applyAtFrameBoundary(again));
}

// A state document's `"$name"` renames a module in place: the same module, its controls and its children stay, and only the key it is saved under changes.
TEST_CASE("a renamed module is the same module, with its controls and children, under the new name") {
    Tree t;
    seedRename(t);
    mm::MoonModule* layer = t.find("Layer");
    mm::MoonModule* knob = t.find("Knob");
    REQUIRE(t.apply(R"({"Effects": {"Layer": {"$name": "Back"}}})").ok);
    CHECK(t.find("Layer") == nullptr);
    CHECK(t.find("Back") == layer);
    CHECK(t.find("Knob") == knob);
    CHECK(knob->parent() == layer);
    CHECK(valueOf(knob) == 42);
}

TEST_CASE("a renamed module is saved under its new name") {
    Tree t;
    seedRename(t);
    REQUIRE(t.apply(R"({"Effects": {"Layer": {"Knob": {"$name": "Dial"}}}})").ok);
    CHECK(t.effects->child(0)->dirty());
    mm::JsonSink sink;
    mm::writeStateMember(sink, *t.effects);
    const std::string saved = sink.data();
    CHECK(saved.find("\"Dial\":{") != std::string::npos);
    CHECK(saved.find("\"Knob\"") == std::string::npos);
}

TEST_CASE("a module keeping the old name hears the rename and follows it") {
    Tree t;
    SdWatcher* watcher = seedRename(t);
    REQUIRE(t.apply(R"({"Effects": {"Layer": {"Knob": {"$name": "Dial"}}}})").ok);
    CHECK(watcher->target == "Dial.value");
}

TEST_CASE("a rename sets the module's controls in the same document") {
    Tree t;
    seedRename(t);
    REQUIRE(t.apply(R"({"Effects": {"Layer": {"Knob": {"value": 7, "$name": "Dial"}}}})").ok);
    CHECK(valueOf(t.find("Dial")) == 7);
}

TEST_CASE("a rename is refused for a taken name, a name too long, a top-level module and a fixed one") {
    Tree t;
    seedRename(t);
    auto r = t.apply(R"({"Effects": {"Layer": {"Knob": {"$name": "Layer"}}}})");
    CHECK(std::string(r.error) == "that name is used elsewhere in the tree");
    CHECK(t.find("Knob") != nullptr);

    r = t.apply(R"({"Effects": {"Layer": {"Knob": {"$name": "ANameLongerThanFifteen"}}}})");
    CHECK(std::string(r.error) == "a module name has 1 to 15 characters");

    r = t.apply(R"({"Effects": {"$name": "Looks"}})");
    CHECK(std::string(r.error) == "a top-level module keeps its name");
    CHECK(t.find("Effects") == t.effects);

    t.wireFixed("Fixed");
    r = t.apply(R"({"Effects": {"Fixed": {"$name": "Moved"}}})");
    CHECK(std::string(r.error) == "this module keeps its name");
    CHECK(t.find("Fixed") != nullptr);
}

TEST_CASE("two renames to one name in a document are refused before either applies") {
    Tree t;
    seedRename(t);
    REQUIRE(t.apply(R"({"Effects": {"Other": {"type": "SdKnob"}}})").ok);
    auto r = t.apply(R"({"Effects": {"Other": {"$name": "Same"}, "Layer": {"Knob": {"$name": "Same"}}}})");
    CHECK(std::string(r.error) == "that name is used twice in the document");
    CHECK(t.find("Other") != nullptr);
    CHECK(t.find("Knob") != nullptr);
}

TEST_CASE("$name on a module the document creates is refused, since a new module takes its key as its name") {
    Tree t;
    auto r = t.apply(R"({"Effects": {"Fresh": {"type": "SdKnob", "$name": "Other"}}})");
    CHECK(std::string(r.error) == "$name renames a module that exists");
    CHECK(t.find("Fresh") == nullptr);
}

TEST_CASE("renaming a module to its own name changes nothing") {
    Tree t;
    seedRename(t);
    auto r = t.apply(R"({"Effects": {"Layer": {"$name": "Layer"}}})");
    REQUIRE(r.ok);
    CHECK(r.changes == 0);
}

// A control binding reads `Module.control` up to its first dot, a live patch's path `Module/control` up to its first slash, and a document's reserved keys belong to the document.
TEST_CASE("a name with a dot, a slash or a reserved key is refused, for a new module and a rename alike") {
    Tree t;
    seedRename(t);
    for (const char* doc : {R"({"Effects": {"Layer": {"Knob": {"$name": "Dial.v2"}}}})",
                            R"({"Effects": {"Layer": {"Knob": {"$name": "Dial/v2"}}}})",
                            R"({"Effects": {"Layer": {"Knob": {"$name": "$hidden"}}}})",
                            R"({"Effects": {"Layer": {"Knob": {"$name": "type"}}}})",
                            R"({"Effects": {"A.b": {"type": "SdKnob"}}})"}) {
        CHECK_FALSE_MESSAGE(t.apply(doc).ok, doc);
    }
    CHECK(t.find("Knob") != nullptr);
    CHECK(t.find("A.b") == nullptr);
}

// The order a replace sets names the children by the document's keys, which a rename in the same document must not lose.
TEST_CASE("a child renamed in a replace takes the place the document gives it") {
    Tree t;
    REQUIRE(t.apply(R"({"Effects": {"A": {"type": "SdKnob"}, "B": {"type": "SdKnob"}}})").ok);
    REQUIRE(t.apply(R"({"Effects": {"$patch": "replace", "B": {"$name": "C"}, "A": {}}})").ok);
    CHECK(t.children(t.effects) == "C,A");
}

// A script's control waits for the rebuild under the script's name, so a rename before that rebuild moves the waiting write with it.
TEST_CASE("a script's waiting control lands after a rename that came before the rebuild") {
    Tree t;
    auto r = t.apply(R"({"Effects": {"Script": {"type": "SdScript", "source": "a", "late": 42}}})");
    REQUIRE(r.deferred == 1);
    REQUIRE(t.apply(R"({"Effects": {"Script": {"$name": "Renamed"}}})").ok);
    t.s.prepareTree();
    REQUIRE(t.find("Renamed") != nullptr);
    CHECK(static_cast<SdScript*>(t.find("Renamed"))->late == 42);
}
