/// @module JsonUtil

/// Pins the member walk (mm::json::forEachMember): each top-level member's key and value span, read in place over a large response such as a Hue bridge's lights body. Nested values, strings holding brackets or escaped quotes, and whitespace stay inside their member's span; malformed or truncated text stops the walk cleanly after the members before the fault.

#include "doctest.h"
#include "core/util/JsonUtil.h"

#include <string>
#include <vector>

using namespace mm;

namespace {

/// Each visited member as "key=value text", and whether the walk reported a complete object.
struct Walk {
    std::vector<std::string> members;
    bool complete = false;
};

Walk walk(const char* json) {
    Walk w;
    w.complete = json::forEachMember(json, [&](const json::JsonMember& m) {
        w.members.push_back(std::string(m.key, m.keyLen) + "=" + std::string(m.begin, m.end));
    });
    return w;
}

}  // namespace

TEST_CASE("forEachMember visits each top-level member with its key and value span") {
    const Walk w = walk("{\"1\":{\"name\":\"Desk\",\"state\":{\"on\":true}},\"2\":[1,2],\"x\":7,\"y\":null}");
    CHECK(w.complete);
    REQUIRE(w.members.size() == 4);
    CHECK(w.members[0] == "1={\"name\":\"Desk\",\"state\":{\"on\":true}}");
    CHECK(w.members[1] == "2=[1,2]");
    CHECK(w.members[2] == "x=7");
    CHECK(w.members[3] == "y=null");
}

TEST_CASE("forEachMember keeps brackets and escaped quotes inside a string within their member") {
    const Walk w = walk("{\"a\":\"}{][\",\"b\":{\"n\":\"say \\\"hi\\\" }\"},\"c\":1}");
    CHECK(w.complete);
    REQUIRE(w.members.size() == 3);
    CHECK(w.members[0] == "a=\"}{][\"");
    CHECK(w.members[1] == "b={\"n\":\"say \\\"hi\\\" }\"}");
    CHECK(w.members[2] == "c=1");
}

TEST_CASE("forEachMember reads past whitespace around keys, colons and commas") {
    const Walk w = walk(" {\n  \"a\" :\t{ \"b\" : 1 } ,\r\n  \"c\":true\n} ");
    CHECK(w.complete);
    REQUIRE(w.members.size() == 2);
    CHECK(w.members[0] == "a={ \"b\" : 1 }");
    CHECK(w.members[1] == "c=true");
}

TEST_CASE("forEachMember reports text after the closing brace as no complete object, its members still visited") {
    CHECK_FALSE(walk("{}junk").complete);
    const Walk w = walk("{\"a\":1}junk");
    CHECK_FALSE(w.complete);
    REQUIRE(w.members.size() == 1);
    CHECK(w.members[0] == "a=1");
    CHECK(walk("{\"a\":1}\r\n").complete);   // trailing space is no text
}

TEST_CASE("forEachMember reports an empty object as complete with no members") {
    const Walk w = walk("{ }");
    CHECK(w.complete);
    CHECK(w.members.empty());
}

TEST_CASE("forEachMember stops at a truncated value after visiting the members before it") {
    const Walk w = walk("{\"1\":{\"name\":\"A\"},\"2\":{\"name\":\"B\"");
    CHECK_FALSE(w.complete);
    REQUIRE(w.members.size() == 1);
    CHECK(w.members[0] == "1={\"name\":\"A\"}");
}

TEST_CASE("forEachMember holds back a number the text ends inside, since it may be cut short") {
    const Walk w = walk("{\"a\":1,\"b\":25");
    CHECK_FALSE(w.complete);
    REQUIRE(w.members.size() == 1);
    CHECK(w.members[0] == "a=1");
}

TEST_CASE("forEachMember rejects text that is no object, null included") {
    CHECK_FALSE(walk(nullptr).complete);
    CHECK_FALSE(walk("").complete);
    CHECK_FALSE(walk("[1,2]").complete);
    CHECK_FALSE(walk("{\"a\" 1}").complete);
    CHECK_FALSE(walk("{\"a\":1 \"b\":2}").complete);
    CHECK_FALSE(walk("{\"unterminated").complete);
    CHECK_FALSE(walk("{\"a\":\"open\\").complete);
}
