# Gumbo 0.14.1 C++ port

Imported from the maintained [gumbo-parser 0.14.1 release](https://codeberg.org/gumbo-parser/gumbo-parser/src/tag/0.14.1).
The exact archive is `https://codeberg.org/gumbo-parser/gumbo-parser/archive/0.14.1.zip`,
SHA-256 `86e85e74f415dff84aac2f1861a0d2a73c9772456317cea535865b28fe8f98fd`.
Upstream copyright notices are retained; the Apache 2.0 license is provided in
`LICENSE.txt`. Local modifications are identified in each changed implementation
or header. The implementation files have been renamed from `.c` to `.cpp` and
compile as C++98-compatible code using Visual Studio 2008.

## Compatibility changes

- C99 designated tag-set compound literals become immutable lookup tables in
  `tag_sets.h`, retaining constant-time membership tests and namespace masks.
  VS2008 compiles the generated tables directly. A compile-time check requires
  regenerating the tables if the tag enumeration changes.
- Other compound literals become named constants. Allocator and vector pointer
  conversions are explicit `static_cast` operations. Parse-flag operations are
  explicitly converted back to their enum type.
- Boolean tokenizer results explicitly map to `RETURN_SUCCESS` or
  `RETURN_ERROR`, preserving the C parser's numeric semantics.
- `compat.h` supplies only the fixed-width unsigned integer types used by Gumbo
  when building with VS2008, and the local POSIX string comparison aliases.
  C++ uses its built-in `bool`. No replacement STL containers are introduced;
  Gumbo's own allocator-based plain data structures remain intact.
- `Triton.def` lists the public exports and marks constants as data.
  `exports.h` supplies the DLL import attribute for Windows consumers.
  The API retains its existing `extern "C"` linkage.
- Imported code is formatted with tabs, Allman braces, and separate statements.
  Generated entity and tag data remain data, with no runtime generation step.

## Warning and initialization review

Both Debug and Release are checked at `/W4`, without blanket warning disables.
The project defines `_CRT_SECURE_NO_WARNINGS` for the imported implementation;
this is a build-local policy for Gumbo's existing CRT usage, not a public-header
side effect.

| Finding | Resolution |
| --- | --- |
| C4244: narrowing `tolower` results and signed character input | Compare integer results; convert input bytes to `unsigned char` before calling `tolower`. |
| C4244: UTF-8 lead byte stored as `char` | Explicit byte conversion; Unicode cases verify preserved encoded bytes. |
| C4245: negative unsigned index sentinels | Explicit destination-type conversions retain the existing sentinel and wrap-to-zero behavior. |
| C4389: assertion helper compares `strlen` with buffer length | Use `size_t` for the string length. |
| C4701: token may be uninitialized when reprocessed | Initialize the local token aggregate defensively; normal first iteration still lexes it. |
| C4702: trailing returns after exhaustive branches | Remove redundant unreachable returns. |
| C4510/C4512/C4610: const aggregate members inhibit generated C++ operations | Remove member-level const from internal record types; the lookup arrays themselves remain const. |
| C4268: marker relies on implicit static initialization | Supply an explicit aggregate initializer. |
| C4100/C4189: callback parameters and assertion-only values | Explicit `(void)` uses retain signatures and evaluation in both configurations. |
| Valueless attribute value-position fields contain uninitialized heap data | Initialize `value_start` and `value_end` to `kGumboEmptySourcePosition`. |

The last issue also exists in unmodified 0.14.1. Its differential comparison
normalizes only these undefined positions in the reference output and separately
requires the DLL's positions to be zero. Defined source metadata, trees, error
types/locations, allocation counts, and all other recorded fields are compared.
