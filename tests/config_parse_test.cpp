#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <atomic>
#include <cmath>
#include <filesystem>
#include <regex>
#include <string>
#include <tao/pegtl.hpp>
#include <tao/pegtl/contrib/parse_tree.hpp>
#include <thread>

#include <fmt/format.h>

#include "flexi_cfg/config/actions.h"
#include "flexi_cfg/config/grammar.h"
#include "flexi_cfg/config/parser-internal.h"
#include "flexi_cfg/config/exceptions.h"
#include "flexi_cfg/config/selector.h"
#include "flexi_cfg/logger.h"
#include "flexi_cfg/parser.h"
#include "flexi_cfg/reader.h"
#include "flexi_cfg/visitor-json.h"

namespace peg = TAO_PEGTL_NAMESPACE;

class InputString : public testing::TestWithParam<std::string> {};

TEST_P(InputString, ParseTree) {
  auto parse = []() {
    peg::memory_input in(GetParam(), "From content");
    auto root = peg::parse_tree::parse<flexi_cfg::config::grammar, flexi_cfg::config::selector>(in);
  };
  EXPECT_NO_THROW(parse());
}

TEST_P(InputString, Parse) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  auto parse = []() {
    peg::memory_input in(GetParam(), "From content");
    flexi_cfg::config::ActionData out;
    return flexi_cfg::config::internal::parseCore<flexi_cfg::config::grammar,
                                                  flexi_cfg::config::action>(in, out);
  };
  bool ret{false};
  EXPECT_NO_THROW(ret = parse());
  EXPECT_TRUE(ret);
}

TEST_P(InputString, Reader) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  flexi_cfg::Reader cfg({}, "");  // Nominally, we wouldn't do this, but we need a mechanism to
                                  // capture the output of 'parse' from within the "try/catch" block

  EXPECT_NO_THROW(cfg = flexi_cfg::Parser::parseFromString(GetParam(), "From String"));
  EXPECT_TRUE(cfg.exists("test1.key1"));
  EXPECT_EQ(cfg.getValue<std::string>("test1.key1"), "value");
  EXPECT_EQ(cfg.getType("test1.key1"), flexi_cfg::config::types::Type::kString);
  EXPECT_TRUE(cfg.exists("test1.key2"));
  EXPECT_FLOAT_EQ(cfg.getValue<float>("test1.key2"), 1.342F);
  EXPECT_EQ(cfg.getType("test1.key2"), flexi_cfg::config::types::Type::kNumber);
  EXPECT_TRUE(cfg.exists("test1.key3"));
  EXPECT_EQ(cfg.getValue<int>("test1.key3"), 10);
  EXPECT_EQ(cfg.getType("test1.key3"), flexi_cfg::config::types::Type::kNumber);
  EXPECT_TRUE(cfg.exists("test1.f"));
  EXPECT_EQ(cfg.getValue<std::string>("test1.f"), "none");
  EXPECT_EQ(cfg.getType("test1.f"), flexi_cfg::config::types::Type::kString);
  EXPECT_TRUE(cfg.exists("test2.my_key"));
  EXPECT_EQ(cfg.getValue<std::string>("test2.my_key"), "foo");
  EXPECT_EQ(cfg.getType("test2.my_key"), flexi_cfg::config::types::Type::kString);
  EXPECT_TRUE(cfg.exists("test2.n_key"));
  EXPECT_EQ(cfg.getValue<bool>("test2.n_key"), true);
  EXPECT_EQ(cfg.getType("test2.n_key"), flexi_cfg::config::types::Type::kBoolean);
  EXPECT_TRUE(cfg.exists("test2.inner.list"));
  EXPECT_EQ(cfg.getType("test2.inner.list"), flexi_cfg::config::types::Type::kList);
  EXPECT_EQ(cfg.getValue<std::vector<int>>("test2.inner.list"), std::vector({1, 2, 3, 4}));
  EXPECT_TRUE(cfg.exists("test2.inner.emptyList"));
  EXPECT_EQ(cfg.getType("test2.inner.emptyList"), flexi_cfg::config::types::Type::kList);
  EXPECT_EQ(cfg.getValue<std::vector<int>>("test2.inner.emptyList"), std::vector<int>({}));
  EXPECT_TRUE(cfg.exists("test2.inner.listWithComment"));
  EXPECT_EQ(cfg.getType("test2.inner.listWithComment"), flexi_cfg::config::types::Type::kList);
  EXPECT_EQ(cfg.getValue<std::vector<int>>("test2.inner.listWithComment"), std::vector({0, 2}));

  EXPECT_TRUE(cfg.exists("test2.inner.listWithTrailingComment"));
  EXPECT_EQ(cfg.getType("test2.inner.listWithTrailingComment"),
            flexi_cfg::config::types::Type::kList);
  EXPECT_EQ(cfg.getValue<std::vector<int>>("test2.inner.listWithTrailingComment"),
            std::vector({0, 2}));

  EXPECT_TRUE(cfg.exists("test2.inner.listWithVarRef"));
  EXPECT_EQ(cfg.getType("test2.inner.listWithVarRef"), flexi_cfg::config::types::Type::kList);
  EXPECT_EQ(cfg.getValue<std::vector<int>>("test2.inner.listWithVarRef"), std::vector({1, 2, 4}));

  EXPECT_TRUE(cfg.exists("test2.inner.listWithExpression"));
  EXPECT_EQ(cfg.getType("test2.inner.listWithExpression"), flexi_cfg::config::types::Type::kList);
  EXPECT_EQ(cfg.getValue<std::vector<float>>("test2.inner.listWithExpression"),
            std::vector<float>({1, 4096, 1.342}));

  EXPECT_TRUE(cfg.exists("test2"));
  EXPECT_EQ(cfg.getType("test2"), flexi_cfg::config::types::Type::kStruct);
  EXPECT_TRUE(cfg.exists("test1"));
  EXPECT_EQ(cfg.getType("test1"), flexi_cfg::config::types::Type::kStruct);
  EXPECT_TRUE(cfg.exists("test2.inner"));
  EXPECT_EQ(cfg.getType("test2.inner"), flexi_cfg::config::types::Type::kStruct);

  // Coverage for expression override. The values below should match the value on the line
  // struct test2 {
  //   struct inner {
  //     expression [override] = {{ 2**-0.5 }}
  //   }
  // }
  EXPECT_TRUE(cfg.exists("test2.inner.expression"));
  EXPECT_EQ(cfg.getType("test2.inner.expression"), flexi_cfg::config::types::Type::kNumber);
  EXPECT_FLOAT_EQ(cfg.getValue<float>("test2.inner.expression"), 1.F / std::sqrt(2.0F));

  // Coverage for override. The values below should match the value on the following line:
  //  a [override] = 2
  // All of the following variables should match the override value:
  for (const auto& key : {"a", "c", "d", "q.e", "g"}) {
    EXPECT_TRUE(cfg.exists(key));
    EXPECT_EQ(cfg.getValue<float>(key), 2);
    EXPECT_EQ(cfg.getType(key), flexi_cfg::config::types::Type::kNumber);
  }
  //  b [override] = 4
  // All of the following variables should match the override value:
  for (const auto& key : {"b", "e", "f"}) {
    EXPECT_TRUE(cfg.exists(key));
    EXPECT_EQ(cfg.getValue<float>(key), 4);
    EXPECT_EQ(cfg.getType(key), flexi_cfg::config::types::Type::kNumber);
  }
}

