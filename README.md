# Flexi Config Reader

Flexi Config Reader is a configuration language that employs a template-reference syntax
in order to express repetitive & structured configuration parameters in a more concise
manner. Usage of these constructs is optional. At its core, the syntax uses concepts
similar to those found in json & toml: nested structures of key/value pairs. One can draw
parallels between some of the features found in this syntax and those made available by
the jinja templating python library.

## Core concepts

The syntax has three core concepts:

1. [`struct`](#struct-keyword) - This is a concrete entry of data. A `struct` may contain other `struct`s as
   well as key/value pairs.
2. [`proto`](#proto-keyword) - The `proto` keyword is used to define a template, which can be used to create
   a `struct`. A `proto` may contain other `struct`s, `reference`s (see below), as well as
   key/value pairs. The values in a proto (and all sub-objects) may be represented by a variable.
3. [`reference`](#reference-keyword) - The `reference` keyword is used to turn a `proto` into a concrete
   `struct`. The `proto` is `reference`d, given a name, and all contained variables are given a value.

In summary, a `proto` that is `reference`d, effectively becomes a `struct`.

## Other concepts

1. `include` syntax - existing configuration files may be included by other files. There
   are no restrictions around a `proto` being defined in one file, then `reference`d in
   another file. This highlights one of the advantages of this syntax: the ability to
   define a generic set of templates in one file, which will be used to produce multiple,
   repeated concrete structs with different names and parameters in a different file.
   The same config files may not be included twice
2. `include_relative` syntax - Same as `include`, except nested paths will resolve from the
   included file's path instead of from the base file's path. See `examples/config_example12.cfg`
   for an example of this keyword. The list of `include_relative` statements must come after all `include`
   statements in a config file.
3. optional attributes for includes: `[optional]` and `[once]`
   - e.g. `include [once] base.cfg` allows including the same file twice, which may be useful if some base values or 
   structure is defined in a separate file that may be transitively included from multiple places.
   By default, the parser will fail when it encounters a duplicate include, this leads to duplicate key definitions.
   - e.g. `include [optional] file_may_not_exist.cfg` enables a config to reference files that may be missing.
   By default, the parser will fail when it encounters a missing file.
4. Environment variables - Environment variables may be referenced in `include` or `include_relative` statements
   using the syntax `${ENV_VAR_NAME}`. If the environment variable is not set, the reference
   will be replaced with an empty string.
5. [key-value reference](#key-value-references) - Much like bash, the syntax provides the ability
   to reference apreviously defined value by its key, and assign it to another key.
6. Appended keys - While a `proto` defines a templated `struct`, one can add additional keys
   to the resulting `struct` when the `proto` is referenced.
7. `[override]` - By default, a key can be specified once and only once in the config file. Using 
   the `[override]` keyword allows a value that was previously specified in the config to be
   overridden with a new value.
8. Fully qualified keys - One may define the configuration parameters using a combination
   of the tree-like structure found in json along with fully qualified key value pairs.
   These can not be mixed within the same file however.

While whitespace (except for following the `struct`, `proto`, `reference`, and `as` keywords)
is not significant it is convenient in order to better view the structure of the configuration parameters.

## Syntax details

### `struct` keyword

The `struct` keyword is used to define a structure of data, e.g.

```
struct foo {

  key1 = 0
  key2 = 1.4
  key3 = "string"

  struct bar {
    nested_key = 0
    baz = 3.14
  }

}
```

As mentioned above, a `struct` may contain key/value pairs as well as other `struct`, `proto`, or `reference` blocks.
When using the `struct` syntax, fully-qualified (or dotted) keys are not allowed within the struct. The above example
would result in the following fully-qualified key/value pairs:

```
foo.key1 = 0
foo.key2 = 1.4
foo.key3 = "string"
foo.bar.nested_key = 0
foo.bar.baz = 3.14
```

### `proto` keyword

The `proto` keyword is used to define a templated definition of a `struct`, e.g.

```
struct protos {

  proto foo {
    key1 = 0
    key2 = 1.4
    key3 = $KEY3

    struct bar {
      key_a = 0x1A2B
      key_b = $KEY_B
    }
  }

}
```

The above example defines a `proto` called "foo" with two concrete keys and a variable key `key3`. There is
also a nested struct (which also contains a contrete key and a variable key `key_b`).

This `proto` does not add anything to the configuration parameters as is. It must be `reference`d in order to
turn it into a concrete `struct` of data.

A `proto` may only be declared once. Declaring the same one twice -- in two included files, or in one file
that declares the same enclosing `struct` twice -- is an error naming both declarations, rather than the two
being merged:

```
Duplicate proto 'foo.bar' declared at a.cfg:3 (from main.cfg:5) and b.cfg:3 (from main.cfg:6).
Merging protos is not supported; declare it once, or give the two different names.
```

Each location names the declaration and, where the file was included, the `include` that pulled it in.

#### Variable

Keys within a `proto` (or any `struct` nested within a `proto`) may be assigned a "variable" which will be resolved later as explained below. A variable begins with a `$` and is followed by a variable name matching `[A-Z0-9_]+`. The variable name may optionally be enclosed in a set of curly braces (e.g. `{...}`).

Variables may also be used within strings (e.g. `"foo.$BAR.baz"`), within a [key-value reference](#key-value-references), in a list (e.g. `[0, ${ONE}, 2]`) or in an [expression](#mathematical-expressions) (e.g. `{{ 0.5 * ($MIN + ${MAX}) }}`)

### `reference` keyword

The `reference` keyword is used to turn a `proto` into a `struct`. Following on from the example above:

```
reference protos.foo as fuzz {
  $KEY3 = "apple"
  $KEY_B = 3.14159
  +extra_key = 0x7FF
}
```

The above example introduces the following concepts:

1. When referencing a `proto`, the fully qualified name of the proto must be used (i.e. `protos.foo` instead of `foo`).
2. The variables `$KEY3` and `$KEY_B` that were introduced in `protos.foo` and `protos.foo.bar` respectively are given values when the `proto` is `reference`d. These variables can be used in the following situations as explained [above](#variable)
    - Alone, as the value in a key/value pair
    - Within a string value (e.g. `key = "refer.to.$KEY3.thing"`)
    - Within a [key-value reference](#key-value-references) (e.g. `key = $(reference.$THIS.var)`)
    - Within a list
    - Within an expression
3. `+extra_key` is an appended key. The `proto` "protos.foo" does not contain this key, but the resulting `struct fuzz`
   will contain this additional key.

NOTE: There is a special variable `$PARENT_NAME` which can be used to assign the value of the containing parent key to a variable defined in a proto (e.g. we could write `$KEY3 = $PARENT_NAME` which would assign the value `"fuzz"` to `$KEY3`).

The above `reference` could be defined as follows using the `struct` syntax:

```
struct fuzz {
  key1 = 0
  key2 = 1.4
  key3 = "apple"
  extra_key = 0x7FF

  struct bar {
    key_a = 0x1A2B
    key_b = 3.14159
  }
}
```

NOTE: A `proto` with no variables may be referenced using empty curly braces, e.g. The following is valid syntax:

```
proto foo {
  bar = 1
  baz = "test"
}

reference foo as copy {}
```

This construct is useful when you want to fully define a portion of the config and then reference (i.e. copy) it in other places within the config file.

### Key-value references

As mentioned above, existing values may be referenced by their key in order to define a different key/value pair. E.g.

```
struct foo {
  key1 = 0
  key2 = 1.4
}

struct bar {
  key1 = 1
  key2 = $(foo.key2)
}
```

In this case, the key `bar.key2` is given the value of `foo.key2`, or in this case `1.4`. This construct can be
used within the `struct`, `proto` or `reference` constructs. The syntax is `$(path.to.key)`. As mentioned in the
[`reference` section](#reference-keyword), a key-value reference may include variables internally (e.g. `$(path.to.$KEY)`.

### Supported value types

The following value types are supported:

1.  *Integers* (signed or unsigned)
2.  *Floating point* (standard or scientific notation)
3.  *Hexadecimal* (i.e. 0x[0-9a-fA-f]+, upper- or lower-case characers are supported). These resolve to an integer
4.  *Strings* - Any set of characters enclosed by double-quotes
5.  *Boolean* (`true` or `false`)
6.  *List/Array* - a bracket-enclosed, comma-separated list of same-typed values from the types listed above (i.e. one may define a list of strings or floating-point numbers, but not a mixed combination of the two). The exception to this rule is that lists may contain variables (e.g. `$VAR`), [key-value references](#key-value-references) and/or [expressions](#mathematical-expressions), but when resolved, the list elements must be homogeneous.

### Mathematical expressions

The config syntax also supports the ability to express mathematical expressions using numbers and [key-value references](#key-value-references). When using key-value references within a mathematical expression, the value must evaluate to a numeric value (chained references are allowed as long as the end of the chain is numeric). Mathematical expressions are enclosed within a set of opening and closing curly braces (i.e. `{{` and `}}`). The keyword `pi` may also be used to represent the value of pi more precisely.

The following operators are supported:
*  `+` - plus (both binary and unary)
*  `-` - minus (both binary and unary)
*  `*` - multiply
*  `/` - divide
*  `^` or `**` - power
*  `pi` - the value of pi
*  `(` and `)` - Parentheses grouping operations

The following example:

```
struct foo {
  key1 = 1.25
  key2 = -2
  val = {{ $(foo.key1) * $(foo.key2) + 2*pi }}
}

struct bar {
  key1 = 1e-2
  key2 = {{ $(foo.val) * $(bar.key1) ^ 0.5 + 10 }}
}
```

will evaluate to:

```
struct foo {
  key1 = 1.25
  key2 = -2
  val = 3.78318
}

struct bar {
  key1 = 1e-2
  key2 = 10.378318
}
```

### `[override]` keyword

As mentioned above, a leaf key can be specified once and only once in the config file (e.g. `foo.bar` and `baz.bar` are unique keys). Using the `[override]` keyword allows the value of a key 
that was previously specified in the config to be overridden with a new value. In order to use 
`[override]` the key/value pair must exist elsewhere in the config (using `[override]` on a key not previously defined will result in an error). In addition, the type of the override must match the previously defined value. 

An example of usage can be found in [config_example1.cfg](examples/config_example1.cfg) and is shown below:

```
struct foo {
  bar = 0
  baz = 2
  buzz = "string"
}

a = $(baz)
b = {{ $(baz) }}
c = $(a)

...

struct foo {
  baz [override] = -7
  buzz [override] = 13  # <-- This results in an error due to the type change
}
```

With the above example, the fully resolved config will be (ignoring the error highlighted above):

```
struct foo {
  bar = 0
  baz = -7
  buzz = "string"
}

a = -7
b = -7
c = -7
```

Note that the `[override]` keyword must come after the key and before the `=`, but spacing does 
not matter.

### Comments

The hash (`#`) symbol is used to add comments within a config file (think python syntax). Any characters after the `#` will be considered part of the comment until the end-of-line. This allows for trailing comments. While there is no multi-line comment character, multi-line comments can be achieved by placing a `#` at the beginning of each line.

```
# Comments can start at the beginning of a line

   # Leading spaces are also okay

struct foo {  # A trailing comment works like this
  key1 = 0
  # comments can also be embedded in a struct/proto/reference
  key2 = "a"  # We might leave a comment here to explain this variable
}

# A multi-line comment might look something
# like this, which is basically just a few
# normal comments in a row.
```

See [`config_example3.cfg`](examples/config_example3.cfg) and [`config_example5.cfg`](examples/config_example5.cfg) for additional examples of comment usage.

## Extras

### Tracing where a value came from

`Reader::dump` writes each entry with the file and line it was defined on, followed by the chain
of steps that brought it there, read from the nearest cause outwards:

```
a = 0  # config_example10.cfg:3 (from config_example10.cfg:2 <- config_example10.cfg:10)
```

That is: defined on line 3, contributed by the proto on line 2, reached through the `reference` on
line 10. A location is only ever named once per chain -- several steps can share a line, and
repeating it would say nothing new.

An `include` is a step like any other, so a value from an included file names the statement that
pulled its file in, at every level of a nested include:

```
num_from_env3 = 333  # env/env_example3.cfg:2 (from env/env_example2.cfg:1 <- config_example13.cfg:2)
```

Read outwards: the value is on line 2 of `env_example3.cfg`, which `env_example2.cfg` included on
its line 1, which `config_example13.cfg` included on its line 2.

`struct`, `proto` and `reference` headers can carry the same comment, which says where the shape of
the config comes from -- in particular which `reference` produced a given struct. It is off by
default, since a location on every header makes a dump substantially noisier:

```cpp
cfg.dump(std::cout, flexi_cfg::DumpOptions{.show_header_source = true});
```

```
struct front {  # config_example9.cfg:7 (from config_example9.cfg:18)
    struct left {  # config_example9.cfg:8 (from config_example9.cfg:7 <- config_example9.cfg:18)
        name = front  # config_example9.cfg:18 (from config_example9.cfg:7 <- config_example9.cfg:9)
    }
}
```

`struct front` is the proto declared on line 7, instantiated by the `reference` on line 18.

`DumpOptions` also has `show_source`, on by default, which controls the comment on values, and
`base_indent`, the indentation level the top of the tree is rendered at. `show_source` and
`show_header_source` cover disjoint sets of lines, so headers can be annotated on their own.

### JSON Output

When interfacing with other systems and tools that don't support FlexiConfig natively it's often helpful to have a JSON representation of the fully materialized FlexiConfig tree. To export a config to a JSON string, you can use one of the following options:

```cpp
#include <flexi_cfg/reader.h>
#include <flexi_cfg/visitor-json.h>

// Parse the config
auto cfg = flexi_cfg::Parser::parse(std::filesystem::path("config.cfg"));

// Human readable indented JSON format
auto visitor = flexi_cfg::visitor::PrettyJsonVisitor();
cfg.visit(visitor);
std::string json = visitor;
  
// Compact JSON format
auto visitor = flexi_cfg::visitor::JsonVisitor();
cfg.visit(visitor);
std::string json = visitor;
```

```python
import flexi_cfg

# Parse the config
cfg = flexi_cfg.parse("config.cfg")

# Human readable indented JSON format
json = cfg.json(pretty=True)

# Compact JSON format
json = cfg.json()
```

### Introspection with Visitor API

The C++ API provides a [visitor pattern](https://en.wikipedia.org/wiki/Visitor_pattern) through `flexi_cfg::Reader.visit(visitor)` to traverse the fully materialized FlexiConfig tree. This API offers a way to examine the configuration structure and data without requiring prior knowledge of specific `keys` or `types` in your code. One example of its utility is the [JSON Output](#json-output) functionality; additional formats can be similarly supported with ease.

Implement a visitor `class` that matches one or more of the following [&lt;concepts&gt;](https://en.cppreference.com/w/cpp/language/constraints) and pass it to the `flexi_cfg::Reader` which will then invoke the respective callback functions as it encounters the various FlexiConfig elements the visitor is interested in:

- [flexi_cfg::visitor::KeyVisitor](include/flexi_cfg/visitor.h)
- [flexi_cfg::visitor::IntValueVisitor](include/flexi_cfg/visitor.h)
- [flexi_cfg::visitor::FloatValueVisitor](include/flexi_cfg/visitor.h)
- [flexi_cfg::visitor::StringValueVisitor](include/flexi_cfg/visitor.h)
- [flexi_cfg::visitor::BoolValueVisitor](include/flexi_cfg/visitor.h)
- [flexi_cfg::visitor::ListVisitor](include/flexi_cfg/visitor.h)
- [flexi_cfg::visitor::StructVisitor](include/flexi_cfg/visitor.h)


# Parsers

## C++
The C++ implementation uses the [`taocpp::pegtl`](https://github.com/taocpp/PEGTL) library to define the grammar.
`PEGTL` uses a templatized syntax to define the grammar (which can be found [here](include/flexi_cfg/config/grammar.h)).  This is used
for parsing the raw config file, along with a set of [actions](include/flexi_cfg/config/actions.h) which define how to act on the parse
output.  Once the raw config files are parsed, there is a second pass that does the following:
1. Finds all protos defined in the parsed output
2. Merges all nested structs into a single struct
3. Resolves all references (and their associated variables), turning references to `proto`s into `struct`s.
4. Unflattens any flat key/value pairs
5. Resolves key-value references

`PEGTL` also provides some additional functionality to analyze the defined grammar and to generate a parse-tree from a supplied configuration file.

### Supported toolchains

The library is C++20 and requires CMake 3.28 or newer. CI builds and tests every release against:

| | Oldest supported | Newest tested |
|---|---|---|
| GCC | 12 | 14 |
| Clang | 16 | 22 |
| Apple Clang | whatever ships with the current `macos-latest` runner | |

Newer toolchains are also built in a non-blocking job that tracks the latest stable LLVM release, so
breakage tends to show up here before it reaches you. Older compilers than the ones listed may work
but are not tested; the floor rose to GCC 12 / Clang 16 when the Ubuntu 22.04 CI images were retired.

### Dependencies

The following dependencies are required in order to compile the code:

 *  [`PEGTL`](https://github.com/taocpp/PEGTL) - The core library used for implementing the PEG-based parser
 *  [`magic_enum`](https://github.com/Neargye/magic_enum.git) - A header only library providing static reflection for enums
 *  [`{fmt}`](https://github.com/fmtlib/fmt.git) - A formatting library that provides an alternative to c stdio and C++ iostreams
 *  [`range-v3`](https://github.com/ericniebler/range-v3.git) - A range library for C++14/17/20
 *  [`googletest`](https://github.com/google/googletest.git) - The Google unit testing framework

Under CMake these dependencies are automatically collected/installed via `FetchContent`; the only one that can be
supplied from a pre-installed location is `magic_enum`, via `CFG_MAGIC_ENUM_DIR`. Under Bazel they come from the
[Bazel Central Registry](https://registry.bazel.build) and are pinned in [`MODULE.bazel`](MODULE.bazel).

### Build

The project can be built with either CMake or Bazel. Both build the same sources and run the same tests; pick
whichever fits your setup.

#### CMake

While there are a variety of ways to use cmake, these simple steps should lead to a successful build:

From the root of the source tree:
```
mkdir build
cd build
cmake ..
make
```

Or alternatively, using `ninja`:

```
mkdir build
cd build
cmake -G Ninja ..
ninja
```

#### Bazel

Bazel 8 and 9 are both supported. [`.bazelversion`](.bazelversion) pins the version used by default, which
[Bazelisk](https://github.com/bazelbuild/bazelisk) will fetch for you. From the root of the source tree:

```
bazel build //...
bazel test //...
```

Dependencies are resolved through bzlmod, so no manual setup is needed. `bazel test //...` covers the C++ unit
tests, the python bindings, and a pass of `config_build` over every example config.

Note that CMake and Bazel can share a source tree: [`.bazelignore`](.bazelignore) lists the usual CMake build
directory names so that Bazel does not try to load the `BUILD` files that CMake's fetched dependencies bring with
them. If you use a build directory that is not listed there, add it.

#### Sanitizers

Both build systems can run the suite under AddressSanitizer and UndefinedBehaviorSanitizer:

```
cmake -B build -DCFG_SANITIZE=ON -DCMAKE_BUILD_TYPE=Debug && cmake --build build && (cd build && ctest)
bazel test --config=sanitize //...
```

The two flag lists are declared separately (in `CMakeLists.txt` and `.bazelrc`) and
`scripts/check_sanitizer_flags.py` fails CI if they ever differ.

#### Code coverage

Coverage is collected through Bazel, with either compiler:

```
bazel coverage --config=coverage //...
genhtml -o coverage-html "$(bazel info output_path)/_coverage/_coverage_report.dat"
```

Only `//src` and `//include` are instrumented; coverage of the tests themselves, or of the
dependencies, is not what the report is about.

gcc and clang collect coverage by different means — gcov data versus LLVM profile data — and the
two use different collectors. `--config=coverage` handles gcc as written, and macOS selects the
LLVM path on its own, being clang-only. On Linux the compiler comes from `CC`/`CXX`, which a
bazelrc cannot see, so building with clang there needs the LLVM path named explicitly:

```
bazel coverage --config=coverage --config=coverage-llvm //...
```

That path runs `llvm-profdata` and `llvm-cov` by name, so both must be on `PATH` — the LLVM
packages install versioned names such as `llvm-profdata-17`, so symlink or alias them.

CI runs the same commands on every push to `main` — after the merge, not on each pull request,
because the question it answers ("what does the suite miss?") is about `main`, and an
instrumented build is slow. The `coverage` job runs once per compiler, publishes the HTML report
and the raw `.lcov` tracefile as build artifacts kept for 90 days, and prints the totals on the
run's summary page. It can also be run by hand against a branch from the Actions tab, or with
`gh workflow run "CI Linux" --ref <branch>`.

##### Coverage from a CMake build

`CFG_COVERAGE=ON` instruments a CMake build for anyone not using Bazel. It picks the flags from
the compiler — `--coverage` for gcc, `-fprofile-instr-generate -fcoverage-mapping` for clang —
and forces `-O0 -g`, because optimized code reports counts against lines the source does not
have:

```
cmake -S . -B build/coverage -G Ninja -DCFG_COVERAGE=ON -DENABLE_CLANG_TIDY=OFF
cmake --build build/coverage
```

Unlike Bazel's `--instrumentation_filter`, this instruments everything that gets compiled,
dependencies included, so the filtering moves to the reporting step.

With gcc, the counters land beside the object files and `lcov` collects them:

```
TEST_DIR=env ctest --test-dir build/coverage
lcov --capture --directory build/coverage --output-file coverage.lcov \
     --include "$PWD/src/*" --include "$PWD/include/*"
genhtml -o coverage-html coverage.lcov
```

With clang, each test writes an LLVM profile at exit, so give `LLVM_PROFILE_FILE` a `%p` to keep
the runs from overwriting each other, then merge them and name every test binary:

```
LLVM_PROFILE_FILE="$PWD/build/coverage/profraw/%p.profraw" TEST_DIR=env ctest --test-dir build/coverage
llvm-profdata merge -sparse build/coverage/profraw/*.profraw -o coverage.profdata
llvm-cov show build/coverage/tests/config_parse_test \
    $(ls build/coverage/tests/*_test | tail -n +2 | sed 's/^/-object /') \
    -instr-profile=coverage.profdata -format=html -output-dir=coverage-html \
    -ignore-filename-regex='_deps|/usr/|tests/'
```

The Bazel path remains the one CI runs, and is the one to reach for when the two disagree.

#### Pre-commit hooks

Bazel `BUILD` and `.bzl` files are checked with [buildifier](https://github.com/bazelbuild/buildtools).
CI fails on any formatting or lint problem; to catch it before pushing, enable the same hooks locally:

```
pip install pre-commit
pre-commit install
```

### Tests

All C++-based tests can be found in the the [`tests`](tests) directory. Any new tests should be added here as well.
As mentioned above, the [Google testing framework](https://github.com/google/googletest) is used for testing. Once
the code is built, the tests can be run by executing `ctest` from the build directory. Refer to the
[`ctest`](https://cmake.org/cmake/help/latest/manual/ctest.1.html) documentation for further details. The tests can
also be run individually by executing the individual gtest binaries from the `tests` directory within your build
directory. See the googletest documentation for options.

### Examples

In addition to the tests, there are a number of simple applications that provide example code for the library usage.

 *  [`config_build`](src/config_build.cpp) - This application can be used to parse a config file and build the resulting config tree. Usage: `./src/config_build ../examples/config_example5.cfg`.
 *  [`config_reader_example`](src/config_reader_example.cpp) - This reads the [`config_example5.cfg`](examples/config_example5.cfg) configuration file and attempts to read a variety of variables from it. This uses a verbose mode, which generates a lot of debug printouts, tracing the parsing and construction of the config data.

## Python

Python bindings for this library are provided via pybind11. These bindings are not built by default, but can be enabled by setting
`CFG_PYTHON_BINDINGS=ON` via cmake.  The installation directory of these bindings can also be specified by setting
`CFG_PYTHON_INSTALL_DIR`. If this variable is not set, the default system directory will be used. e.g. From the root of the repo:

```
mkdir build
cd build
cmake -DCFG_PYTHON_BINDINGS=ON -DCFG_PYTHON_INSTALL_DIR=/my/custom/path ..
ninja
ninja install
```
