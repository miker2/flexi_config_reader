// Regression tests for reported bugs, one test suite per GitHub issue.
//
// Each test states the *correct* behaviour. A test for a bug that is not fixed yet carries the
// `DISABLED_` prefix: GoogleTest still compiles it and reports the disabled count on every run, so
// it cannot rot silently. The PR that fixes an issue removes the prefix from that issue's tests
// (and only those), which is what proves the fix and keeps it fixed.
//
// To see what is still outstanding:
//   bazelisk test //tests:regression_test --test_arg=--gtest_also_run_disabled_tests
//
// Tests without the prefix guard behaviour that is correct today and must survive the fix.

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "flexi_cfg/config/exceptions.h"
#include "flexi_cfg/parser.h"
#include "flexi_cfg/reader.h"

namespace {

using flexi_cfg::config::Exception;
using testing::AllOf;
using testing::HasSubstr;
using testing::ThrowsMessage;

auto parse(std::string_view cfg, std::string_view source = "regression") -> flexi_cfg::Reader {
  return flexi_cfg::Parser::parseFromString(cfg, source);
}

}  // namespace

// ------------------------------------------------------------------------------------------------
// #180: expression results were stored via std::to_string ("6.000000", "0.000000").
// ------------------------------------------------------------------------------------------------

TEST(Issue180, DISABLED_IntegerValuedExpressionReadsAsInt) {
  const auto cfg = parse(R"(
struct a {
  x = {{ 2 * 3 }}
  neg = {{ -(4 + 4) }}
}
)");
  EXPECT_EQ(cfg.getValue<int>("a.x"), 6);
  EXPECT_EQ(cfg.getValue<int64_t>("a.x"), 6);
  EXPECT_EQ(cfg.getValue<int>("a.neg"), -8);
}

TEST(Issue180, DISABLED_SmallResultKeepsPrecision) {
  const auto cfg = parse(R"(
struct a {
  y = {{ 1e-9 }}
  t = {{ 2.5e-7 * 2 }}
}
)");
  EXPECT_DOUBLE_EQ(cfg.getValue<double>("a.y"), 1e-9);
  EXPECT_DOUBLE_EQ(cfg.getValue<double>("a.t"), 5e-7);
}

TEST(Issue180, DISABLED_ResultRoundTripsExactly) {
  const auto cfg = parse(R"(
struct a {
  third = {{ 1.0 / 3.0 }}
  list = [{{ 1.0 / 3.0 }}, 0.5]
}
)");
  // EXPECT_EQ, not a tolerance: the stored value must be the double that was computed.
  EXPECT_EQ(cfg.getValue<double>("a.third"), 1.0 / 3.0);
  EXPECT_EQ(cfg.getValue<std::vector<double>>("a.list"), (std::vector<double>{1.0 / 3.0, 0.5}));
}

// Guard: a large integral result already survives the round trip and must keep doing so.
TEST(Issue180, LargeResultRoundTrips) {
  const auto cfg = parse(R"(
struct a {
  z = {{ 2 ** 70 }}
}
)");
  EXPECT_EQ(cfg.getValue<double>("a.z"), 1180591620717411303424.0);
}

TEST(Issue180, DISABLED_ExpressionUsingLookupReadsAsInt) {
  const auto cfg = parse(R"(
struct a {
  n = 21
  twice = {{ $(a.n) * 2 }}
}
)");
  EXPECT_EQ(cfg.getValue<int>("a.twice"), 42);
}

// Guard: making integral results readable as int must not truncate non-integral ones.
TEST(Issue180, NonIntegralResultIsNotReadableAsInt) {
  const auto cfg = parse(R"(
struct a {
  half = {{ 7 / 2 }}
}
)");
  EXPECT_THROW(cfg.getValue<int>("a.half"), flexi_cfg::config::MismatchTypeException);
  EXPECT_DOUBLE_EQ(cfg.getValue<double>("a.half"), 3.5);
}

// ------------------------------------------------------------------------------------------------
// #181: integer literals outside the range of `int` threw a bare std::out_of_range ("stoi").
// ------------------------------------------------------------------------------------------------

TEST(Issue181, DISABLED_LiteralBeyondIntReadsAsInt64) {
  const auto cfg = parse(R"(
struct a {
  big = 3000000000
  max = 9223372036854775807
  min = -9223372036854775808
}
)");
  EXPECT_EQ(cfg.getValue<int64_t>("a.big"), 3000000000LL);
  EXPECT_EQ(cfg.getValue<int64_t>("a.max"), std::numeric_limits<int64_t>::max());
  EXPECT_EQ(cfg.getValue<int64_t>("a.min"), std::numeric_limits<int64_t>::min());
}