// Ensure we don't get optimized out and force "consuming" the value
#pragma GCC push_options
#pragma GCC optimize("-O0")
#pragma clang optnone push
template <typename T>
auto consume(const T& value) -> T {
  return value;
}
#pragma clang optnone pop
#pragma GCC pop_options

// Multi-threaded map access shouldn't segfault
TEST_P(InputString, MultiThreadedConfigAccess) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  std::atomic_bool done{false};
  constexpr auto thread_count = 6;
  flexi_cfg::logger::info("MultiThreaded Test Start");
  flexi_cfg::Reader cfg({}, "");  // Nominally, we wouldn't do this, but we need a mechanism to
  EXPECT_NO_THROW(cfg = flexi_cfg::Parser::parseFromString(GetParam(), "From String"));
  auto random_read = [&cfg, &done] {
    while (!done) {
      for (const auto& k : cfg.keys()) {
        ASSERT_TRUE(cfg.exists(k));
        switch (cfg.getType(k)) {
          case flexi_cfg::config::types::Type::kString:
            consume(cfg.getValue<std::string>(k));
            break;
          case flexi_cfg::config::types::Type::kNumber:
            consume(cfg.getValue<float>(k));
            break;
          case flexi_cfg::config::types::Type::kBoolean:
            consume(cfg.getValue<bool>(k));
            break;
          case flexi_cfg::config::types::Type::kList: {
            for (const auto& vec = cfg.getValue<std::vector<int>>(k); const auto& v : vec) {
              consume(v);
            }
            break;
          }
          case flexi_cfg::config::types::Type::kExpression:
          case flexi_cfg::config::types::Type::kValueLookup:
          case flexi_cfg::config::types::Type::kVar:
          case flexi_cfg::config::types::Type::kStruct:
          case flexi_cfg::config::types::Type::kStructInProto:
          case flexi_cfg::config::types::Type::kProto:
          case flexi_cfg::config::types::Type::kReference:
          case flexi_cfg::config::types::Type::kUnknown:
          case flexi_cfg::config::types::Type::kValue:
            // These aren't values
            break;
        }
      }
    }
  };

  std::vector<std::thread> threads;
  threads.reserve(thread_count);
  for (auto i = 0; i < thread_count; i++) {
    threads.emplace_back(random_read);
  }
  std::this_thread::sleep_for(std::chrono::seconds(10));  // NOLINT
  done = true;
  for (auto& t : threads) {
    t.join();
  }
  flexi_cfg::logger::info("MultiThreaded Test Done");
}

