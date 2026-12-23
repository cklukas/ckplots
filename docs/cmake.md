# Use from CMake

ckplots needs CMake 3.20 or later and a C++20 compiler: GCC 12 or later, Clang,
Apple Clang or MSVC. It has no other dependencies.

## Installed

```sh
cmake -S ckplots -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
cmake --install build --prefix /usr/local
```

```cmake
find_package(ckplots 0.1 REQUIRED)
target_link_libraries(app PRIVATE ckplots::ckplots)
```

For another prefix, add it to `CMAKE_PREFIX_PATH`. Below version 1.0 a package
is accepted for the same minor version only.

## As a folder of your project

```cmake
add_subdirectory(ckplots)
target_link_libraries(app PRIVATE ckplots::ckplots)
```

The tests, the examples, the install rules and "warnings are errors" are then
off. The same works with `FetchContent`.

## Targets

| Target | Contains | Include |
|---|---|---|
| `ckplots::cplot` | charts, scenes, SVG | `<cplot/cplot.hpp>` |
| `ckplots::cdiagram` | diagrams from Mermaid text | `<cdiagram/render.hpp>` |
| `ckplots::base` | errors, limits, text, YAML, maths | `<cworks/...>`, `<ckplots/math.hpp>` |
| `ckplots::ckplots` | all of them | |

The targets bring C++20 and the include folders with them. Every header can be
included alone and compiles without warnings under `-Wall -Wextra -Wconversion`
and `/W4`. The libraries are static.

## Options

| Option | On its own | In your project | |
|---|---|---|---|
| `CKPLOTS_BUILD_TESTS` | on | off | the test suite |
| `CKPLOTS_BUILD_EXAMPLES` | on | off | the programs in `examples/` |
| `CKPLOTS_BUILD_FUZZERS` | off | off | libFuzzer programs, with Clang |
| `CKPLOTS_WARNINGS_AS_ERRORS` | on | off | |
| `CKPLOTS_INSTALL` | on | off | install rules and the CMake package |

The libraries set `-ffp-contract=off` (MSVC: `/fp:strict`) for their own files,
which the [equal output](output.md#the-same-bytes-everywhere) depends on. Do not
compile them with `-ffast-math`.
