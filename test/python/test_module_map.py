"""The module map: each registered module type's files, size, additions and the module types it names. Run: `uv run moondeck/test/test_tooling.py --python`."""

import module_map
from module_map import build_map, chain, class_bases, class_body, code_of, members, module_files, public_additions, registrations


def test_registrations_are_read_in_order_with_their_type_names():
    text = 'registerType<mm::Layouts>("Layouts", "a");\nregisterType<mm::SolidEffect>("Solid");'
    assert registrations(text) == [("Layouts", "Layouts"), ("SolidEffect", "Solid")]


def test_a_class_body_is_its_braces_matched_and_a_declaration_has_none():
    code = "class A;\nclass A : public B {\n  void f() { if (x) { y(); } }\n};\nint after;"
    body = class_body(code, "A")
    assert "void f()" in body and "after" not in body
    assert class_body("class A;", "A") is None


def test_additions_count_public_functions_beyond_overrides_at_the_class_level():
    body = class_body("class A : public B {\npublic:\n  void tick() override;\n  int count() const;\n  static A* make();\n"
                      "  void inline_body() {\n    helper(1);\n  }\nprivate:\n  void hidden();\n};", "A")
    assert public_additions(body) == 3   # count, make, inline_body; tick overrides, hidden is private, helper is a call


def test_a_struct_starts_public_and_a_class_private():
    assert public_additions(class_body("struct S {\n  void f();\n};", "S")) == 1
    assert public_additions(class_body("class C {\n  void f();\n};", "C")) == 0


def test_a_cpp_belongs_to_the_class_it_defines_members_of_not_one_it_calls():
    sources = {"src/a.h": "class A {\n};", "src/a.cpp": "void A::run() {\n    B::helper();\n}", "src/b.h": "class B {\n};"}
    files = module_files(["A", "B"], sources)
    assert files["A"] == ["src/a.h", "src/a.cpp"] and files["B"] == ["src/b.h"]


def test_a_template_class_belongs_to_its_header_and_its_parameter_is_no_class():
    sources = {"src/l.h": "template <class Derived>\nclass LightEffectBase : public EffectBase {\n};\ntemplate <typename T, class U> struct Pair { };\n"}
    assert module_files(["LightEffectBase", "Derived", "Pair", "U"], sources) == {"LightEffectBase": ["src/l.h"], "Pair": ["src/l.h"]}


def test_a_module_names_another_in_its_code_and_a_comment_does_not_count(tmp_path):
    a, b = tmp_path / "a.h", tmp_path / "b.h"
    a.write_text("// B is mentioned here only\nclass A {\n  void f() { B::helper(); }\n};\n")
    b.write_text("class B {\n  /// see A\n};\n")
    sources = {"src/a.h": code_of(a), "src/b.h": code_of(b)}
    funcs = [{"file": "src/a.h", "name": "A::f", "ccn": 3}]
    mapped = build_map([("A", "A"), ("B", "B")], sources, funcs)
    assert mapped["A"]["names"] == ["B"] and mapped["B"]["names"] == []
    assert mapped["B"]["named_by"] == ["A"]
    assert (mapped["A"]["most_complex"], mapped["A"]["complexity"]) == ("f", 3)


def test_the_table_sorts_by_the_column_asked_largest_first():
    mapped = {"Small": {"type": "S", "size": 1, "complexity": 9, "most_complex": "f", "adds": 0, "names": [], "named_by": [], "files": []},
              "Large": {"type": "L", "size": 9, "complexity": 1, "most_complex": "g", "adds": 0, "names": [], "named_by": [], "files": []},
              "Base": {"type": "", "size": 99, "complexity": 99, "most_complex": "h", "adds": 0, "names": [], "named_by": [], "files": []}}
    assert module_map.table(mapped, "size").splitlines()[2].startswith("| Large")
    assert module_map.table(mapped, "complexity").splitlines()[2].startswith("| Small")
    assert "Base" not in module_map.table(mapped, "size")   # a base class is in the map, not in the table of module types


def test_a_class_names_its_bases_in_order_without_namespaces_or_template_arguments():
    code = "class A : public mm::B, public ListSource<Map<int, char>> {\n};\nstruct C final : B {\n};\nclass D;\n"
    assert class_bases({"src/a.h": code, "src/a.cpp": "class X : public Y {}"}) == {"A": ["B", "ListSource"], "C": ["B"]}


def test_a_chain_follows_the_base_that_leads_to_moonmodule_past_a_mixin():
    bases = {"Bars": ["ListSource", "AudioBase"], "AudioBase": ["EffectBase"], "EffectBase": ["MoonModule"], "ListSource": []}
    assert chain("Bars", bases) == ["AudioBase", "EffectBase", "MoonModule"]
    assert chain("ListSource", bases) == [] and chain("Unknown", bases) == []


def test_every_base_in_a_chain_gets_an_entry_with_an_empty_type(tmp_path):
    sources = {"src/m.h": "class MoonModule {\n};\n", "src/e.h": "class EffectBase : public MoonModule {\n};\n",
               "src/a.h": "class A : public EffectBase {\n};\n"}
    mapped = build_map([("A", "A")], sources, [])
    assert mapped["A"]["chain"] == ["EffectBase", "MoonModule"]
    assert (mapped["EffectBase"]["type"], mapped["EffectBase"]["chain"], mapped["EffectBase"]["files"]) == ("", ["MoonModule"], ["src/e.h"])
    assert mapped["MoonModule"]["chain"] == [] and mapped["A"]["names"] == []


def test_a_destructor_override_is_an_override_and_no_addition():
    body = class_body("class L : public B {\npublic:\n  ~L() override;\n  void tick() override;\n  int count() const;\n};", "L")
    assert members(body) == {"overrides": ["~L", "tick"], "additions": ["count"]}


def test_each_overload_keeps_its_own_complexity_in_source_order(tmp_path):
    code = "class A {\npublic:\n  bool waiting() { return p; }\n  bool waiting(int t) { return t && t == p; }\n};\n"
    funcs = [{"file": "src/a.h", "name": "A::waiting", "ccn": 2, "start": 4}, {"file": "src/a.h", "name": "A::waiting", "ccn": 1, "start": 3}]
    mapped = build_map([("A", "A")], {"src/a.h": code}, funcs)
    assert mapped["A"]["additions"] == [{"name": "waiting", "complexity": 1}, {"name": "waiting", "complexity": 2}]