INSTANTIATE_TEST_SUITE_P(ConfigParse, InputString, testing::Values(std::string(R"(

struct test1 {
    key1 = "value"
    key2 = 1.342    # test comment here
    key3 = 10
    f = "none"
}

struct test2 {
    struct inner {
        expression [override] = {{ 2**-0.5 }}
    }
}

reference p as q {
  $A = $(a)
}

a [override] = 2
b [override] = 4

struct test2 {
    my_key = "foo"
    n_key = true

    struct inner {
        list = [1, 2, 3, 4]
        expression = {{ 2 * pi }}
        emptyList = []
        listWithComment = [
# I don't matter
        0, 2
        ]
        listWithTrailingComment = [
          0,
          2# I don't matter
        ]
        listWithVarRef = [1, 2, $(b)]
        listWithExpression = [1, {{ 2^12 }}, $(test1.key2)]
    }
}

a = 1
b = $(a)
c = {{ $(a) }}
d = $(c)
e = {{ $(b) }}
f = $(e)
g = $(a)

proto p {
  e = $A
}

)")));

/// File-based input
class FileInput : public testing::TestWithParam<std::filesystem::path> {};

namespace {
auto baseDir() -> const std::filesystem::path& {
  static const std::filesystem::path base_dir = std::filesystem::path(EXAMPLE_DIR);
  return base_dir;
}

auto filenameGenerator() -> std::vector<std::filesystem::path> {
  // don't try to parse files meant to be included
  std::regex re_config(R"(config_example\d+\.cfg)");
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::directory_iterator(baseDir())) {
    if (entry.is_regular_file()) {
      if (const auto& file = entry.path().filename().string(); std::regex_match(file, re_config)) {
        files.emplace_back(file);
      }
    }
  }
  std::ranges::sort(files);
  return files;
}
}  // namespace

TEST_P(FileInput, ParseTree) {
  auto parse = []() {
    peg::file_input in(baseDir() / GetParam());
    auto root = peg::parse_tree::parse<flexi_cfg::config::grammar, flexi_cfg::config::selector>(in);
  };
  EXPECT_NO_THROW(parse());
}

TEST_P(FileInput, Parse) {
  flexi_cfg::logger::setLevel(flexi_cfg::logger::Severity::WARN);
  auto parse = []() {
    peg::file_input in(baseDir() / GetParam());
    flexi_cfg::config::ActionData out{baseDir()};
    return flexi_cfg::config::internal::parseCore<flexi_cfg::config::grammar,
                                                  flexi_cfg::config::action>(in, out);
  };
  bool ret{false};
  EXPECT_NO_THROW(ret = parse());
  EXPECT_TRUE(ret);
}

TEST_P(FileInput, ConfigReaderParse) {
  // This test creates a full path to the config files. This works because they are all top level
  flexi_cfg::logger::setLevel(flexi_cfg::logger::Severity::WARN);
  EXPECT_NO_THROW(flexi_cfg::Parser::parse(baseDir() / GetParam()));
}

TEST_P(FileInput, ConfigReaderParseRootDir) {
  // This test calls parse with a relative path to the config file and specifies the root dir
  flexi_cfg::logger::setLevel(flexi_cfg::logger::Severity::WARN);
  EXPECT_NO_THROW(flexi_cfg::Parser::parse(GetParam(), baseDir()));
}

TEST_P(FileInput, EveryHeaderHasALocation) {
  // `show_header_source` has nothing to report unless every struct, proto and reference node is
  // stamped at parse time, and a node that was missed shows up as ':0' rather than as an error.
  // Plain structs were exactly that case, so this sweeps all of them rather than a chosen few.
  flexi_cfg::logger::setLevel(flexi_cfg::logger::Severity::CRITICAL);
  auto cfg = flexi_cfg::Parser::parse(baseDir() / GetParam());

  std::stringstream ss;
  cfg.dump(ss, flexi_cfg::DumpOptions{.show_source = false, .show_header_source = true});

  std::string line;
  std::size_t headers = 0;
  while (std::getline(ss, line)) {
    if (line.find(" {  # ") == std::string::npos) {
      continue;
    }
    ++headers;
    EXPECT_THAT(line, testing::Not(testing::HasSubstr(":0")))
        << "unstamped header in " << GetParam();
  }
  // A config with no struct-like node at all would pass the loop vacuously; most examples have
  // one, so only let that happen where the file really is flat.
  if (headers == 0) {
    EXPECT_THAT(ss.str(), testing::Not(testing::HasSubstr("{")));
  }
}

INSTANTIATE_TEST_SUITE_P(ConfigParse, FileInput, testing::ValuesIn(filenameGenerator()));

TEST(ConfigParse, StructFromProtoMergesWithPlainStruct) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // A struct declared inside a proto keeps a distinct type so that reference resolution knows to
  // substitute vars in it. Once instantiated it is an ordinary struct, and must merge with one
  // written by hand -- overriding a key in one instance, and leaving the other alone.
  const auto cfg = flexi_cfg::Parser::parse(std::filesystem::path("config_example20.cfg"),
                                            baseDir());

  EXPECT_EQ(cfg.getValue<int>("shapes.first.dims.width"), 7);
  EXPECT_EQ(cfg.getValue<int>("shapes.first.dims.height"), 0);
  EXPECT_EQ(cfg.getValue<std::string>("shapes.first.style.colour"), "red");

  // The second instance of the same proto must be untouched by the override on the first.
  EXPECT_EQ(cfg.getValue<int>("shapes.second.dims.width"), 0);
  EXPECT_EQ(cfg.getValue<int>("shapes.second.dims.height"), 0);
  EXPECT_EQ(cfg.getValue<std::string>("shapes.second.style.colour"), "red");
}

TEST(ConfigParse, ListMayMixProtoAndPlainStructs) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // The same mismatch showed up in a list: every element has to be of one type, and a struct that
  // came from a proto compared unequal to one written by hand.
  constexpr std::string_view cfg_str = R"(struct protos {
  proto p {
    struct inner {
      a = 0
    }
  }
}

struct plain {
  a = 1
}

struct holder {
  reference protos.p as inst {}
}

combined = [ $(plain), $(holder.inst.inner) ]
)";
  EXPECT_NO_THROW({
    const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "mixed.cfg");
    EXPECT_EQ(cfg.getValue<int>("plain.a"), 1);
    EXPECT_EQ(cfg.getValue<int>("holder.inst.inner.a"), 0);
  });
}

TEST(ConfigParse, ConfigRoot) {
  setLevel(flexi_cfg::logger::Severity::DEBUG);
  EXPECT_NO_THROW(flexi_cfg::Parser::parse(
      std::filesystem::path("config_root/test/config_example_base.cfg"), baseDir()));
}

TEST(ConfigParse, LocationReporting) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  auto cfg = flexi_cfg::Parser::parse(baseDir() / "config_example13.cfg");

  std::stringstream ss;
  cfg.dump(ss);
  std::string output = ss.str();

  // Included files are always resolved to absolute paths, whereas the top-level file keeps the
  // path it was opened with. Under CMake `baseDir()` is already absolute, but under Bazel it is
  // relative to the runfiles tree, so the two have to be built differently.
  const auto& base_path = baseDir();
  const auto expected_loc1 = std::filesystem::absolute(base_path / "env/env_example1.cfg").string();
  const auto config_path = (base_path / "config_example13.cfg").string();
  const auto expected_loc2 = std::filesystem::absolute(base_path / "env/env_example2.cfg").string();

  // Each chain now ends with the `include` that pulled the file in: the lookup on line 5 reaches a
  // value in env_example1.cfg, and line 1 is what put that file in the config at all.
  EXPECT_THAT(output,
              testing::HasSubstr(fmt::format("var_ref1 = \"test\"  # {}:1 (from {}:5 <- {}:1)",
                                             expected_loc1, config_path, config_path)));
  EXPECT_THAT(output,
              testing::HasSubstr(fmt::format("var_ref2 = \"test\"  # {}:2 (from {}:6 <- {}:2)",
                                             expected_loc2, config_path, config_path)));

  // Reached directly rather than through a lookup, the include statement is the only origin.
  EXPECT_THAT(output, testing::HasSubstr(fmt::format("key1 = \"test\"  # {}:1 (from {}:1)",
                                                     expected_loc1, config_path)));
  EXPECT_THAT(output, testing::HasSubstr(fmt::format("key2 = \"test\"  # {}:2 (from {}:2)",
                                                     expected_loc2, config_path)));
}

