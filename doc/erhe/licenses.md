# erhe_licenses

Stability: experimental

The interface to the third-party licence data a program carries: `erhe::licenses::get_entries()`
(`erhe_licenses/licenses.hpp`) returns the libraries the program contains and then its assets by others, each with
name, SPDX identifier, purpose, origin URL, copyright line and licence text.

The library is header only. The definition is generated at configure time from
`cmake/third_party_licenses.json` (`doc/cmake_conventions.md` "Third-party licences") into
`<build>/licenses/<program>_licenses.cpp`, which is added to the program's sources. The editor and
power_deluxe show licences: such a program links `erhe::licenses` and is given its file by
`cmake/third_party_licenses.cmake` and `scripts/third_party_licenses.py`.