TEST(Issue181, DISABLED_LiteralBeyondInt64ReadsAsUint64) {
  const auto cfg = parse(R"(
struct a {
  umax = 18446744073709551615
}
)");
  EXPECT_EQ(cfg.getValue<uint64_t>("a.umax"), std::numeric_limits<uint64_t>::max());
}

TEST(Issue181, DISABLED_LargeLiteralInListAndExpression) {
  const auto cfg = parse(R"(
struct a {
  list = [1, 3000000000]
  sum = {{ 3000000000 + 1 }}
}
)");
  EXPECT_EQ(cfg.getValue<std::vector<int64_t>>("a.list"), (std::vector<int64_t>{1, 3000000000LL}));
  EXPECT_DOUBLE_EQ(cfg.getValue<double>("a.sum"), 3000000001.0);
}

TEST(Issue181, DISABLED_ReadingIntoNarrowTypeThrowsLibraryException) {
  const auto cfg = parse(R"(
struct a {
  big = 3000000000
}
)");
  // A flexi_cfg exception that names the key, not a bare std::out_of_range from std::stoi.
  EXPECT_THAT([&] { (void)cfg.getValue<int>("a.big"); },
              ThrowsMessage<Exception>(HasSubstr("a.big")));
}

TEST(Issue181, DISABLED_LiteralBeyondUint64IsAConfigErrorWithLocation) {
  constexpr std::string_view kCfg = R"(
struct a {
  way_too_big = 99999999999999999999999
}
)";
  EXPECT_THAT([&] { (void)parse(kCfg, "issue181"); },
              ThrowsMessage<flexi_cfg::config::InvalidConfigException>(HasSubstr("issue181:3")));
}

// ------------------------------------------------------------------------------------------------
// #183: `[override]` was dropped when the value contained a `$(...)` lookup, giving a
// DuplicateKeyException.
// ------------------------------------------------------------------------------------------------

TEST(Issue183, DISABLED_OverrideWithValueLookup) {
  const auto cfg = parse(R"(
struct a {
  b = 1
  c = 2
  b [override] = $(a.c)
}
)");
  EXPECT_EQ(cfg.getValue<int>("a.b"), 2);
}

TEST(Issue183, DISABLED_OverrideWithExpressionContainingLookup) {
  const auto cfg = parse(R"(
struct a {
  b = 1.5
  c = 2
  b [override] = {{ $(a.c) * 2 }}
}
)");
  EXPECT_DOUBLE_EQ(cfg.getValue<double>("a.b"), 4.0);
}

TEST(Issue183, DISABLED_OverrideWithLookupInListValue) {
  const auto cfg = parse(R"(
struct a {
  b = [1, 2]
  c = 3
  b [override] = [$(a.c), 4]
}
)");
  EXPECT_EQ(cfg.getValue<std::vector<int>>("a.b"), (std::vector<int>{3, 4}));
}

TEST(Issue183, DISABLED_FlatKeyOverrideWithValueLookup) {
  const auto cfg = parse(R"(
a.b = 1
a.c = 2
a.b [override] = $(a.c)
)");
  EXPECT_EQ(cfg.getValue<int>("a.b"), 2);
}

// Guard: an override must not leak onto the pairs that follow it.
TEST(Issue183, OverrideDoesNotLeakToNextPair) {
  constexpr std::string_view kCfg = R"(
struct a {
  b = 1
  b [override] = 2
  b = 3
}
)";
  EXPECT_THROW((void)parse(kCfg), flexi_cfg::config::DuplicateKeyException);
}

// Guard: without `[override]`, redefining a key with a lookup is still a duplicate.
TEST(Issue183, DuplicateWithLookupStillThrows) {
  constexpr std::string_view kCfg = R"(
struct a {
  b = 1
  c = 2
  b = $(a.c)
}
)";
  EXPECT_THROW((void)parse(kCfg), flexi_cfg::config::DuplicateKeyException);
}

// ------------------------------------------------------------------------------------------------
// #184: an undefined variable in a proto expression reported "map::at" (the error path looked up
// "$PARENT" instead of "$PARENT_NAME").
// ------------------------------------------------------------------------------------------------

TEST(Issue184, DISABLED_UndefinedVarInExpressionNamesVarAndReference) {
  constexpr std::string_view kCfg = R"(
struct p {
  proto t {
    v = {{ $X + $MISSING_VAR }}
  }
}
reference p.t as my_ref {
  $X = 1
}
)";
  EXPECT_THAT([&] { (void)parse(kCfg); },
              ThrowsMessage<Exception>(AllOf(HasSubstr("MISSING_VAR"), HasSubstr("my_ref"))));
}

