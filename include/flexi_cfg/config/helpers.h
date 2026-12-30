#pragma once

#include <memory>
#include <span>
#include <string>
#include <unordered_set>

#include "flexi_cfg/config/classes.h"

namespace flexi_cfg::config {
// Create a set of traits for acceptable containers for holding elements of type `kList`. We define
// an implementation for the possible types here, but the actual trait is defined below.
namespace accepts_list_impl {
template <typename T>
struct accepts_list : std::false_type {};
template <typename T, std::size_t N>
struct accepts_list<std::array<T, N>> : std::true_type {};
template <typename... Args>
struct accepts_list<std::vector<Args...>> : std::true_type {};
}  // namespace accepts_list_impl

// This is the actual trait to be used. This allows us to decay the type so it will work for
// references, pointers, etc.
template <typename T>
struct accepts_list {
  static constexpr bool const value = accepts_list_impl::accepts_list<std::decay_t<T>>::value;
};

template <typename T>
inline constexpr bool accepts_list_v = accepts_list<T>::value;
}  // namespace flexi_cfg::config

namespace flexi_cfg::config::helpers {

auto isStructLike(const types::BasePtr& el) -> bool;

// Three cases to check for:
//   - Both are dictionaries     - This is okay
//   - Neither are dictionaries  - This is bad - even if the same value, we don't allow duplicates
//   - Only ones is a dictionary - Also bad. We can't handle this one
auto checkForErrors(const types::CfgMap& cfg1, const types::CfgMap& cfg2, const std::string& key)
    -> bool;

/// \brief Merges `src` into `dst` recursively, in place.
///
/// Keys only in `src` are appended to `dst` in `src`'s order. A key in both must name struct-likes
/// of the same type in each (see `checkForErrors`, which throws otherwise); their contents are
/// merged the same way. Struct nodes already in `dst` are modified, not copied.
void mergeNestedMapsInto(types::CfgMap& dst, const types::CfgMap& src);

/// \brief Returns `cfg1` with `cfg2` merged into it (see `mergeNestedMapsInto`).
///
/// The top-level map is a copy, but nested struct nodes are shared with `cfg1`, and those are
/// modified by the merge.
auto mergeNestedMaps(const types::CfgMap& cfg1, const types::CfgMap& cfg2) -> types::CfgMap;

auto structFromReference(std::shared_ptr<types::ConfigReference>& ref,
                         const std::shared_ptr<types::ConfigProto>& proto)
    -> std::shared_ptr<types::ConfigStruct>;

/// \brief Records `origin` on every node in `cfg` that was parsed out of one of `sources`.
///
/// This is how an `include` statement gets into the provenance of the values it pulled in: the
/// file a node came from is in `node->source`, but nothing in the node says which line of which
/// other file asked for that file. Called once per include, with `sources` holding the files that
/// include brought in, so a file included in turn accumulates one entry per level and its values
/// report the whole path back to the root.
void tagIncludeOrigins(const types::CfgMap& cfg, const std::unordered_set<std::string>& sources,
                       const types::BasePtr& origin);

/// \brief Replaces all uses of the VARs in 'ref_vars' within 'input'
/// \param[in] input - The string to replace VARs in
/// \param[in] ref_vars - All of the available 'ConfigVar's in the reference
/// \param[out] used_vars - If not null, receives the names of the VARs that were replaced
/// \return The resulting string, or std::nullopt if 'input' contains no VARs at all
auto replaceVarInStr(std::string input, const types::RefMap& ref_vars,
                     std::vector<std::string>* used_vars = nullptr) -> std::optional<std::string>;

/// \brief Finds all uses of 'ConfigVar' in the contents of a proto and replaces them
/// \param[in/out] cfg_map - Contents of a proto
/// \param[in] ref_vars - All of the available 'ConfigVar's in the reference
void replaceProtoVar(types::CfgMap& cfg_map, const types::RefMap& ref_vars);

auto getNestedConfig(const types::CfgMap& cfg, const std::vector<std::string>& keys)
    -> std::shared_ptr<types::ConfigStructLike>;

auto getNestedConfig(const types::CfgMap& cfg, const std::string& flat_key)
    -> std::shared_ptr<types::ConfigStructLike>;

auto getConfigValue(const types::CfgMap& cfg, const std::vector<std::string>& keys)
    -> types::BasePtr;

auto getConfigValue(const types::CfgMap& cfg, const std::shared_ptr<types::ConfigValueLookup>& var)
    -> types::BasePtr;

/// \brief Finds all ValueLookup objects and resolves them
void resolveVarRefs(const types::CfgMap& root, types::CfgMap& sub_tree,
                    const std::string& parent_key = "");

auto evaluateExpression(std::shared_ptr<types::ConfigExpression>& expression,
                        const std::string& key = "unknown") -> std::shared_ptr<types::ConfigValue>;

void evaluateExpressions(types::CfgMap& cfg, const std::string& parent_key = "");

auto unflatten(std::span<std::string> keys, const types::CfgMap& cfg) -> types::CfgMap;

/// \brief Turns a flat key/value pair into a nested structure
/// \param[in] flat_key - The dot-separated key
/// \param[in/out] cfg - The root of the existing data structure
void unflatten(const std::string& flat_key, types::CfgMap& cfg);

void cleanupConfig(types::CfgMap& cfg);

auto listElementValid(const std::shared_ptr<types::ConfigList>& list, types::Type type) -> bool;

}  // namespace flexi_cfg::config::helpers
