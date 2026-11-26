#ifndef APEX3_COMMON_APINAMES_H
#define APEX3_COMMON_APINAMES_H

#include <string>
#include <vector>

namespace apex3 {
namespace apinames {

// Single source of truth for the memorable `konu.eylem` API names.
// Old names stay working as aliases; docs/lint/new code use the canonical
// side of this table. Both engines register members through it so they can
// never drift apart.

// "string.indexOf" -> "text.pos". Returns the input when nothing is mapped.
std::string canonicalFor(const std::string& qualifiedName);

// Field part only: "string.indexOf" -> "pos". Empty when unmapped or when
// the canonical name is identical to the legacy one.
std::string canonicalFieldFor(const std::string& qualifiedName);

// Namespace part only: "string" -> "str" ("" when unchanged).
std::string canonicalNamespaceFor(const std::string& namespaceName);

// Aliases that point at the given canonical name (for `apex3 lint` / help).
std::vector<std::string> aliasesOf(const std::string& canonicalName);

// Lint helper: returns the canonical name when `qualifiedName` is a legacy
// alias, otherwise an empty string.
std::string suggestionFor(const std::string& qualifiedName);

// One alias entry, used by both engines to install canonical names.
struct Alias {
    std::string legacyField;       // e.g. "indexOf"
    std::string canonicalNamespace; // e.g. "str"
    std::string canonicalField;    // e.g. "pos"
};

// All aliases that originate from `legacyNamespace` (e.g. "string").
std::vector<Alias> aliasesForNamespace(const std::string& legacyNamespace);

// Unique legacy namespace prefixes that actually have field aliases. Both
// engines use this instead of a duplicated hand-written namespace list.
std::vector<std::string> allLegacyNamespaces();

// Full legacy -> canonical table (used by `apex3 help api`).
std::vector<std::pair<std::string, std::string> > allMappings();

// Canonical APIs that have no legacy source namespace. Both engines register
// these directly; help/lint/tools use this list so the names stay discoverable.
std::vector<std::string> allCanonicalNames();
bool isCanonicalName(const std::string& qualifiedName);

} // namespace apinames
} // namespace apex3

#endif // APEX3_COMMON_APINAMES_H
