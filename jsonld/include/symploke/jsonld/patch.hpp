// JSON Pointer and JSON Patch on the values of json.hpp.
//
//   - JSON Pointer (RFC 6901, 2013): a string of reference tokens, each begun by "/", that names one value inside a document.
//     In a token "~1" is read as "/" and then "~0" as "~" (§4), so that "~01" is "~1". An array is entered by an index written
//     without leading zeros, or by "-", the place after its last element, which names no value.
//   - JSON Patch (RFC 6902, 2013): a list of operations (add, remove, replace, move, copy, test), each on the value a pointer
//     names, applied in order. A patch is applied whole or not at all (§5): the first operation that cannot be carried out
//     leaves the document as it was, and the answer says which operation it was and why.
//   - diff(a, b): a patch that turns a into b, by members for objects and by a common head and tail for arrays; guarded, each
//     removal and replacement is preceded by a test of the value it expects, so that the patch applies only to a document that
//     still holds what the difference was taken from.
//
// A document that departs from either standard is refused with the reason (an operation object that names a member twice among
// them: RFC 6902 Appendix A.13 notes that JSON gives no standard reading of it).

#pragma once

#include <symploke/jsonld/json.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace symploke::jsonld {

// ---- JSON Pointer (RFC 6901) ---------------------------------------------------------------------------------------------------

// A pointer's reference tokens, each unescaped; nothing when the text is no pointer (it is empty, or begins with "/"; a "~" is
// followed by "0" or "1").
inline std::optional<std::vector<std::string>> pointer_tokens(std::string_view pointer) {
  std::vector<std::string> out;
  if (pointer.empty()) return out;
  if (pointer.front() != '/') return std::nullopt;
  std::string token;
  for (std::size_t i = 1; i <= pointer.size(); i++) {
    if (i == pointer.size() || pointer[i] == '/') {
      out.push_back(std::move(token));
      token.clear();
      continue;
    }
    if (pointer[i] != '~') {
      token += pointer[i];
      continue;
    }
    if (i + 1 >= pointer.size() || (pointer[i + 1] != '0' && pointer[i + 1] != '1')) return std::nullopt;
    token += pointer[i + 1] == '1' ? '/' : '~';
    i++;
  }
  return out;
}

// A reference token escaped ("~" as "~0", then "/" as "~1"), and the pointer of a list of tokens.
inline std::string escaped_token(std::string_view token) {
  std::string out;
  for (const char c : token) {
    if (c == '~') out += "~0";
    else if (c == '/') out += "~1";
    else out += c;
  }
  return out;
}
inline std::string pointer_of(const std::vector<std::string>& tokens) {
  std::string out;
  for (const auto& t : tokens) out += "/" + escaped_token(t);
  return out;
}

// An array index as a token writes it: "0", or digits with no leading zero (RFC 6901 §4); nothing otherwise.
inline std::optional<std::size_t> array_index(std::string_view token) {
  if (token.empty() || token.size() > 18 || (token.size() > 1 && token.front() == '0')) return std::nullopt;
  std::size_t n = 0;
  for (const char c : token) {
    if (c < '0' || c > '9') return std::nullopt;
    n = n * 10 + static_cast<std::size_t>(c - '0');
  }
  return n;
}

namespace detail {
template <class J>
J* resolve(J& doc, const std::vector<std::string>& tokens, std::size_t upto) {
  J* at = &doc;
  for (std::size_t k = 0; k < upto; k++) {
    if (at->is_object()) {
      J* next = nullptr;
      std::size_t found = 0;
      for (auto& [name, v] : at->members)
        if (name == tokens[k]) next = &v, found++;
      if (found != 1) return nullptr;  // absent, or a name that is not unique, which names nothing (RFC 6901 §4)
      at = next;
    } else if (at->is_array()) {
      const auto i = array_index(tokens[k]);
      if (!i || *i >= at->items.size()) return nullptr;
      at = &at->items[*i];
    } else
      return nullptr;
  }
  return at;
}
}  // namespace detail

// The value a pointer names in a document, or nothing when it names none.
inline const Json* at(const Json& doc, std::string_view pointer) {
  const auto tokens = pointer_tokens(pointer);
  return tokens ? detail::resolve(doc, *tokens, tokens->size()) : nullptr;
}
inline Json* at(Json& doc, std::string_view pointer) {
  const auto tokens = pointer_tokens(pointer);
  return tokens ? detail::resolve(doc, *tokens, tokens->size()) : nullptr;
}

// ---- JSON Patch (RFC 6902) -----------------------------------------------------------------------------------------------------

