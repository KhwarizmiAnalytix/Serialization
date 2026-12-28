"""Supported, documented setup options. Arbitrary build-tool flags are rejected."""

from typing import TypedDict


class _SetupOptionRequired(TypedDict):
    name: str
    cache: str
    kind: str


# typing.NotRequired needs Python 3.11; Ubuntu 22.04 CI images ship 3.10, so
# the optional key lives in a total=False subclass instead.
class SetupOption(_SetupOptionRequired, total=False):
    choices: list[str]


OPTIONS: list[SetupOption] = [
    {"name": "shared", "cache": "BUILD_SHARED_LIBS", "kind": "bool"},
    {
        "name": "compile-commands",
        "cache": "CMAKE_EXPORT_COMPILE_COMMANDS",
        "kind": "bool",
    },
    {
        "name": "install-includedir",
        "cache": "CMAKE_INSTALL_INCLUDEDIR",
        "kind": "string",
    },
    {"name": "install-libdir", "cache": "CMAKE_INSTALL_LIBDIR", "kind": "string"},
    {"name": "prefix-path", "cache": "CMAKE_PREFIX_PATH", "kind": "string"},
    {"name": "testing", "cache": "SERIALIZATION_BUILD_TESTING", "kind": "bool"},
    {
        "name": "cache-backend",
        "cache": "SERIALIZATION_CACHE_TYPE",
        "kind": "enum",
        "choices": ["none", "ccache", "sccache", "buildcache"],
    },
    {"name": "cache", "cache": "SERIALIZATION_ENABLE_CACHE", "kind": "bool"},
    {"name": "clangtidy", "cache": "SERIALIZATION_ENABLE_CLANGTIDY", "kind": "bool"},
    {"name": "coverage", "cache": "SERIALIZATION_ENABLE_COVERAGE", "kind": "bool"},
    {"name": "fix", "cache": "SERIALIZATION_ENABLE_FIX", "kind": "bool"},
    {"name": "icecc", "cache": "SERIALIZATION_ENABLE_ICECC", "kind": "bool"},
    {"name": "sanitizer", "cache": "SERIALIZATION_ENABLE_SANITIZER", "kind": "bool"},
    {"name": "spell", "cache": "SERIALIZATION_ENABLE_SPELL", "kind": "bool"},
    {"name": "valgrind", "cache": "SERIALIZATION_ENABLE_VALGRIND", "kind": "bool"},
    {
        "name": "sanitizer-types",
        "cache": "SERIALIZATION_SANITIZER_TYPE",
        "kind": "string",
    },
]