TEST(Issue184, DISABLED_UndefinedVarInNestedStructExpression) {
  constexpr std::string_view kCfg = R"(
struct p {
  proto t {
    struct inner {
      v = {{ 2 * ${MISSING_VAR} }}
    }
  }
}
reference p.t as my_ref {
}
)";
  EXPECT_THAT([&] { (void)parse(kCfg); },
              ThrowsMessage<Exception>(AllOf(HasSubstr("MISSING_VAR"), HasSubstr("my_ref"))));
}

// Guard: the bare `$VAR` path already reports this properly and must keep doing so.
TEST(Issue184, UndefinedBareVarThrowsUndefinedReferenceVar) {
  constexpr std::string_view kCfg = R"(
struct p {
  proto t {
    v = $MISSING_VAR
  }
}
reference p.t as my_ref {
}
)";
  EXPECT_THAT(
      [&] { (void)parse(kCfg); },
      ThrowsMessage<flexi_cfg::config::UndefinedReferenceVarException>(HasSubstr("MISSING_VAR")));
}

// ------------------------------------------------------------------------------------------------
// #185: empty strings and escaped quotes were parse errors.
// ------------------------------------------------------------------------------------------------

TEST(Issue185, DISABLED_EmptyString) {
  const auto cfg = parse(R"(
struct a {
  s = ""
}
)");
  EXPECT_EQ(cfg.getType("a.s"), flexi_cfg::config::types::Type::kString);
  EXPECT_EQ(cfg.getValue<std::string>("a.s"), "");
}

TEST(Issue185, DISABLED_EmptyStringInList) {
  const auto cfg = parse(R"(
struct a {
  l = ["", "x", ""]
}
)");
  EXPECT_EQ(cfg.getValue<std::vector<std::string>>("a.l"), (std::vector<std::string>{"", "x", ""}));
}

TEST(Issue185, DISABLED_EmptyStringAsReferenceVar) {
  const auto cfg = parse(R"(
struct p {
  proto t {
    name = "pre_${S}_post"
    raw = $S
  }
}
reference p.t as r {
  $S = ""
}
)");
  EXPECT_EQ(cfg.getValue<std::string>("r.name"), "pre__post");
  EXPECT_EQ(cfg.getValue<std::string>("r.raw"), "");
}

TEST(Issue185, DISABLED_EscapedQuote) {
  const auto cfg = parse(R"(
struct a {
  s = "say \"hi\""
}
)");
  EXPECT_EQ(cfg.getValue<std::string>("a.s"), R"(say "hi")");
}

TEST(Issue185, DISABLED_EscapedBackslash) {
  const auto cfg = parse(R"(
struct a {
  s = "C:\\dir\\"
}
)");
  EXPECT_EQ(cfg.getValue<std::string>("a.s"), R"(C:\dir\)");
}

// Guard: an ordinary string keeps its content exactly (only the delimiting quotes are removed).
TEST(Issue185, PlainStringUnchanged) {
  const auto cfg = parse(R"(
struct a {
  s = "plain value with spaces"
}
)");
  EXPECT_EQ(cfg.getValue<std::string>("a.s"), "plain value with spaces");
}

// ------------------------------------------------------------------------------------------------
// #186: a nested Reader lost its parent path in error messages.
// ------------------------------------------------------------------------------------------------

TEST(Issue186, DISABLED_NestedReaderErrorNamesFullPath) {
  const auto cfg = parse(R"(
struct outer {
  struct inner {
    x = 1
  }
}
)");
  const auto inner = cfg.getValue<flexi_cfg::Reader>("outer").getValue<flexi_cfg::Reader>("inner");
  EXPECT_THAT([&] { (void)inner.getValue<int>("missing"); },
              ThrowsMessage<Exception>(HasSubstr("outer.inner.missing")));
}

// Guard: a Reader built from a dotted key already carries the full path.
TEST(Issue186, ReaderFromDottedKeyNamesFullPath) {
  const auto cfg = parse(R"(
struct outer {
  struct inner {
    x = 1
  }
}
)");
  const auto inner = cfg.getValue<flexi_cfg::Reader>("outer.inner");
  EXPECT_THAT([&] { (void)inner.getValue<int>("missing"); },
              ThrowsMessage<Exception>(HasSubstr("outer.inner.missing")));
}

// Guard: reading through a nested Reader returns the same values as a dotted key.
TEST(Issue186, NestedReaderReadsValues) {
  const auto cfg = parse(R"(
struct outer {
  struct inner {
    x = 1
  }
}
)");
  const auto inner = cfg.getValue<flexi_cfg::Reader>("outer").getValue<flexi_cfg::Reader>("inner");
  EXPECT_EQ(inner.getValue<int>("x"), cfg.getValue<int>("outer.inner.x"));
}