TEST(ConfigParse, NestedIncludeReportsTheWholePath) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  auto cfg = flexi_cfg::Parser::parse(baseDir() / "config_example13.cfg");

  std::stringstream ss;
  cfg.dump(ss);
  const std::string output = ss.str();

  // config_example13.cfg:2 includes env_example2.cfg, whose own line 1 includes env_example3.cfg.
  // Knowing only that a value came from env_example3.cfg leaves the reader to search the tree for
  // the line to edit; the chain names every step of the way back to the root.
  const auto& base_path = baseDir();
  const auto env2 = std::filesystem::absolute(base_path / "env/env_example2.cfg").string();
  const auto env3 = std::filesystem::absolute(base_path / "env/env_example3.cfg").string();
  const auto config_path = (base_path / "config_example13.cfg").string();

  EXPECT_THAT(output, testing::HasSubstr(
                          fmt::format("val_from_env3 = \"nested_relative_include_works\"  # {}:1 "
                                      "(from {}:1 <- {}:2)",
                                      env3, env2, config_path)));
  EXPECT_THAT(output,
              testing::HasSubstr(fmt::format("num_from_env3 = 333  # {}:2 (from {}:1 <- {}:2)",
                                             env3, env2, config_path)));
}

TEST(ConfigParse, ProtoLocationReporting) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  auto cfg = flexi_cfg::Parser::parse(baseDir() / "config_example9.cfg");

  std::stringstream ss;
  cfg.dump(ss);
  std::string output = ss.str();

  const auto config_path = (baseDir() / "config_example9.cfg").string();

  // 'name' and 'offset' live in structs nested inside the proto, so every one of these chains
  // runs: value -> the proto (line 7) -> the reference that instantiated it.
  //
  // '$PARENT = $PARENT_NAME' takes its value from the 'reference' line, and is used via '$PARENT'
  // on line 9.
  EXPECT_THAT(output, testing::HasSubstr(fmt::format("name = front  # {}:18 (from {}:7 <- {}:9)\n",
                                                     config_path, config_path, config_path)));
  EXPECT_THAT(output, testing::HasSubstr(fmt::format("name = back  # {}:24 (from {}:7 <- {}:9)\n",
                                                     config_path, config_path, config_path)));

  // Lists in protos report the line they are written on, and carry the proto/reference chain.
  EXPECT_THAT(output,
              testing::HasSubstr(fmt::format("offset = [0.15, 9.0, -0.06, -0.5]  # {}:10 (from "
                                             "{}:7 <- {}:18)",
                                             config_path, config_path, config_path)));
  EXPECT_THAT(output, testing::HasSubstr(fmt::format(
                          "offset = [0.15, -9.000000, -0.06]  # {}:14 (from {}:7 <- {}:18)",
                          config_path, config_path, config_path)));
}

TEST(ConfigParse, ValueLookupLocationReporting) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  auto cfg = flexi_cfg::Parser::parse(baseDir() / "config_example1.cfg");

  std::stringstream ss;
  cfg.dump(ss);
  std::string output = ss.str();

  const auto config_path = (baseDir() / "config_example1.cfg").string();

  // Test value lookup references show origin location
  EXPECT_THAT(output, testing::HasSubstr(fmt::format("var_ref = -0.392699  # {}:6 (from {}:13)\n",
                                                     config_path, config_path)));
  EXPECT_THAT(output, testing::HasSubstr(fmt::format("b = 2  # {}:24 (from {}:36)", config_path, config_path)));
}

TEST(ConfigParse, ExpressionLocationReporting) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  auto cfg = flexi_cfg::Parser::parse(baseDir() / "config_example2.cfg");

  std::stringstream ss;
  cfg.dump(ss);
  std::string output = ss.str();

  const auto config_path = (baseDir() / "config_example2.cfg").string();

  // Test expression evaluation preserves location information
  EXPECT_THAT(output, testing::HasSubstr(
                          fmt::format("expression = -6159999999.329000  # {}:17\n", config_path)));
}

TEST(ConfigParse, ParentNameLocationReporting) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // The value of $PARENT_NAME is the name given on the 'reference' line, so that is where it should
  // be reported as coming from, whether it is used directly or through a reference var.
  constexpr std::string_view cfg_str = R"(proto p {
  name = $PARENT_NAME
  alias = $PN
}

reference p as foo {
  $PN = $PARENT_NAME
}
)";
  const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "parent.cfg");
  EXPECT_EQ(cfg.getValue<std::string>("foo.name"), "foo");
  EXPECT_EQ(cfg.getValue<std::string>("foo.alias"), "foo");

  std::stringstream ss;
  cfg.dump(ss);
  const std::string output = ss.str();
  EXPECT_THAT(output,
              testing::HasSubstr("name = foo  # parent.cfg:6 (from parent.cfg:1 <- parent.cfg:2)"
                                 "\n"));
  EXPECT_THAT(output,
              testing::HasSubstr("alias = foo  # parent.cfg:6 (from parent.cfg:1 <- parent.cfg:3)"
                                 "\n"));
}

TEST(ConfigParse, ProtoVarOriginsSurviveSubstitution) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // Replacing a bare '$VAR' swaps the node out wholesale. The replacement has to keep the origins
  // the old node carried, or the proto and reference it came from vanish from the chain -- which
  // is what a value spelled out as a literal, or as a string containing the var, already reports.
  constexpr std::string_view cfg_str = R"(proto p {
  e = $A
}
reference p as q {
  $A = 9
}
)";
  const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "var.cfg");
  EXPECT_EQ(cfg.getValue<int>("q.e"), 9);

  std::stringstream ss;
  cfg.dump(ss);
  // Defined at the ref var on line 5; from the proto (1), the reference (4), and 'e = $A' (2).
  EXPECT_THAT(ss.str(),
              testing::HasSubstr("e = 9  # var.cfg:5 (from var.cfg:1 <- var.cfg:4 <- var.cfg:2)"
                                 "\n"));
}

TEST(ConfigParse, ProtoVarResolvedThroughLookupKeepsOrigins) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // Same as above, but the ref var is a value lookup, so the node is replaced a second time when
  // the lookup resolves. That step has to preserve the chain too.
  constexpr std::string_view cfg_str = R"(a = 2