struct Patched {
  bool ok = false;
  Json value;                 // the document patched, when ok
  std::size_t operation = 0;  // the operation that could not be carried out (from 0), when not
  std::string error;
};

namespace detail {

// Adds a value at a location (RFC 6902 §4.1): the root replaced; an object's member set; an array's element inserted before the
// index, or appended at its size or at "-". Returns why it cannot be.
inline std::string add_at(Json& doc, const std::vector<std::string>& tokens, Json value) {
  if (tokens.empty()) {
    doc = std::move(value);
    return {};
  }
  Json* parent = resolve(doc, tokens, tokens.size() - 1);
  if (!parent) return "the location's parent does not exist";
  const std::string& last = tokens.back();
  if (parent->is_object()) {
    parent->set(last, std::move(value));
    return {};
  }
  if (parent->is_array()) {
    if (last == "-") {
      parent->items.push_back(std::move(value));
      return {};
    }
    const auto i = array_index(last);
    if (!i) return "\"" + last + "\" is no index of an array";
    if (*i > parent->items.size()) return "the index " + last + " is beyond the end of the array";
    parent->items.insert(parent->items.begin() + static_cast<std::ptrdiff_t>(*i), std::move(value));
    return {};
  }
  return "the location's parent is neither an object nor an array";
}

// Removes the value at a location (§4.2), which must exist; gives it back.
inline std::string remove_at(Json& doc, const std::vector<std::string>& tokens, Json* removed = nullptr) {
  if (tokens.empty()) return "the whole document is not removed";
  Json* parent = resolve(doc, tokens, tokens.size() - 1);
  if (!parent || !resolve(doc, tokens, tokens.size())) return "the location does not exist";
  const std::string& last = tokens.back();
  if (parent->is_object()) {
    if (removed) *removed = *parent->get(last);
    parent->erase(last);
  } else {
    const std::size_t i = *array_index(last);
    if (removed) *removed = parent->items[i];
    parent->items.erase(parent->items.begin() + static_cast<std::ptrdiff_t>(i));
  }
  return {};
}

inline std::string member_text(const Json& op, std::string_view name, std::string& out) {
  const Json* v = op.get(name);
  if (!v) return "the operation has no \"" + std::string(name) + "\"";
  if (!v->is_string()) return "the operation's \"" + std::string(name) + "\" is no string";
  out = v->text;
  return {};
}

inline std::string apply_one(Json& doc, const Json& op) {
  if (!op.is_object()) return "an operation is an object";
  for (std::size_t i = 0; i < op.members.size(); i++)
    for (std::size_t j = i + 1; j < op.members.size(); j++)
      if (op.members[i].first == op.members[j].first) return "the operation names \"" + op.members[i].first + "\" twice";
  std::string name, path, from;
  if (const std::string why = member_text(op, "op", name); !why.empty()) return why;
  if (const std::string why = member_text(op, "path", path); !why.empty()) return why;
  const auto tokens = pointer_tokens(path);
  if (!tokens) return "\"" + path + "\" is no JSON Pointer";
  const Json* value = op.get("value");
  if (name == "add" || name == "replace" || name == "test")
    if (!value) return "the operation " + name + " has no \"value\"";
  std::optional<std::vector<std::string>> source;
  if (name == "move" || name == "copy") {
    if (const std::string why = member_text(op, "from", from); !why.empty()) return why;
    source = pointer_tokens(from);
    if (!source) return "\"" + from + "\" is no JSON Pointer";
  }
  if (name == "add") return add_at(doc, *tokens, *value);
  if (name == "remove") return remove_at(doc, *tokens);
  if (name == "replace") {
    Json* target = resolve(doc, *tokens, tokens->size());
    if (!target) return "the location does not exist";
    *target = *value;
    return {};
  }
  if (name == "test") {
    const Json* target = resolve(doc, *tokens, tokens->size());
    if (!target) return "the location does not exist";
    return same(*target, *value) ? std::string() : "the value at " + (path.empty() ? std::string("the root") : path) + " is " + dump(*target) + ", not " + dump(*value);
  }
  if (name == "move") {
    // A location is not moved into one of its own children (§4.4).
    if (source->size() < tokens->size() && std::equal(source->begin(), source->end(), tokens->begin())) return "a value is not moved into itself";
    Json taken;
    if (const std::string why = remove_at(doc, *source, &taken); !why.empty()) return "from " + from + ": " + why;
    return add_at(doc, *tokens, std::move(taken));
  }
  if (name == "copy") {
    const Json* target = resolve(doc, *source, source->size());
    if (!target) return "from " + from + ": the location does not exist";
    Json taken = *target;
    return add_at(doc, *tokens, std::move(taken));
  }
  return "\"" + name + "\" is no operation of JSON Patch";
}

}  // namespace detail

