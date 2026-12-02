// Checks of JSON Pointer and JSON Patch (patch.hpp), held to the standards' own examples: the table of RFC 6901 §5 and the sixteen
// examples of RFC 6902 Appendix A, copied from the texts at https://www.rfc-editor.org/rfc/rfc6901.txt (SHA-256 12f9f4fc…e49da) and
// https://www.rfc-editor.org/rfc/rfc6902.txt (SHA-256 ded8fa17…1eed4), retrieved 2026-12-02; then to what follows from the
// definitions: a patch applied whole or not at all, indexes as §4 of RFC 6901 writes them, and diff(a, b) turning a into b on random
// documents, guarded or not.

#include <symploke/jsonld/patch.hpp>

#include <calx/verification/check.hpp>

#include <cstdint>
#include <string>
#include <vector>

using namespace symploke;
using jsonld::Json;

namespace {

// A small generator of its own, so that the documents are the same on every machine.
struct Draw {
  std::uint64_t s = 0x9E3779B97F4A7C15ull;
  std::uint64_t next() {
    s ^= s << 13, s ^= s >> 7, s ^= s << 17;
    return s;
  }
  std::size_t below(std::size_t n) { return static_cast<std::size_t>(next() % n); }
};

Json random_value(Draw& d, int depth) {
  const std::size_t kind = d.below(depth <= 0 ? 4 : 6);
  static const char* words[] = {"a", "b", "c", "a/b", "m~n", "", "k l", "0", "1", "-"};
  switch (kind) {
    case 0: return Json::null_value();
    case 1: return Json::boolean(d.below(2) == 0);
    case 2: {
      const double x = static_cast<double>(d.below(7));
      return Json::num(x, std::to_string(static_cast<int>(x)));
    }
    case 3: return Json::string(words[d.below(10)]);
    case 4: {
      Json a = Json::array();
      for (std::size_t n = d.below(5); n > 0; n--) a.items.push_back(random_value(d, depth - 1));
      return a;
    }
    default: {
      Json o = Json::object();
      for (std::size_t n = d.below(5); n > 0; n--) o.set(words[d.below(10)], random_value(d, depth - 1));
      return o;
    }
  }
}

// A document near another: a few of its places changed, removed or added to.
Json nearby(const Json& v, Draw& d, int depth) {
  if (d.below(6) == 0) return random_value(d, depth);
  if (v.is_array()) {
    Json a = Json::array();
    for (const auto& x : v.items) {
      if (d.below(7) == 0) continue;
      a.items.push_back(nearby(x, d, depth - 1));
      if (d.below(7) == 0) a.items.push_back(random_value(d, depth - 1));
    }
    if (d.below(5) == 0) a.items.insert(a.items.begin(), random_value(d, depth - 1));
    return a;
  }
  if (v.is_object()) {
    Json o = Json::object();
    for (const auto& [k, x] : v.members)
      if (d.below(7) != 0) o.set(k, nearby(x, d, depth - 1));
    if (d.below(4) == 0) o.set("added", random_value(d, depth - 1));
    return o;
  }
  return v;
}

struct Example {
  const char* name;
  const char* target;
  const char* patch;
  const char* result;  // empty: the patch is refused
};

}  // namespace