proto p {
  e = $A
}
reference p as q {
  $A = $(a)
}
)";
  const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "lookup.cfg");
  EXPECT_EQ(cfg.getValue<int>("q.e"), 2);

  std::stringstream ss;
  cfg.dump(ss);
  // Defined at 'a' on line 1; from the proto (2), the reference (5), 'e = $A' (3), '$A = $(a)' (6).
  EXPECT_THAT(ss.str(), testing::HasSubstr("e = 2  # lookup.cfg:1 (from lookup.cfg:2 <- "
                                           "lookup.cfg:5 <- lookup.cfg:3 <- lookup.cfg:6)\n"));
}

TEST(ConfigParse, NestedStructInProtoGetsOrigins) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // Everything a proto contributes came from that proto, not just its direct children. Values
  // inside a nested struct used to report a bare location with no chain at all.
  constexpr std::string_view cfg_str = R"(proto p {
  top = 1
  struct inner {
    deep = 2
  }
}
reference p as q {
}
)";
  const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "nested.cfg");
  EXPECT_EQ(cfg.getValue<int>("q.inner.deep"), 2);

  std::stringstream ss;
  cfg.dump(ss);
  const std::string output = ss.str();
  // Both the direct child and the one a level down name the proto (1) and the reference (7).
  EXPECT_THAT(output, testing::HasSubstr("top = 1  # nested.cfg:2 (from nested.cfg:1 <- "
                                         "nested.cfg:7)\n"));
  EXPECT_THAT(output, testing::HasSubstr("deep = 2  # nested.cfg:4 (from nested.cfg:1 <- "
                                         "nested.cfg:7)\n"));
}

TEST(ConfigParse, ProtoListReportsItsOwnLine) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // A list holding a proto var parses as PROTO_LIST, which the grammar puts beside VALUE rather
  // than under it, so action<VALUE> never stamped it. It used to fall back to borrowing the
  // location of its first resolved element -- here, the '$A = 9' line rather than its own.
  constexpr std::string_view cfg_str = R"(proto p {
  var_list = [$A, 2]
  lit_list = [7, 8]
}
reference p as q {
  $A = 9
}
)";
  const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "list.cfg");

  std::stringstream ss;
  cfg.dump(ss);
  const std::string output = ss.str();
  // Each list reports the line it is written on, not an element's.
  EXPECT_THAT(output, testing::HasSubstr("var_list = [9, 2]  # list.cfg:2 (from list.cfg:1 <- "
                                         "list.cfg:5)\n"));
  EXPECT_THAT(output, testing::HasSubstr("lit_list = [7, 8]  # list.cfg:3 (from list.cfg:1 <- "
                                         "list.cfg:5)\n"));
}

TEST(ConfigParse, ProtoListMayHoldVarsAtAnyDepth) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // A list in a proto may hold VARs, and so may a list nested inside it. The nested case used to
  // be rejected by the grammar, because the element rule recursed through VALUE (which only
  // allows plain lists) rather than through PROTO_VALUE.
  constexpr std::string_view cfg_str = R"(proto p {
  nested = [[$A], [2]]
  mixed = [[$A, 2], [3, 4]]
}
reference p as q {
  $A = 1
}
)";
  const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "deep.cfg");

  std::stringstream ss;
  cfg.dump(ss);
  const std::string output = ss.str();
  // Substitution has to reach the nested elements too, not just the outer list.
  EXPECT_THAT(output, testing::HasSubstr("nested = [[1], [2]]  # deep.cfg:2 (from deep.cfg:1 <- "
                                         "deep.cfg:5)\n"));
  EXPECT_THAT(output, testing::HasSubstr("mixed = [[1, 2], [3, 4]]  # deep.cfg:3 (from deep.cfg:1 "
                                         "<- deep.cfg:5)\n"));
}

TEST(ConfigParse, VarIsStillRejectedOutsideAProto) {
  setLevel(flexi_cfg::logger::Severity::CRITICAL);
  // Widening proto lists must not make VARs legal anywhere else.
  for (const std::string_view cfg_str : {"bad = $A\n", "bad = [$A, 2]\n", "bad = [[$A], [2]]\n",
                                         "struct s {\n  bad = [$A, 2]\n}\n"}) {
    EXPECT_THROW(flexi_cfg::Parser::parseFromString(cfg_str, "bad.cfg"), std::exception)
        << "should not parse: " << cfg_str;
  }
}

TEST(ConfigParse, ExpressionChainResolvesInAnyOrder) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // A chain of expressions, each referring to another expression. Resolving one has to resolve
  // whatever it depends on first, so the order the keys happen to appear in the file must not
  // matter.
  constexpr std::string_view forward = R"(a = 2
b = {{ $(a) * 2 }}
c = {{ $(b) + 1 }}
d = {{ $(c) * 2 }}
)";
  constexpr std::string_view reverse = R"(d = {{ $(c) * 2 }}
c = {{ $(b) + 1 }}
b = {{ $(a) * 2 }}
a = 2
)";
  for (const auto& [name, cfg_str] : {std::pair{"forward", forward}, std::pair{"reverse", reverse}}) {
    const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "chain.cfg");
    EXPECT_EQ(cfg.getValue<int>("a"), 2) << name;
    EXPECT_DOUBLE_EQ(cfg.getValue<double>("b"), 4.0) << name;
    EXPECT_DOUBLE_EQ(cfg.getValue<double>("c"), 5.0) << name;
    EXPECT_DOUBLE_EQ(cfg.getValue<double>("d"), 10.0) << name;
  }
}

TEST(ConfigParse, ExpressionChainFromFileResolves) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // config_example19.cfg declares the chain in the opposite order to its dependencies. The
  // FileInput suite already checks every example parses; this pins the values down.
  const auto cfg = flexi_cfg::Parser::parse(baseDir() / "config_example19.cfg");
  EXPECT_EQ(cfg.getValue<int>("math_chain.base"), 2);
  EXPECT_DOUBLE_EQ(cfg.getValue<double>("math_chain.doubled"), 4.0);
  EXPECT_DOUBLE_EQ(cfg.getValue<double>("math_chain.scaled"), 5.0);
  EXPECT_DOUBLE_EQ(cfg.getValue<double>("math_chain.chained"), 10.0);
}