// A document patched: every operation carried out in order, or the document as it was with the first operation that failed.
inline Patched patch(const Json& doc, const Json& operations) {
  Patched out;
  if (!operations.is_array()) {
    out.error = "a JSON Patch is an array of operations";
    return out;
  }
  Json work = doc;
  for (std::size_t k = 0; k < operations.items.size(); k++)
    if (const std::string why = detail::apply_one(work, operations.items[k]); !why.empty()) {
      out.operation = k, out.error = why;
      return out;
    }
  out.ok = true, out.value = std::move(work);
  return out;
}

// The first reference tokens of the locations a patch writes to or removes (those of "path", and of "from" for a move), in the
// order met and each once; nothing when the patch does not read as one. A test names no location it changes. The root, named by
// the empty pointer, is given as the empty token.
inline std::optional<std::vector<std::string>> patched_members(const Json& operations) {
  std::vector<std::string> out;
  if (!operations.is_array()) return std::nullopt;
  auto note = [&](const Json* p) {
    if (!p || !p->is_string()) return false;
    const auto tokens = pointer_tokens(p->text);
    if (!tokens) return false;
    const std::string first = tokens->empty() ? std::string() : tokens->front();
    if (std::find(out.begin(), out.end(), first) == out.end()) out.push_back(first);
    return true;
  };
  for (const Json& op : operations.items) {
    const Json* name = op.is_object() ? op.get("op") : nullptr;
    if (!name || !name->is_string()) return std::nullopt;
    if (name->text == "test") continue;
    if (!note(op.get("path"))) return std::nullopt;
    if (name->text == "move" && !note(op.get("from"))) return std::nullopt;
  }
  return out;
}

// ---- The difference of two documents -------------------------------------------------------------------------------------------

namespace detail {
inline Json operation(const char* op, const std::string& path, const Json* value = nullptr) {
  Json o = Json::object();
  o.set("op", Json::string(op));
  o.set("path", Json::string(path));
  if (value) o.set("value", *value);
  return o;
}
inline void differ(const Json& a, const Json& b, const std::string& path, bool guarded, std::vector<Json>& out) {
  if (same(a, b)) return;
  if (a.is_object() && b.is_object()) {
    for (const auto& [name, v] : a.members) {
      const std::string at = path + "/" + escaped_token(name);
      if (const Json* w = b.get(name)) differ(v, *w, at, guarded, out);
      else {
        if (guarded) out.push_back(operation("test", at, &v));
        out.push_back(operation("remove", at));
      }
    }
    for (const auto& [name, w] : b.members)
      if (!a.has(name)) out.push_back(operation("add", path + "/" + escaped_token(name), &w));
    return;
  }
  if (a.is_array() && b.is_array()) {
    // The common head and the common tail stand; between them, places are compared one by one while both have them, then the
    // rest of the old is removed from its end backwards, or the rest of the new is inserted in order.
    std::size_t head = 0;
    while (head < a.items.size() && head < b.items.size() && same(a.items[head], b.items[head])) head++;
    std::size_t tail = 0;
    while (tail < a.items.size() - head && tail < b.items.size() - head && same(a.items[a.items.size() - 1 - tail], b.items[b.items.size() - 1 - tail])) tail++;
    const std::size_t old_mid = a.items.size() - head - tail, new_mid = b.items.size() - head - tail;
    const std::size_t both = std::min(old_mid, new_mid);
    for (std::size_t k = 0; k < both; k++) differ(a.items[head + k], b.items[head + k], path + "/" + std::to_string(head + k), guarded, out);
    for (std::size_t k = old_mid; k > both; k--) {
      const std::string at = path + "/" + std::to_string(head + k - 1);
      if (guarded) out.push_back(operation("test", at, &a.items[head + k - 1]));
      out.push_back(operation("remove", at));
    }
    for (std::size_t k = both; k < new_mid; k++) out.push_back(operation("add", path + "/" + std::to_string(head + k), &b.items[head + k]));
    return;
  }
  if (guarded) out.push_back(operation("test", path, &a));
  out.push_back(operation("replace", path, &b));
}
}  // namespace detail

// A patch that turns `a` into `b`: patch(a, diff(a, b)) is b. Guarded, it also tests each value it removes or replaces.
inline Json diff(const Json& a, const Json& b, bool guarded = false) {
  std::vector<Json> out;
  detail::differ(a, b, "", guarded, out);
  return Json::array(std::move(out));
}

}  // namespace symploke::jsonld
