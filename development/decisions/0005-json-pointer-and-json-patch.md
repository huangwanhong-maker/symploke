# 0005. JSON Pointer And JSON Patch

- **Status:** Accepted, provisionally
- **Date:** 2026-12-02
- **Decided by:** Claude, for the infrastructure's revision of groups (thesmos's decision 0016), at the author's direction to make the design it thinks best; within decision 0002.

## 1. Context

thesmos keeps a group's charter as a JSON document and lets the group amend any part of it. An amendment must say exactly what it changes, be refused whole when it no longer fits the document it was drafted against, and be the difference between two documents that a page can show. JSON Pointer (RFC 6901) and JSON Patch (RFC 6902) are the standards for this. They name no vocabulary and no object, and symploke already holds the JSON values every sibling reads (`jsonld/json.hpp`), so the general method belongs here.

## 2. Decision

1. **`jsonld/patch.hpp`,** beside `json.hpp`, on the same values: `pointer_tokens`, `pointer_of`, `at` (RFC 6901); `patch` (RFC 6902, the six operations, applied whole or not at all, the failing operation named); `patched_members` (the members of the root a patch changes); and `diff` (a patch turning one document into another, guarded on request by a test before each removal and replacement).
2. **Exact or refused.** An operation object that names a member twice is refused (RFC 6902 Appendix A.13 notes that JSON gives it no standard reading). An index is written as RFC 6901 §4 writes it.
3. **Checks are held to the standards' own examples:** the table of RFC 6901 §5 and the sixteen examples of RFC 6902 Appendix A, copied from the RFC texts with their digests, then properties that follow from the definitions, on random documents.

## 3. Alternatives Considered

- **In thesmos.** It would work, and the next library that amends a document would write it again.
- **JSON Merge Patch (RFC 7396).** It cannot change one element of a list, and a charter's choice rules and norms of access are lists.
- **A new module.** The header is small and stands on `json.hpp` alone; a module of its own would add a target for one file. It keeps a check program of its own.

## 4. Consequences

- symploke has a second check of its module `jsonld`, `check_symploke_patch` (34 checks; 142 in the library).
- thesmos amends charters by patch (its decision 0016).