int main() {
  calx::verification::Suite s;

  // ---- JSON Pointer: RFC 6901 §5 ---------------------------------------------------------------------------------------------
  {
    const Json doc = jsonld::parse(R"json({
      "foo": ["bar", "baz"],
      "": 0,
      "a/b": 1,
      "c%d": 2,
      "e^f": 3,
      "g|h": 4,
      "i\\j": 5,
      "k\"l": 6,
      " ": 7,
      "m~n": 8
   })json");
    const std::vector<std::pair<std::string, std::string>> table = {
        {"/foo", "[\"bar\",\"baz\"]"}, {"/foo/0", "\"bar\""}, {"/", "0"},      {"/a~1b", "1"},  {"/c%d", "2"}, {"/e^f", "3"},
        {"/g|h", "4"},                 {"/i\\j", "5"},        {"/k\"l", "6"}, {"/ ", "7"},     {"/m~0n", "8"}};
    std::size_t right = 0;
    std::string wrong;
    for (const auto& [pointer, value] : table) {
      const Json* v = jsonld::at(doc, pointer);
      if (v && jsonld::dump(*v) == value) right++;
      else wrong += pointer + " ";
    }
    s.require("pointer: the eleven pointers of RFC 6901 §5 name the values the standard gives", right == table.size(), wrong);
    const Json* whole = jsonld::at(doc, "");
    s.require("pointer: the empty pointer names the whole document", whole == &doc);
    s.require("pointer: \"~01\" is read as \"~1\", the substitutions made in the standard's order",
              jsonld::pointer_tokens("/~01") == std::vector<std::string>{"~1"} && jsonld::pointer_tokens("/~10") == std::vector<std::string>{"/0"});
    s.require("pointer: a text that does not begin with \"/\", and a \"~\" followed by neither 0 nor 1, are no pointers",
              !jsonld::pointer_tokens("foo") && !jsonld::pointer_tokens("/a~") && !jsonld::pointer_tokens("/a~2b"));
    s.require("pointer: tokens written back escape \"~\" before \"/\", and read again as they were",
              jsonld::pointer_of({"a/b", "m~n", "", "~1"}) == "/a~1b/m~0n//~01" && jsonld::pointer_tokens("/a~1b/m~0n//~01") == std::vector<std::string>{"a/b", "m~n", "", "~1"});
    s.require("pointer: an index is written without a leading zero, and \"-\" names no element",
              !jsonld::at(doc, "/foo/01") && !jsonld::at(doc, "/foo/-") && !jsonld::at(doc, "/foo/2") && !jsonld::at(doc, "/foo/x") && jsonld::at(doc, "/foo/1"));
    s.require("pointer: a name borne by two members names nothing", !jsonld::at(jsonld::parse(R"({"a": 1, "a": 2})"), "/a"));
  }

  // ---- JSON Patch: RFC 6902 Appendix A ---------------------------------------------------------------------------------------
  {
    const std::vector<Example> examples = {
        {"A.1 adding an object member", R"({ "foo": "bar"})", R"([ { "op": "add", "path": "/baz", "value": "qux" } ])", R"({ "baz": "qux", "foo": "bar" })"},
        {"A.2 adding an array element", R"({ "foo": [ "bar", "baz" ] })", R"([ { "op": "add", "path": "/foo/1", "value": "qux" } ])", R"({ "foo": [ "bar", "qux", "baz" ] })"},
        {"A.3 removing an object member", R"({ "baz": "qux", "foo": "bar" })", R"([ { "op": "remove", "path": "/baz" } ])", R"({ "foo": "bar" })"},
        {"A.4 removing an array element", R"({ "foo": [ "bar", "qux", "baz" ] })", R"([ { "op": "remove", "path": "/foo/1" } ])", R"({ "foo": [ "bar", "baz" ] })"},
        {"A.5 replacing a value", R"({ "baz": "qux", "foo": "bar" })", R"([ { "op": "replace", "path": "/baz", "value": "boo" } ])", R"({ "baz": "boo", "foo": "bar" })"},
        {"A.6 moving a value", R"({ "foo": { "bar": "baz", "waldo": "fred" }, "qux": { "corge": "grault" } })", R"([ { "op": "move", "from": "/foo/waldo", "path": "/qux/thud" } ])",
         R"({ "foo": { "bar": "baz" }, "qux": { "corge": "grault", "thud": "fred" } })"},
        {"A.7 moving an array element", R"({ "foo": [ "all", "grass", "cows", "eat" ] })", R"([ { "op": "move", "from": "/foo/1", "path": "/foo/3" } ])",
         R"({ "foo": [ "all", "cows", "eat", "grass" ] })"},
        {"A.8 testing a value: success", R"({ "baz": "qux", "foo": [ "a", 2, "c" ] })",
         R"([ { "op": "test", "path": "/baz", "value": "qux" }, { "op": "test", "path": "/foo/1", "value": 2 } ])", R"({ "baz": "qux", "foo": [ "a", 2, "c" ] })"},
        {"A.9 testing a value: error", R"({ "baz": "qux" })", R"([ { "op": "test", "path": "/baz", "value": "bar" } ])", ""},
        {"A.10 adding a nested member object", R"({ "foo": "bar" })", R"([ { "op": "add", "path": "/child", "value": { "grandchild": { } } } ])",
         R"({ "foo": "bar", "child": { "grandchild": { } } })"},
        {"A.11 ignoring unrecognized elements", R"({ "foo": "bar" })", R"([ { "op": "add", "path": "/baz", "value": "qux", "xyz": 123 } ])", R"({ "foo": "bar", "baz": "qux" })"},
        {"A.12 adding to a nonexistent target", R"({ "foo": "bar" })", R"([ { "op": "add", "path": "/baz/bat", "value": "qux" } ])", ""},
        {"A.13 invalid JSON Patch document", R"({ "foo": "bar" })", R"([ { "op": "add", "path": "/baz", "value": "qux", "op": "remove" } ])", ""},
        {"A.14 ~ escape ordering", R"({ "/": 9, "~1": 10 })", R"([ {"op": "test", "path": "/~01", "value": 10} ])", R"({ "/": 9, "~1": 10 })"},
        {"A.15 comparing strings and numbers", R"({ "/": 9, "~1": 10 })", R"([ {"op": "test", "path": "/~01", "value": "10"} ])", ""},
        {"A.16 adding an array value", R"({ "foo": ["bar"] })", R"([ { "op": "add", "path": "/foo/-", "value": ["abc", "def"] } ])", R"({ "foo": ["bar", ["abc", "def"]] })"},
    };
    for (const Example& e : examples) {
      const Json target = jsonld::parse(e.target);
      const jsonld::Patched r = jsonld::patch(target, jsonld::parse(e.patch));
      const bool refused = std::string(e.result).empty();
      const bool right = refused ? !r.ok && !r.error.empty() : r.ok && jsonld::same(r.value, jsonld::parse(e.result));
      s.require(std::string("patch: RFC 6902 ") + e.name, right, right ? (refused ? r.error : "") : (r.ok ? jsonld::dump(r.value) : r.error));
    }
  }

  // ---- What follows from the definitions -------------------------------------------------------------------------------------
  {
    const Json doc = jsonld::parse(R"({"a": [1, 2, 3], "b": {"c": true}})");
    const jsonld::Patched r = jsonld::patch(doc, jsonld::parse(R"([{"op": "add", "path": "/a/-", "value": 4}, {"op": "remove", "path": "/b/c"}, {"op": "replace", "path": "/b/d", "value": 0}])"));
    s.require("patch: applied whole or not at all, the operation that fails named", !r.ok && r.operation == 2 && jsonld::same(doc, jsonld::parse(R"({"a": [1, 2, 3], "b": {"c": true}})")), r.error);
    auto fails = [&](const char* p) { return !jsonld::patch(doc, jsonld::parse(p)).ok; };
    s.require("patch: an index beyond the end, a leading zero, a removal at \"-\" and of what is absent are refused",
              fails(R"([{"op": "add", "path": "/a/4", "value": 0}])") && fails(R"([{"op": "add", "path": "/a/01", "value": 0}])") && fails(R"([{"op": "remove", "path": "/a/-"}])") &&
                  fails(R"([{"op": "remove", "path": "/x"}])") && fails(R"([{"op": "replace", "path": "/x", "value": 1}])") && !fails(R"([{"op": "add", "path": "/a/3", "value": 0}])"));
    s.require("patch: an operation lacking its path, its value or its from, an unknown operation and a patch that is no array are refused",
              fails(R"([{"op": "add", "value": 0}])") && fails(R"([{"op": "add", "path": "/x"}])") && fails(R"([{"op": "move", "path": "/x"}])") &&
                  fails(R"([{"op": "increment", "path": "/a/0"}])") && fails(R"({"op": "remove", "path": "/a"})") && fails(R"([{"op": "remove", "path": "a"}])"));
    s.require("patch: a value is not moved into itself, and is copied where the patch says",
              fails(R"([{"op": "move", "from": "/b", "path": "/b/c/d"}])") &&
                  jsonld::same(jsonld::patch(doc, jsonld::parse(R"([{"op": "copy", "from": "/a/0", "path": "/b/e"}])")).value, jsonld::parse(R"({"a": [1, 2, 3], "b": {"c": true, "e": 1}})")));
    const jsonld::Patched whole = jsonld::patch(doc, jsonld::parse(R"([{"op": "add", "path": "", "value": [7]}])"));
    s.require("patch: an addition at the root replaces the document", whole.ok && jsonld::dump(whole.value) == "[7]");
    const auto members = jsonld::patched_members(jsonld::parse(
        R"([{"op": "test", "path": "/t/x", "value": 1}, {"op": "add", "path": "/a/-", "value": 4}, {"op": "move", "from": "/b/c", "path": "/a/0"}, {"op": "remove", "path": "/k~1l/m"}])"));
    s.require("patch: the members a patch changes are those of its paths and of what it moves from, a test changing none",
              members && *members == std::vector<std::string>{"a", "b", "k/l"});
  }
  {
    Draw d;
    std::size_t turned = 0, guarded_turned = 0, guarded_refused = 0, changed = 0;
    std::string bad;
    const std::size_t runs = 400;
    for (std::size_t k = 0; k < runs; k++) {
      const Json a = random_value(d, 4), b = k % 3 == 0 ? random_value(d, 4) : nearby(a, d, 4);
      const jsonld::Patched plain = jsonld::patch(a, jsonld::diff(a, b));
      if (plain.ok && jsonld::same(plain.value, b)) turned++;
      else if (bad.empty()) bad = jsonld::dump(a) + " to " + jsonld::dump(b) + ": " + plain.error;
      const Json g = jsonld::diff(a, b, true);
      const jsonld::Patched guarded = jsonld::patch(a, g);
      if (guarded.ok && jsonld::same(guarded.value, b)) guarded_turned++;
      // The same guarded difference put to a document that no longer holds what it was taken from: where it tests anything, it is
      // refused or leaves that document as b in every place it wrote.
      if (!jsonld::same(a, b)) {
        changed++;
        const Json other = Json::string("something else altogether");
        if (!jsonld::patch(other, g).ok) guarded_refused++;
      }
    }
    s.require("diff: on 400 random pairs of documents, the difference turns the first into the second", turned == runs, bad);
    s.require("diff: guarded, it turns the first into the second all the same", guarded_turned == runs, guarded_turned == runs ? "" : std::to_string(guarded_turned));
    s.require("diff: guarded, it is refused on a document that does not hold what it was taken from", changed > 0 && guarded_refused == changed,
              std::to_string(guarded_refused) + " of " + std::to_string(changed));
    const Json same_doc = jsonld::parse(R"({"a": [1, {"b": null}]})");
    s.require("diff: two equal documents differ by the empty patch", jsonld::diff(same_doc, same_doc).items.empty());
    const Json grown = jsonld::diff(jsonld::parse(R"({"norms": [{"n": 1}, {"n": 2}]})"), jsonld::parse(R"({"norms": [{"n": 1}, {"n": 2}, {"n": 3}]})"));
    s.require("diff: an element appended to a list is one addition at its place", jsonld::dump(grown) == R"([{"op":"add","path":"/norms/2","value":{"n":3}}])", jsonld::dump(grown));
  }
  return s.done();
}