TEST(ConfigParse, ExpressionChainCycleIsReported) {
  setLevel(flexi_cfg::logger::Severity::CRITICAL);
  // Three expressions where the tail refers back to the head. Following the chain has to stop
  // and report a cycle rather than recursing forever or failing on an unresolved lookup.
  constexpr std::string_view cfg_str = R"(a = {{ $(c) + 1 }}
b = {{ $(a) * 2 }}
c = {{ $(b) - 3 }}
)";
  EXPECT_THROW(flexi_cfg::Parser::parseFromString(cfg_str, "cycle.cfg"),
               flexi_cfg::config::CyclicReferenceException);
}

TEST(ConfigParse, ExpressionSelfReferenceIsReported) {
  setLevel(flexi_cfg::logger::Severity::CRITICAL);
  constexpr std::string_view cfg_str = "a = {{ $(a) + 1 }}\n";
  EXPECT_THROW(flexi_cfg::Parser::parseFromString(cfg_str, "self.cfg"),
               flexi_cfg::config::CyclicReferenceException);
}

TEST(ConfigParse, DiamondIncludeSharesOneProto) {
  setLevel(flexi_cfg::logger::Severity::CRITICAL);
  // config_example21.cfg and the file it includes both pull in the same proto with '[once]'. One
  // declaration, reached twice -- not a duplicate. Guards the duplicate-proto check against
  // firing on a perfectly ordinary include graph.
  const auto cfg = flexi_cfg::Parser::parse(baseDir() / "config_example21.cfg");
  EXPECT_EQ(cfg.getValue<int>("direct.large.size"), 100);
  EXPECT_EQ(cfg.getValue<std::string>("direct.large.name"), "large");
  EXPECT_EQ(cfg.getValue<int>("via_mid.small.size"), 1);
  EXPECT_EQ(cfg.getValue<std::string>("via_mid.small.name"), "small");
}

TEST(ConfigParse, DuplicateProtoIsReported) {
  setLevel(flexi_cfg::logger::Severity::CRITICAL);
  // Closing a top-level struct starts a fresh `cfg_res` entry, so two declarations of the same
  // proto land in separate maps and the parse-time duplicate check in `action<PROTO>` -- which
  // only ever sees one map -- does not see them. They used to reach the proto lookup table, where
  // the second simply replaced the first and its keys were gone with no diagnostic at any level.
  constexpr std::string_view cfg_str = R"(struct foo {
  proto bar {
    a = 1
  }
}

struct foo {
  proto bar {
    c = 1
  }
}
)";
  EXPECT_THROW(flexi_cfg::Parser::parseFromString(cfg_str, "dup.cfg"),
               flexi_cfg::config::DuplicateKeyException);
}

TEST(ConfigParse, DuplicateProtoErrorNamesBothDeclarations) {
  setLevel(flexi_cfg::logger::Severity::CRITICAL);
  // The whole point of the error is to say where to look, so the message has to carry both
  // locations -- the surviving declaration alone would send the reader to the wrong one.
  constexpr std::string_view cfg_str = R"(struct foo {
  proto bar {
    a = 1
  }
}

struct foo {
  proto bar {
    c = 1
  }
}
)";
  try {
    flexi_cfg::Parser::parseFromString(cfg_str, "dup.cfg");
    FAIL() << "expected a DuplicateKeyException";
  } catch (const flexi_cfg::config::DuplicateKeyException& e) {
    const std::string what = e.what();
    EXPECT_THAT(what, testing::HasSubstr("foo.bar"));
    EXPECT_THAT(what, testing::HasSubstr("dup.cfg:2"));
    EXPECT_THAT(what, testing::HasSubstr("dup.cfg:8"));
  }
}

TEST(ConfigParse, SameProtoNameUnderDifferentParentsIsFine) {
  setLevel(flexi_cfg::logger::Severity::CRITICAL);
  // Protos are keyed by their flattened name, so the same leaf name under two different parents
  // is not a duplicate. Guards the fix against over-reaching.
  constexpr std::string_view cfg_str = R"(struct alpha {
  proto p {
    a = $A
  }
}

struct beta {
  proto p {
    b = $B
  }
}

struct use {
  reference alpha.p as x {
    $A = 1
  }
  reference beta.p as y {
    $B = 2
  }
}
)";
  const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "distinct.cfg");
  EXPECT_EQ(cfg.getValue<int>("use.x.a"), 1);
  EXPECT_EQ(cfg.getValue<int>("use.y.b"), 2);
}

TEST(ConfigParse, ProtoOriginLocationReporting) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // A proto needs a location of its own: structFromReference lists the proto in the origins of
  // every value it contributes, so without one those chains report ':0' for the proto step.
  constexpr std::string_view cfg_str = R"(proto p {
  a = 0
}

reference p as foo {
}
)";
  const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "proto.cfg");
  EXPECT_EQ(cfg.getValue<int>("foo.a"), 0);

  std::stringstream ss;
  cfg.dump(ss);
  // Defined on line 2, contributed by the proto on line 1, via the reference on line 5.
  EXPECT_THAT(ss.str(),
              testing::HasSubstr("a = 0  # proto.cfg:2 (from proto.cfg:1 <- proto.cfg:5)\n"));
}

TEST(ConfigParse, ExpressionRefVarOrigins) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // '$FOO' is a prefix of '$FOO2'. VAR substitution takes the longest name (#182), so 'expr' is
  // '{{ 5 * 2 }}' and only '$FOO2' contributed to it.
  // Only the reference vars that were actually substituted may be reported as origins.
  constexpr std::string_view cfg_str = R"(proto p {
  expr = {{ $FOO2 * 2 }}
  both = {{ ${FOO} + $BAZ }}
}

