#include <fmt/format.h>

#include <algorithm>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <range/v3/view/drop_last.hpp>
#include <span>
#include <string>
#include <unordered_set>

#include "flexi_cfg/config/actions.h"
#include "flexi_cfg/config/classes.h"
#include "flexi_cfg/config/exceptions.h"
#include "flexi_cfg/config/grammar.h"
#include "flexi_cfg/config/helpers.h"
#include "flexi_cfg/config/parser-internal.h"
#include "flexi_cfg/logger.h"
#include "flexi_cfg/math/actions.h"
#include "flexi_cfg/utils.h"

namespace {
constexpr bool CONFIG_HELPERS_DEBUG{false};
}

namespace flexi_cfg::config::helpers {

auto isStructLike(const types::BasePtr& el) -> bool {
  // TODO(miker2): Change this to be a `dynamic_pointer_cast`. As is, it's a bit of a maintenance
  // burden.
  return el->type == types::Type::kStruct || el->type == types::Type::kStructInProto ||
         el->type == types::Type::kProto || el->type == types::Type::kReference;
}

// Three cases to check for:
//   - Both are dictionaries     - This is okay
//   - Neither are dictionaries  - This is bad - even if the same value, we don't allow duplicates
//   - Only ones is a dictionary - Also bad. We can't handle this one
auto checkForErrors(const types::CfgMap& cfg1, const types::CfgMap& cfg2, const std::string& key)
    -> bool {
  const auto dict_count =
      static_cast<int>(isStructLike(cfg1.at(key))) + static_cast<int>(isStructLike(cfg2.at(key)));
  if (dict_count == 0) {  // Neither is a dictionary. We don't support duplicate keys
    THROW_EXCEPTION(DuplicateKeyException, "Duplicate key '{}' found at {} and {}!", key,
                    cfg1.at(key)->loc(), cfg2.at(key)->loc());
    // print(f"Found duplicate key: '{key}' with values '{dict1[key]}' and '{dict2[key]}'!!!")
  }
  if (dict_count == 1) {  // One dictionary, but not the other, can't merge these
    THROW_EXCEPTION(MismatchKeyException,
                    "Mismatch types for key '{}' found at {} and {}! Both keys must point to "
                    "structs, can't merge these.",
                    key, cfg1.at(key)->loc(), cfg2.at(key)->loc());
  }
  if (cfg1.at(key)->type != cfg2.at(key)->type) {
    THROW_EXCEPTION(MismatchTypeException,
                    "Types at key '{}' must match. cfg1 is '{}', cfg2 is '{}'.", key,
                    cfg1.at(key)->type, cfg2.at(key)->type);
  }
  return dict_count == 2;  // All good if both are dictionaries (for now);
}

void mergeNestedMapsInto(types::CfgMap& dst, const types::CfgMap& src) {
  // Validate every shared key before changing anything, in sorted order, so a config with several
  // conflicts at this level reports the same one it always has.
  std::vector<std::string> common_keys;
  for (const auto& kv : src) {
    if (dst.contains(kv.first)) {
      common_keys.push_back(kv.first);
    }
  }
  std::sort(common_keys.begin(), common_keys.end());
  for (const auto& k : common_keys) {
    checkForErrors(dst, src, k);
  }

  // Keys new to `dst` are appended in `src`'s order. A shared key keeps `dst`'s node, which
  // `checkForErrors` has established is a struct-like of the same type as `src`'s, and the two are
  // merged recursively.
  // NOTE: Only `contains`, `at` and `operator[]` are used on `dst`: they are hash lookups, whereas
  // `ordered_map::find` and `insert` also scan the whole key order to build an iterator.
  for (const auto& kv : src) {
    if (!dst.contains(kv.first)) {
      dst[kv.first] = kv.second;
      continue;
    }
    const auto& existing = dst.at(kv.first);
    if (isStructLike(existing) && isStructLike(kv.second)) {
      mergeNestedMapsInto(dynamic_pointer_cast<types::ConfigStructLike>(existing)->data,
                          dynamic_pointer_cast<types::ConfigStructLike>(kv.second)->data);
    }
  }
}

auto mergeNestedMaps(const types::CfgMap& cfg1, const types::CfgMap& cfg2) -> types::CfgMap {
  types::CfgMap cfg_out = cfg1;
  mergeNestedMapsInto(cfg_out, cfg2);
  return cfg_out;
}

namespace {
/// \brief Records the proto and reference a cloned value came from, all the way down.
///
/// A proto's direct children are not the only things it contributes: anything inside a nested
/// struct came from the proto just as much, and without this it would report no origin at all.
void tagProtoOrigins(const types::BasePtr& node, const types::BasePtr& proto,
                     const types::BasePtr& ref) {
  node->origins.push_back(proto);
  node->origins.push_back(ref);
  // Only plain structs are descended into. A nested reference owns its own subtree and is
  // resolved by its own call to structFromReference; tagging through it would put this reference
  // into the origins of nodes that reference still owns, which is a cycle -- the nodes keep it
  // alive and it keeps them alive, so the whole subtree leaks.
  if (node->type == types::Type::kStruct || node->type == types::Type::kStructInProto) {
    for (const auto& kv : dynamic_pointer_cast<types::ConfigStructLike>(node)->data) {
      tagProtoOrigins(kv.second, proto, ref);
    }
  }
}
}  // namespace

/// \brief Substitutes proto vars throughout a list, descending into nested lists.
///
/// A list inside a proto may hold VARs at any depth, so '[[$A], [2]]' has to be walked, not just
/// its top level.
template <typename ReplaceVar, typename ReplaceVarInStr>
void resolveListElements(const std::shared_ptr<types::ConfigList>& list, const std::string& key,
                         const ReplaceVar& replace_var, const ReplaceVarInStr& replace_var_in_str) {
  for (auto& e : list->data) {
    logger::trace("Element type: {}, data: {}", e->type, e);
    if (e->type == types::Type::kVar) {
      e = replace_var(e);
    } else if (e->type == types::Type::kString) {
      e = replace_var_in_str(e);
    } else if (e->type == types::Type::kList) {
      resolveListElements(dynamic_pointer_cast<types::ConfigList>(e), key, replace_var,
                          replace_var_in_str);
    }
    // Any other type is left alone.
    if (!helpers::listElementValid(list, e->type)) {
      THROW_EXCEPTION(InvalidTypeException,
                      "While resolving a reference in {} ({}), encountered an incorrect type. "
                      "Expected {}, but found {}",
                      key, list->loc(), list->list_element_type, e->type);
    }
  }
}

namespace {
/// \brief The recursive half of `tagIncludeOrigins`.
///
/// `seen` guards against tagging a node twice should the same node ever be reachable by two
/// routes; appending the same origin repeatedly would stutter the location text.
void tagIncludeOriginsImpl(const types::BasePtr& node,
                           const std::unordered_set<std::string>& sources,
                           const types::BasePtr& origin,
                           std::unordered_set<const types::ConfigBase*>& seen) {
  if (node == nullptr || !seen.insert(node.get()).second) {
    return;
  }
  if (sources.contains(node->source)) {
    node->origins.push_back(origin);
  }
  // Unlike tagProtoOrigins, this descends into references as well. That tagging had to stop at a
  // reference because the origin it pushed was the reference itself, which owns the nodes being
  // tagged -- a cycle, and a leak. `origin` here is a standalone node created for the include
  // statement; it owns nothing, so nothing below it can own it back.
  switch (node->type) {
    case types::Type::kReference: {
      for (const auto& kv : dynamic_pointer_cast<types::ConfigReference>(node)->ref_vars) {
        tagIncludeOriginsImpl(kv.second, sources, origin, seen);
      }
      [[fallthrough]];
    }
    case types::Type::kStruct:
    case types::Type::kStructInProto:
    case types::Type::kProto: {
      for (const auto& kv : dynamic_pointer_cast<types::ConfigStructLike>(node)->data) {
        tagIncludeOriginsImpl(kv.second, sources, origin, seen);
      }
      break;
    }
    case types::Type::kList: {
      for (const auto& e : dynamic_pointer_cast<types::ConfigList>(node)->data) {
        tagIncludeOriginsImpl(e, sources, origin, seen);
      }
      break;
    }
    default:
      break;
  }
}

/// \brief Rebuilds a struct that was declared inside a proto as an ordinary struct.
///
/// kStructInProto exists so that reference resolution knows to substitute proto vars inside it.
/// Once the proto has been instantiated the struct is an ordinary one, and keeping the
/// proto-only type stops it from merging with a struct written by hand -- the two are
/// structurally identical but compare unequal. ConfigBase::type is const, so the node is rebuilt
/// rather than retyped.
auto asPlainStruct(const types::BasePtr& node) -> types::BasePtr {
  if (!isStructLike(node)) {
    return node;
  }
  const auto struct_like = dynamic_pointer_cast<types::ConfigStructLike>(node);
  if (node->type != types::Type::kStructInProto) {
    // A reference nested in here keeps its own type; it is instantiated by its own call.
    for (const auto& kv : struct_like->data) {
      struct_like->data[kv.first] = asPlainStruct(kv.second);
    }
    return node;
  }
  auto plain = std::make_shared<types::ConfigStruct>(struct_like->name);
  plain->line = node->line;
  plain->source = node->source;
  plain->origins = node->origins;
  for (const auto& kv : struct_like->data) {
    plain->data[kv.first] = asPlainStruct(kv.second);
  }
  return plain;
}

}  // namespace

void tagIncludeOrigins(const types::CfgMap& cfg, const std::unordered_set<std::string>& sources,
                       const types::BasePtr& origin) {
  if (sources.empty()) {
    return;
  }
  std::unordered_set<const types::ConfigBase*> seen;
  for (const auto& kv : cfg) {
    tagIncludeOriginsImpl(kv.second, sources, origin, seen);
  }
}

auto structFromReference(std::shared_ptr<types::ConfigReference>& ref,
                         const std::shared_ptr<types::ConfigProto>& proto)
    -> std::shared_ptr<types::ConfigStruct> {
  // NOTE: This will not fill in any of the reference variables. It will only generate a struct from
  // an existing reference and proto object.

  // First, create the new struct based on the reference data.
  auto struct_out = std::make_shared<types::ConfigStruct>(ref->name);
  // The struct's shape is the proto's, so the proto's declaration is its own location, and the
  // reference that instantiated it is an origin -- the same reading the values it contributes get.
  struct_out->line = proto->line;
  struct_out->source = proto->source;
  // Populate origins for the new struct
  struct_out->origins = proto->origins; // Inherit origins from proto
  struct_out->origins.push_back(ref); // Add the reference itself to origins
  if (CONFIG_HELPERS_DEBUG) {
    logger::debug("New struct: \n{}", struct_out);
  }

  // Next, we need to copy the values from the proto into the reference (need a deep-copy here so
  // that modifying the `std::shared_ptr` objects copied into the reference don't affect those in
  // the proto.
  for (const auto& el : proto->data) {
    if (struct_out->data.contains(el.first) && proto->data.contains(el.first)) {
      checkForErrors(struct_out->data, proto->data, el.first);
    }
    // types::BasePtr value = el.second->clone();
    auto cloned_value = asPlainStruct(el.second->clone());
    tagProtoOrigins(cloned_value, proto, ref);
    struct_out->data[el.first] = cloned_value;
  }

  // Next, move the data from the reference to the struct:
  // Check to ensure there are no overlapping keys:
  for (const auto& el : ref->data) {
    if (struct_out->data.contains(el.first)) {
      checkForErrors(struct_out->data, ref->data, el.first);
    }
  }
  struct_out->data.merge(ref->data);
  if (CONFIG_HELPERS_DEBUG) {
    logger::debug("Data added: \n{}", struct_out);
  }

  return struct_out;
}

namespace {
// Variable substitution in strings, expressions and value lookups: one left-to-right scan for
// '$NAME' and '${NAME}'. What counts as a variable is decided by the grammar's own `config::VAR`
// rule, so it cannot drift from what the parser accepts.
//
// '${NAME}' must name a variable exactly. For '$NAME', the longest defined variable wins, so
// '$FOOBAR' is the variable '$FOOBAR', never '$FOO' followed by "BAR" (#182), and '$FOOZ' is left
// alone when only '$FOO' exists. The one exception: when the whole run of name characters is not
// a variable, a '_' may end the name early, so '$V0_suffix' and '$SHOULD_PASS' can still mean
// '$V0' and '$SHOULD' followed by text, as they always have.
//
// A variable that is not defined in `ref_vars`, or whose definition is not a value, is left as
// written so later stages can resolve it or report it.

/// \brief Where a '$NAME' or '${NAME}' token sits in the input.
struct VarToken {
  std::size_t name_begin;  ///< First character of NAME.
  std::size_t name_end;    ///< One past the last character of NAME.
  std::size_t token_end;   ///< One past the token, including any closing '}'.
  bool braced;
};

/// \brief Reads the token starting at the '$' found at `dollar`.
/// \return The token, or nothing if the '$' does not start a variable.
auto scanVar(const std::string& input, std::size_t dollar) -> std::optional<VarToken> {
  // A view over the rest of the string; nothing is copied or allocated. PEGTL generates the
  // matching code for `config::VAR` at compile time, so there is no parser object to keep around.
  peg::memory_input<peg::tracking_mode::lazy, peg::eol::lf_crlf, const char*> in(
      input.data() + dollar, input.data() + input.size(), "VAR");
  if (!peg::parse<config::VAR>(in)) {
    return std::nullopt;
  }
  const auto token_end = dollar + static_cast<std::size_t>(in.current() - (input.data() + dollar));
  // VAR matched, so the character after the '$' exists: '{' for '${NAME}', else NAME's first.
  const bool braced = input[dollar + 1] == '{';
  return VarToken{.name_begin = dollar + (braced ? 2 : 1),
                  .name_end = braced ? token_end - 1 : token_end,
                  .token_end = token_end,
                  .braced = braced};
}

/// \brief The value `key` is defined as, or null if it is undefined or not a value.
auto refVarValue(const types::RefMap& ref_vars, const std::string& key)
    -> std::shared_ptr<types::ConfigValue> {
  const auto it = ref_vars.find(key);
  return it != ref_vars.end() ? dynamic_pointer_cast<types::ConfigValue>(it->second) : nullptr;
}

/// \brief A variable chosen for a token: its name, its value (null if there is none to
/// substitute) and where the text it replaces ends.
struct ResolvedVar {
  std::string key;
  std::shared_ptr<types::ConfigValue> value;
  std::size_t token_end;
};

auto varKey(const std::string& input, std::size_t begin, std::size_t end) -> std::string {
  return std::string("$").append(input, begin, end - begin);
}

/// \brief Picks the variable a token names, applying the '_' fallback described above.
auto resolveVar(const std::string& input, const VarToken& token, const types::RefMap& ref_vars)
    -> ResolvedVar {
  ResolvedVar resolved{.key = varKey(input, token.name_begin, token.name_end),
                       .value = nullptr,
                       .token_end = token.token_end};
  resolved.value = refVarValue(ref_vars, resolved.key);
  if (token.braced || ref_vars.contains(resolved.key)) {
    return resolved;
  }
  // Fall back to the longest shorter name that ends just before a '_'.
  for (auto end = token.name_end - 1; end > token.name_begin; --end) {
    if (input[end] != '_') {
      continue;
    }
    auto shorter = varKey(input, token.name_begin, end);
    if (auto value = refVarValue(ref_vars, shorter); value != nullptr) {
      return {.key = std::move(shorter), .value = std::move(value), .token_end = end};
    }
  }
  return resolved;
}
}  // namespace

auto replaceVarInStr(std::string input, const types::RefMap& ref_vars,
                     std::vector<std::string>* used_vars) -> std::optional<std::string> {
  // Before doing any of this, maybe check if there is a "$" in v_value->value, otherwise, no
  // sense in doing this loop.
  const auto var_pos = input.find('$');
  if (var_pos == std::string::npos) {
    // No variables. Let's skip.
    logger::debug("No variables in '{}'. Skipping...", input);
    return std::nullopt;
  }

  std::string out;
  out.reserve(input.size());
  std::vector<std::string> used;
  std::size_t pos = 0;
  while (pos < input.size()) {
    const auto dollar = input.find('$', pos);
    out.append(input, pos, dollar == std::string::npos ? std::string::npos : dollar - pos);
    if (dollar == std::string::npos) {
      break;
    }
    const auto token = scanVar(input, dollar);
    if (!token.has_value()) {
      // Not a variable at all: keep the '$' and carry on after it.
      out.push_back('$');
      pos = dollar + 1;
      continue;
    }

    auto var = resolveVar(input, *token, ref_vars);
    if (var.value == nullptr) {
      logger::trace(" -- '{}' is not a value in the reference vars. Leaving it as is.",
                    input.substr(dollar, var.token_end - dollar));
      out.append(input, dollar, var.token_end - dollar);
    } else {
      // Strip off any leading or trailing quotes from the replacement value. If the replacement
      // value is not a string, this is a no-op.
      out.append(utils::trim(var.value->value, "\\\""));
      used.push_back(std::move(var.key));
    }
    pos = var.token_end;
  }
  logger::debug("out: {}", out);

  if (used_vars != nullptr) {
    // Each variable is reported once, in `ref_vars` order, however often and wherever it was used.
    std::sort(used.begin(), used.end());
    used.erase(std::unique(used.begin(), used.end()), used.end());
    used_vars->insert(used_vars->end(), used.begin(), used.end());
  }
  return out;
}

namespace {
/// \brief Copies `from`'s location onto `to`, unless `to` already has one of its own.
void inheritLocationIfMissing(types::ConfigBase& to, const types::ConfigBase& from) {
  if (to.line == 0 && to.source.empty()) {
    to.line = from.line;
    to.source = from.source;
  }
}
}  // namespace

/// \brief Finds all uses of 'ConfigVar' in the contents of a proto and replaces them
/// \param[in/out] cfg_map - Contents of a proto
/// \param[in] ref_vars - All of the available 'ConfigVar's in the reference
void replaceProtoVar(types::CfgMap& cfg_map, const types::RefMap& ref_vars) {
  // TODO(miker2): This is probably the *most* complex part of the entire config resolution
  // algorithm. Perhaps revisit to see if it can be simplified/clarified at all.
  logger::trace(
      "replaceProtoVars --- \n"
      "   {}\n"
      "  -- ref_vars: \n"
      "   {}\n"
      "  -- END --",
      cfg_map, ref_vars);

  auto str_contains_var = [](const std::string& str) {
    // Use the existing VAR grammar rule to check if any variables exist
    peg::memory_input in(str, "contains VAR?");
    config::ActionData state;
    // NOTE: 'peg::until' will consume everything until the rule 'config::VAR' matches. If
    // 'config::VAR' never matches, then 'parse' will return false, otherwise true
    const auto ret = internal::parseCore<peg::until<config::VAR>, config::action>(in, state);
    return ret;
  };

  for (const auto& kv : cfg_map) {
    const auto& k = kv.first;
    const auto& v = kv.second;
    if (CONFIG_HELPERS_DEBUG) {
      logger::trace("At: {} = {} | type: {}", k, v, v->type);
    }

    /// \brief A helper function for grabbing the correct ref_var from the map and returning it
    auto replace_var = [&ref_vars = std::as_const(ref_vars),
                        &k = std::as_const(k)](const types::BasePtr& v) {
      auto v_var = dynamic_pointer_cast<types::ConfigVar>(v);
      // Pull the value from the reference vars and add it to the structure.
      if (!ref_vars.contains(v_var->name)) {
        THROW_EXCEPTION(UndefinedReferenceVarException,
                        "Attempting to replace '{}' with undefined var: '{}' at {}.", k,
                        v_var->name, v->loc());
      }
      auto resolved_var = ref_vars.at(v_var->name)->clone();
      // The node being replaced already carries the proto and reference it came from; keep them,
      // then the $VAR itself, ahead of whatever the resolved value's own origins are.
      auto inherited = v->origins;
      inherited.push_back(v_var);
      resolved_var->origins.insert(resolved_var->origins.begin(), inherited.begin(),
                                   inherited.end());
      // If the resolved variable doesn't have location info, inherit from the original variable
      inheritLocationIfMissing(*resolved_var, *v_var);
      return resolved_var;
    };

    /// \brief A helper function for replacing VAR elements within a string
    auto replace_var_in_str = [&ref_vars = std::as_const(ref_vars)](const types::BasePtr& v) {
      auto v_value = dynamic_pointer_cast<types::ConfigValue>(v);

      auto out = replaceVarInStr(v_value->value, ref_vars);
      if (!out.has_value()) {
        // There were no references in the string, so just return the original object;
        return v;
      }
      // Replace the existing value with the new value.
      std::shared_ptr<types::ConfigBase> new_value =
          std::make_shared<types::ConfigValue>(out.value(), v->type);
      new_value->origins = v->origins; // Inherit origins from the original value
      new_value->origins.push_back(v); // Add the original value to origins

      new_value->line = v->line;
      new_value->source = v->source;
      return new_value;
    };

    if (v->type == types::Type::kVar) {
      cfg_map[k] = replace_var(v);
    } else if (v->type == types::Type::kString) {
      cfg_map[k] = replace_var_in_str(v);
    } else if (v->type == types::Type::kList) {
      auto v_list = dynamic_pointer_cast<types::ConfigList>(v);
      logger::trace("Resolving references in list: {}", v_list);
      resolveListElements(v_list, k, replace_var, replace_var_in_str);
      logger::trace("Resolved list: {}", v_list);
    } else if (v->type == types::Type::kExpression) {
      auto expression = dynamic_pointer_cast<types::ConfigExpression>(v);

      std::vector<std::string> used_vars;
      auto out = replaceVarInStr(expression->value, ref_vars, &used_vars);
      if (!out.has_value()) {
        continue;
      }
      // If anything has been replaced, we need to recreate the entire expression using the grammar
      // (in order to identify any ValueLookup objects in the expression now that the Var objects
      // have been resolved.
      config::ActionData state;
      peg::memory_input input(out.value(), k);
      internal::parseCore<EXPRESSION, config::action>(input, state);

      state.obj_res->line = v->line;
      state.obj_res->source = v->source;
      state.obj_res->origins = v->origins; // Inherit origins from the original expression
      // Add only the variables whose values were actually substituted into the expression.
      std::ranges::transform(used_vars, std::back_inserter(state.obj_res->origins),
                             [&ref_vars](const std::string& name) -> types::BasePtr {
                               return ref_vars.at(name);
                             });
      auto contains_var = str_contains_var(out.value());
      logger::debug("{} has var? {}", out.value(), contains_var);
      if (contains_var) {
        THROW_EXCEPTION(
            InvalidConfigException,
            "Key: '{}' of type '{}' (at {}) contains unresolved VARs: '{}'. Did reference '{}' "
            "fail to define all variables?",
            k, v->type, v->loc(), out.value(), ref_vars.at("$PARENT"));
      }
      cfg_map[k] = std::move(state.obj_res);
    } else if (v->type == types::Type::kValueLookup) {
      logger::debug("Key: {}, checking {} for vars.", k, v);
      auto v_val_lookup = dynamic_pointer_cast<types::ConfigValueLookup>(v);

      auto out = replaceVarInStr(v_val_lookup->var(), ref_vars);
      if (!out.has_value()) {
        continue;
      }
      // Replace the existing value lookup with the new value lookup
      auto new_val_lookup = std::make_shared<types::ConfigValueLookup>(out.value());
      new_val_lookup->line = v->line;
      new_val_lookup->source = v->source;
      cfg_map[k] = std::move(new_val_lookup);
    } else if (isStructLike(v)) {
      logger::debug("At '{}', found {}", k, v->type);
      // Recurse deeper into the structure in order to replace more variables.
      replaceProtoVar(dynamic_pointer_cast<types::ConfigStructLike>(v)->data, ref_vars);
    }
  }

  logger::trace(
      "~~~~~ Result ~~~~~\n"
      "   {}\n"
      "===== RPV DONE =====",
      cfg_map);
}

auto getNestedConfig(const types::CfgMap& cfg, const std::vector<std::string>& keys)
    -> std::shared_ptr<types::ConfigStructLike> {
  // Keep track of the re-joined keys (from the front to the back) as we recurse into the map in
  // order to make error messages more useful.
  std::string rejoined{};
  // Start with the base config tree and work our way down through the keys.
  const auto* content = &cfg;
  // Walk through each part of the flat key (except the last one, as it will be the one that
  // contains the data.
  std::shared_ptr<types::ConfigStructLike> struct_like;
  for (const auto& key : keys | ranges::views::drop_last(1)) {
    if (!content->contains(key)) {
      THROW_EXCEPTION(InvalidKeyException, "Unable to find '{}' in '{}'!", key, rejoined);
    }

    rejoined = utils::makeName(rejoined, key);

    struct_like = dynamic_pointer_cast<types::ConfigStructLike>(content->at(key));
    // If the dynamic_pointer_cast fails, then we can't continue with the loop and whatever is
    // returned by 'content->at(key)' doesn't have any content of it's own.
    if (struct_like == nullptr) {
      THROW_EXCEPTION(InvalidTypeException,
                      "Expected value at '{}' to be a struct-like object, but got {} type instead.",
                      rejoined, content->at(key)->type);
    }
    // Pull out the contents of the struct-like and move on to the next iteration.
    content = &(struct_like->data);
  }

  return struct_like;
}

auto getNestedConfig(const types::CfgMap& cfg, const std::string& flat_key)
    -> std::shared_ptr<types::ConfigStructLike> {
  const auto keys = utils::split(flat_key, '.');
  return getNestedConfig(cfg, keys);
}

auto getConfigValue(const types::CfgMap& cfg, const std::vector<std::string>& keys)
    -> types::BasePtr {
  // Get the struct-like object containing the last key of the ConfigValueLookup:
  const auto struct_like = getNestedConfig(cfg, keys);

  // Special handling for the case where 'keys' only has one entry:
  // NOLINTNEXTLINE(clang-analyzer-core.NullDereference)
  const auto& cfg_tail = (struct_like != nullptr) ? struct_like->data : cfg;

  if (!cfg_tail.contains(keys.back())) {
    auto keys_minus_tail = keys;
    keys_minus_tail.pop_back();
    THROW_EXCEPTION(InvalidKeyException, "Unable to find '{}' in '{}'!", keys.back(),
                    utils::join(keys_minus_tail, "."));
  }

  // Extract the value from the final CfgMap object using the final key.
  return cfg_tail.at(keys.back());
}

auto getConfigValue(const types::CfgMap& cfg, const std::shared_ptr<types::ConfigValueLookup>& var)
    -> types::BasePtr {
  return getConfigValue(cfg, var->keys);
}

/// \brief Handles the resolution of kValueLookup objects
/// \param root - The root of the config tree
/// \param src_key - The key from which the kValueLookup originates
/// \param src - The kValueLookup object itself
auto resolveVarRefs(const types::CfgMap& root, const std::string& src_key,
                    const std::shared_ptr<types::ConfigBase>& src)
    -> std::shared_ptr<types::ConfigBase> {
  std::vector<std::string> refs = {src_key};
  auto value = src;
  // Follow the kValueLookup objects until:
  //  (a) A terminal value is found, upon which the value is used.
  //  (b) A cycle is found, upon which an exception is thrown.
  // The first lookup must always be performed, so a do-while is the right shape.
  // NOLINTNEXTLINE(cppcoreguidelines-avoid-do-while)
  do {
    auto kv_lookup = dynamic_pointer_cast<types::ConfigValueLookup>(value);
    if (utils::contains(refs, kv_lookup->var())) {
      // This key has already been traversed/referenced. A cycle has been found!
      THROW_EXCEPTION(CyclicReferenceException,
                      "For {}, found a cyclic reference when trying to resolve {}.\n  "
                      "Reference chain: [{}]\n",
                      src_key, src, fmt::join(refs, " -> "));
    }
    // Get the new value based on the kValueLookup object.
    value = getConfigValue(root, kv_lookup)->clone();
    // The lookup being resolved may itself have come from a proto/reference; keep those ahead of
    // the lookup, so the chain still shows where this key is written.
    auto inherited = kv_lookup->origins;
    inherited.push_back(kv_lookup);
    value->origins.insert(value->origins.begin(), inherited.begin(), inherited.end());
    logger::trace("{} points to {}", kv_lookup, value);
    // Add this key to the list of references/dependencies
    refs.emplace_back(kv_lookup->var());
    logger::trace("refs: [{}]", fmt::join(refs, " -> "));
  } while (value->type == types::Type::kValueLookup);
  logger::debug("{} contains instance of ValueLookup: {}. Has value={}", src_key, src, value);
  // If we've gotten here, then we can return the current 'value'!
  return value;
}

void resolveVarRefs(const types::CfgMap& root, types::CfgMap& sub_tree,
                    const std::string& parent_key) {
  // 'chain' carries the keys already being resolved on this path, so a sub-expression that leads
  // back to one of them is reported as a cycle rather than recursing forever.
  auto resolve_expression_vars = [&root](auto&& self,
                                         std::shared_ptr<types::ConfigExpression>& expression,
                                         const std::string& src_key,
                                         std::vector<std::string>& chain) -> void {
    assert(expression.get() != nullptr);
    logger::trace("Calling resolve_expression_vars with expression={}, src_key={}", expression,
                  src_key);
    for (const auto& kvl : expression->value_lookups) {
      if (kvl.second->type == types::Type::kNumber) {
        // We may have already resolved this variable, so no need to do anything
        continue;
      }
      logger::trace("Attempting to resolve {} = {}", kvl.first, kvl.second);
      auto value = resolveVarRefs(root, src_key, kvl.second);
      if (value->type == types::Type::kExpression) {
        logger::debug("Found sub expression '{}' when trying to evaluate '{}'.", kvl.first,
                      src_key);
        if (utils::contains(chain, kvl.first)) {
          THROW_EXCEPTION(CyclicReferenceException,
                          "For {}, found a cyclic reference when trying to resolve {}.\n  "
                          "Reference chain: [{}]\n",
                          src_key, kvl.first, fmt::join(chain, " -> "));
        }
        // Follow the trail! The sub-expression may hold lookups of its own that have not been
        // resolved yet -- evaluating it before they are would fail on whichever order the keys
        // happen to appear in the file.
        auto sub_expression = dynamic_pointer_cast<types::ConfigExpression>(value);
        chain.push_back(kvl.first);
        self(self, sub_expression, src_key, chain);
        value = evaluateExpression(sub_expression, src_key);
        chain.pop_back();
      }
      if (value->type != types::Type::kNumber) {
        THROW_EXCEPTION(InvalidTypeException,
                        "All key/value references in expressions must be of numeric type!\n"
                        "When looking up '{}' in '{} = {}' at {} found '{}' of type {}.",
                        kvl.first, src_key, expression, expression->loc(), value, value->type);
      }
      expression->value_lookups[kvl.first] = value;
    }
  };

  // Seeded with the key being resolved, so a chain that leads back to its own start is caught.
  auto resolve_expression = [&resolve_expression_vars](
                                std::shared_ptr<types::ConfigExpression>& expression,
                                const std::string& src_key) {
    std::vector<std::string> chain{src_key};
    resolve_expression_vars(resolve_expression_vars, expression, src_key, chain);
  };

  for (const auto& kv : sub_tree) {
    const auto src_key = utils::makeName(parent_key, kv.first);
    if (kv.second && kv.second->type == types::Type::kValueLookup) {
      // Add the source key to the reference list (if we ever get back to this key, it's a failure).
      logger::trace("For {}, found {} (type={}).", src_key, kv.second, kv.second->type);
      sub_tree[kv.first] = resolveVarRefs(root, src_key, kv.second);
    } else if (kv.second && kv.second->type == types::Type::kExpression) {
      auto expression = dynamic_pointer_cast<types::ConfigExpression>(kv.second);
      resolve_expression(expression, src_key);
    } else if (kv.second && kv.second->type == types::Type::kList) {
      // Check the elements of the list to see if it contains any kValueLookup objects
      auto list = dynamic_pointer_cast<types::ConfigList>(kv.second);
      for (auto& el : list->data) {
        if (el->type == types::Type::kValueLookup) {
          logger::trace("Found {} in {}.{} which is a {}", el->type, parent_key, kv.first,
                        kv.second->type);
          const auto el_resolved = resolveVarRefs(root, src_key, el);
          // Since this list contains a ValueLookup, we need to check if it is consistent (i.e. all
          // elements in the list are of the same type)
          if (!listElementValid(list, el_resolved->type)) {
            THROW_EXCEPTION(InvalidTypeException,
                            "While resolving a key/value reference ($({})) in {} (type: {}), "
                            "encountered an incorrect type. Expected {}, but found {}",
                            dynamic_pointer_cast<types::ConfigValueLookup>(el)->var(), src_key,
                            kv.second->type, list->list_element_type, el_resolved->type);
          }
          el = el_resolved;
        } else if (el->type == types::Type::kExpression) {
          logger::trace("Found {} ({}) in {}", el->type, el, list);
          auto expression = dynamic_pointer_cast<types::ConfigExpression>(el);
          resolve_expression(expression, src_key);
        }
      }
    } else if (isStructLike(kv.second)) {
      resolveVarRefs(root, dynamic_pointer_cast<types::ConfigStructLike>(kv.second)->data, src_key);
    }
  }
}

auto evaluateExpression(std::shared_ptr<types::ConfigExpression>& expression,
                        const std::string& key) -> std::shared_ptr<types::ConfigValue> {
  math::ActionData math;
  // Fill in math.var_ref_map;
  for (const auto& var_ref : expression->value_lookups) {
    if (var_ref.second->type != types::Type::kNumber) {
      logger::critical("{} is not a number (type={})!", var_ref.first, var_ref.second->type);
      THROW_EXCEPTION(
          InvalidTypeException,
          "When trying to evaluate expression '{} = {}' at {}, found {} of type={}, but "
          "expected {}",
          key, expression, expression->loc(), var_ref.first, var_ref.second->type,
          types::Type::kNumber);
    }
    math.var_ref_map[var_ref.first] =
        std::stod(dynamic_pointer_cast<types::ConfigValue>(var_ref.second)->value);
  }
  peg::memory_input input(expression->value, key);
  internal::parseCore<peg::seq<config::Eo, math::expression, config::Ec>, math::action>(input,
                                                                                        math);
  auto result_value = std::make_shared<types::ConfigValue>(std::to_string(math.res), types::Type::kNumber,
                                                          math.res);
  result_value->origins = expression->origins;  // Inherit origins from the original expression
  result_value->origins.push_back(expression);  // Add the expression itself to origins
  result_value->line = expression->line;
  result_value->source = expression->source;
  return result_value;
}

void evaluateExpressions(types::CfgMap& cfg, const std::string& parent_key) {
  for (const auto& kv : cfg) {
    const auto key = utils::makeName(parent_key, kv.first);
    if (kv.second && kv.second->type == types::Type::kExpression) {
      // Evaluate expression
      logger::debug("Evaluating expression {} = {}", key, kv.second);
      auto expression = dynamic_pointer_cast<types::ConfigExpression>(kv.second);
      cfg[kv.first] = evaluateExpression(expression);
    } else if (kv.second && kv.second->type == types::Type::kList) {
      auto list = dynamic_pointer_cast<types::ConfigList>(kv.second);
      for (auto& el : list->data) {
        if (el->type == types::Type::kExpression) {
          logger::debug("Found a list element that contains an expression: {}!", el);
          auto expression = dynamic_pointer_cast<types::ConfigExpression>(el);
          el = evaluateExpression(expression);
          if (!listElementValid(list, el->type)) {
            logger::critical("Invalid list element type! Expected {}, but got {}",
                             list->list_element_type, el->type);
            THROW_EXCEPTION(InvalidTypeException,
                            "Resulting element of list '{}' has invalid type {}", list, el->type);
          }
        }
      }
    } else if (isStructLike(kv.second)) {
      evaluateExpressions(dynamic_pointer_cast<types::ConfigStructLike>(kv.second)->data, key);
    }
  }
}

auto unflatten(const std::span<std::string> keys, const types::CfgMap& cfg) -> types::CfgMap {
  if (keys.empty()) {
    return cfg;
  }

  auto new_struct = std::make_shared<types::ConfigStruct>(keys.back());
  new_struct->data = cfg;
  // A struct implied by a flat key is not written down anywhere, so it takes its location from
  // the entry that implied it -- the first, where several share the key, that being the line
  // which brought the struct into being.
  if (!cfg.empty() && cfg.begin()->second != nullptr) {
    inheritLocationIfMissing(*new_struct, *cfg.begin()->second);
  }
  return unflatten(keys.subspan(0, keys.size() - 1), {{keys.back(), new_struct}});
}

/// \brief Turns a flat key/value pair into a nested structure
/// \param[in] flat_key - The dot-separated key
/// \param[in/out] cfg - The root of the existing data structure
void unflatten(const std::string& flat_key, types::CfgMap& cfg) {
  // Split off the first element of the flat key
  const auto [head, tail] = utils::splitHead(flat_key);

  if (tail.empty()) {
    // If there's no tail, then nothing to do.
    logger::debug("At last key. Terminating...");
    return;
  }

  // There are two possible options: the key exists in the current map or it does not. Either way,
  // we need a pointer to the map.
  types::CfgMap* next_cfg = nullptr;
  if (cfg.contains(head)) {
    logger::trace("Found key '{}'", head);
    // Get this element, and find the internal data and assign it to our pointer.
    auto v = cfg[head];
    if (!isStructLike(v)) {
      THROW_EXCEPTION(InvalidTypeException,
                      "In unflatten, expected {} to be struct-like, but found {} instead.", head,
                      v->type);
    }
    next_cfg = &(dynamic_pointer_cast<types::ConfigStructLike>(v)->data);
  } else {
    // The key doesn't exist in our map. We need to create a new struct and add it to the map.
    logger::debug("Creating key '{}'", head);
    auto new_struct = std::make_shared<types::ConfigStruct>(head);
    // As above: the flat key being unflattened is the only record of where this struct came from.
    if (const auto& implied_by = cfg.at(flat_key); implied_by != nullptr) {
      inheritLocationIfMissing(*new_struct, *implied_by);
    }
    cfg[head] = new_struct;
    // Extract the map from our new struct and assign its address to our pointer.
    next_cfg = &(new_struct->data);
  }

  // Move the value to the new cfg (using just the 'tail' as the key).
  logger::trace("Moving value from '{}' to '{}'", flat_key, tail);
  (*next_cfg)[tail] = std::move(cfg[flat_key]);
  // And remove the value from the existing config
  cfg.erase(flat_key);

  // Step a layer deeper with any remaining tail.
  unflatten(tail, *next_cfg);
}

void cleanupConfig(types::CfgMap& cfg) {
  std::vector<std::remove_reference_t<decltype(cfg)>::key_type> to_erase{};
  for (const auto& kv : cfg) {
    if (kv.second->type == types::Type::kStruct || kv.second->type == types::Type::kStructInProto) {
      auto s = dynamic_pointer_cast<types::ConfigStruct>(kv.second);
      cleanupConfig(s->data);
      if (s->data.empty()) {
        logger::debug(" !!! Removing {} !!!", kv.first);
        to_erase.push_back(kv.first);
      }
    }
  }
  // Erase the key/value pairs in a separate loop (doing this in the main loop was causing a
  // segfault.
  for (const auto& key : to_erase) {
    cfg.erase(key);
  }
}

auto listElementValid(const std::shared_ptr<types::ConfigList>& list, types::Type type) -> bool {
  bool valid = true;
  if (type == types::Type::kVar || type == types::Type::kValueLookup) {
    // This is a VAR or VALUE_LOOKUP, so we'll just continue. It's okay to mix these. We'll resolve
    // them later.
  } else if (type == types::Type::kExpression) {
    // An EXPRESSION is only valid if the type is kUnknown or a number (because an expression
    // ultimately evaluates to a kNumber type)
    if (list->list_element_type == types::Type::kUnknown) {
      list->list_element_type = types::Type::kNumber;
    } else if (list->list_element_type != types::Type::kNumber) {
      valid = false;
    }
  } else if (list->list_element_type == types::Type::kUnknown) {
    list->list_element_type = type;
  } else if (list->list_element_type != type) {
    valid = false;
  }
  return valid;
}

}  // namespace flexi_cfg::config::helpers