reference p as r {
  $FOO = 1
  $FOO2 = 5
  $BAZ = 3
  $UNUSED = 7
}
)";
  const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "collide.cfg");
  EXPECT_FLOAT_EQ(cfg.getValue<float>("r.expr"), 10.F);
  EXPECT_FLOAT_EQ(cfg.getValue<float>("r.both"), 4.F);

  std::stringstream ss;
  cfg.dump(ss);
  const std::string output = ss.str();
  // The chains start with the proto and the reference (line 6), followed by the vars used.
  EXPECT_THAT(output, testing::ContainsRegex(
                          R"(expr = 10\.000000  # collide\.cfg:2 \(from [^)]*collide\.cfg:6 <- )"
                          R"(collide\.cfg:8\))"));
  EXPECT_THAT(output, testing::ContainsRegex(
                          R"(both = 4\.000000  # collide\.cfg:3 \(from [^)]*collide\.cfg:6 <- )"
                          R"(collide\.cfg:9 <- collide\.cfg:7\))"));
}

// Issue #182: a reference var whose name is a prefix of another's must not be substituted inside
// the longer name. '$FOO' used to replace the front of '$FOOBAR', giving "oneBAR".
TEST(ConfigParse, RefVarPrefixOfAnotherIsNotSubstitutedInside) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  constexpr std::string_view cfg_str = R"(struct src {
  struct a {
    ab = 20
    c = 10
  }
}

proto p {
  plain = "$FOO and $FOOBAR"
  braced = "${FOO}-${FOOBAR}"
  mixed = "$FOO/${FOOBAR}/$FOOBAR"
  expr = {{ $X * $XY }}
  lookup = $(src.$K.$KEY)
  lookup_short = $(src.$K.c)
}

reference p as r {
  $FOO = "one"
  $FOOBAR = "two"
  $X = 2
  $XY = 5
  $K = "a"
  $KEY = "ab"
}
)";
  const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "issue182.cfg");
  EXPECT_EQ(cfg.getValue<std::string>("r.plain"), "one and two");
  EXPECT_EQ(cfg.getValue<std::string>("r.braced"), "one-two");
  EXPECT_EQ(cfg.getValue<std::string>("r.mixed"), "one/two/two");
  EXPECT_FLOAT_EQ(cfg.getValue<float>("r.expr"), 10.F);
  EXPECT_EQ(cfg.getValue<int>("r.lookup"), 20);
  EXPECT_EQ(cfg.getValue<int>("r.lookup_short"), 10);
}

TEST(ConfigParse, UnknownRefVarSharingAPrefixStaysUnresolved) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  // Only '$FOO' is defined. '$FOOZ' is a different, undefined variable, not '$FOO' followed by "Z".
  {
    constexpr std::string_view cfg_str = R"(proto p {
  s = "$FOOZ"
}

reference p as r {
  $FOO = "one"
}
)";
    const auto cfg = flexi_cfg::Parser::parseFromString(cfg_str, "issue182.cfg");
    EXPECT_EQ(cfg.getValue<std::string>("r.s"), "$FOOZ");
  }
  {
    constexpr std::string_view cfg_str = R"(proto p {
  e = {{ $FOOZ * 2 }}
}

reference p as r {
  $FOO = 1
}
)";
    // The unresolved VAR is reported. (Today that report is a bare 'map::at', see #184, so only
    // the fact that it throws is checked here.)
    EXPECT_THROW(flexi_cfg::Parser::parseFromString(cfg_str, "issue182.cfg"), std::exception);
  }
}

TEST(ConfigParse, LocSkipsRedundantOrigins) {
  namespace types = flexi_cfg::config::types;
  const auto at = [](std::size_t line, const std::string& source) -> types::BasePtr {
    auto v = std::make_shared<types::ConfigValue>("1", types::Type::kNumber);
    v->line = line;
    v->source = source;
    return v;
  };

  auto value = at(5, "a.cfg");
  EXPECT_EQ(value->loc(), "a.cfg:5");

  // An origin at the node's own location adds nothing, so no suffix is emitted at all.
  value->origins = {at(5, "a.cfg"), at(5, "a.cfg")};
  EXPECT_EQ(value->loc(), "a.cfg:5");

  // Self entries are dropped and repeats collapse, but genuine origins keep their
  // order. The same line in a different file is a genuine origin.
  value->origins = {at(9, "b.cfg"), at(9, "b.cfg"), at(5, "a.cfg"),
                    at(9, "b.cfg"), at(5, "b.cfg"), at(2, "a.cfg")};
  EXPECT_EQ(value->loc(), "a.cfg:5 (from b.cfg:9 <- b.cfg:5 <- a.cfg:2)");

  // A repeat is dropped however far from its first mention it sits. Two separate nodes can carry
  // the same cause -- both from the same included file, say -- and their origins land in one
  // chain with unrelated entries in between; the chain is a list of places to look, so naming one
  // of them twice adds nothing.
  value->origins = {at(2, "a.cfg"), at(9, "b.cfg"), at(7, "c.cfg"), at(2, "a.cfg")};
  EXPECT_EQ(value->loc(), "a.cfg:5 (from a.cfg:2 <- b.cfg:9 <- c.cfg:7)");

  // Only the first mention survives, so the order is the order of first appearance.
  value->origins = {at(9, "b.cfg"), at(2, "a.cfg"), at(9, "b.cfg")};
  EXPECT_EQ(value->loc(), "a.cfg:5 (from b.cfg:9 <- a.cfg:2)");
}

TEST(ConfigVisitor, JsonConfigVisitor) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  auto cfg = flexi_cfg::Parser::parse(std::filesystem::path("config_example16.cfg"), baseDir());

  auto visitor = flexi_cfg::visitor::JsonVisitor();
  cfg.visit(visitor);
  std::string json = visitor;

  ASSERT_EQ(
      "{"
      "\"my_struct\":{"
      "\"my_value_string\":\"myvalue-override\","
      "\"my_value_int\":1234,"
      "\"my_value_float\":1.234,"
      "\"my_value_bool\":false,"
      "\"my_value_list\":[\"one\",\"two\",\"three\"],"
      "\"my_value_uintlist\":[0,1,3,5],"
      "\"my_value_boollist\":[true,false,true],"
      "\"my_value_list_of_lists\":[[1,2],[2,3],[4,5,6]],"
      "\"my_value_empty_list\":[]},"

      "\"my_value_string\":\"myvalue\","
      "\"my_value_int\":123,"
      "\"my_value_float\":1.23,"
      "\"my_value_bool\":true,"
      "\"my_value_list\":[\"one\",\"two\",\"three\"],"
      "\"my_value_uintlist\":[0,1,3,5],"
      "\"my_value_boollist\":[true,false,true],"
      "\"my_value_list_of_lists\":[[1,2],[2,3],[],[4,5,6]],"
      "\"my_value_empty_list\":[],"

      "\"my_value_list_of_structs\":["
      "{\"my_value_string\":\"myvalue-override\","
      "\"my_value_int\":1234,"
      "\"my_value_float\":1.234,"
      "\"my_value_bool\":false,"
      "\"my_value_list\":[\"one\",\"two\",\"three\"],"
      "\"my_value_uintlist\":[0,1,3,5],"
      "\"my_value_boollist\":[true,false,true],"
      "\"my_value_list_of_lists\":[[1,2],[2,3],[4,5,6]],"
      "\"my_value_empty_list\":[]},"
      "{\"var1\":0.15,\"var2\":-0.06,\"var3\":9}"
      "],"

      "\"my_proto_as_struct\":{\"my_struct_in_proto\":{"
      "\"my_value_string\":\"myvalue\","
      "\"my_value_int\":123,"
      "\"my_value_float\":1.23,"
      "\"my_value_list\":[\"one\",\"two\",\"three\"],"
      "\"my_value_uintlist\":[0,1,3,5],"
      "\"my_value_boollist\":[true,false,true],"
      "\"my_value_list_of_lists\":[[1,2],[2,3],[4,5,6]],"
      "\"my_value_empty_list\":[]}},"

      "\"constants\":{\"var1\":0.15,\"var2\":-0.06,\"var3\":9},"

      "\"front\":{"
      "\"left\":{\"name\":\"front\",\"offset\":[0.15,9,-0.06,-0.5]},"
      "\"right\":{\"name\":\"front\",\"offset\":[0.15,-9,-0.06]}"
      "},"

      "\"back\":{"
      "\"left\":{\"name\":\"back\",\"offset\":[0.15,-9,-0.06,-0.5]},"
      "\"right\":{\"name\":\"back\",\"offset\":[0.15,9,-0.06]},"
      "\"test_list\":[0.123,-0.06,4.567]"
      "}"
      "}",
      json);
}

TEST(ConfigVisitor, PrettyJsonConfigVisitor) {
  setLevel(flexi_cfg::logger::Severity::INFO);
  auto cfg = flexi_cfg::Parser::parse(std::filesystem::path("config_example16.cfg"), baseDir());

  auto visitor = flexi_cfg::visitor::PrettyJsonVisitor();
  cfg.visit(visitor);
  std::string json = visitor;

  ASSERT_EQ(
      R"({
  "my_struct" : {
    "my_value_string" : "myvalue-override",
    "my_value_int" : 1234,
    "my_value_float" : 1.234,
    "my_value_bool" : false,
    "my_value_list" : [
      "one",
      "two",
      "three"
    ],
    "my_value_uintlist" : [
      0,
      1,
      3,
      5
    ],
    "my_value_boollist" : [
      true,
      false,
      true
    ],
    "my_value_list_of_lists" : [
      [
        1,
        2
      ],
      [
        2,
        3
      ],
      [
        4,
        5,
        6
      ]
    ],
    "my_value_empty_list" : [
    ]
  },
  "my_value_string" : "myvalue",
  "my_value_int" : 123,
  "my_value_float" : 1.23,
  "my_value_bool" : true,
  "my_value_list" : [
    "one",
    "two",
    "three"
  ],
  "my_value_uintlist" : [
    0,
    1,
    3,
    5
  ],
  "my_value_boollist" : [
    true,
    false,
    true
  ],
  "my_value_list_of_lists" : [
    [
      1,
      2
    ],
    [
      2,
      3
    ],
    [
    ],
    [
      4,
      5,
      6
    ]
  ],
  "my_value_empty_list" : [
  ],
  "my_value_list_of_structs" : [
    {
      "my_value_string" : "myvalue-override",
      "my_value_int" : 1234,
      "my_value_float" : 1.234,
      "my_value_bool" : false,
      "my_value_list" : [
        "one",
        "two",
        "three"
      ],
      "my_value_uintlist" : [
        0,
        1,
        3,
        5
      ],
      "my_value_boollist" : [
        true,
        false,
        true
      ],
      "my_value_list_of_lists" : [
        [
          1,
          2
        ],
        [
          2,
          3
        ],
        [
          4,
          5,
          6
        ]
      ],
      "my_value_empty_list" : [
      ]
    },
    {
      "var1" : 0.15,
      "var2" : -0.06,
      "var3" : 9
    }
  ],
  "my_proto_as_struct" : {
    "my_struct_in_proto" : {
      "my_value_string" : "myvalue",
      "my_value_int" : 123,
      "my_value_float" : 1.23,
      "my_value_list" : [
        "one",
        "two",
        "three"
      ],
      "my_value_uintlist" : [
        0,
        1,
        3,
        5
      ],
      "my_value_boollist" : [
        true,
        false,
        true
      ],
      "my_value_list_of_lists" : [
        [
          1,
          2
        ],
        [
          2,
          3
        ],
        [
          4,
          5,
          6
        ]
      ],
      "my_value_empty_list" : [
      ]
    }
  },
  "constants" : {
    "var1" : 0.15,
    "var2" : -0.06,
    "var3" : 9
  },
  "front" : {
    "left" : {
      "name" : "front",
      "offset" : [
        0.15,
        9,
        -0.06,
        -0.5
      ]
    },
    "right" : {
      "name" : "front",
      "offset" : [
        0.15,
        -9,
        -0.06
      ]
    }
  },
  "back" : {
    "left" : {
      "name" : "back",
      "offset" : [
        0.15,
        -9,
        -0.06,
        -0.5
      ]
    },
    "right" : {
      "name" : "back",
      "offset" : [
        0.15,
        9,
        -0.06
      ]
    },
    "test_list" : [
      0.123,
      -0.06,
      4.567
    ]
  }
}
)",
      json);
}
