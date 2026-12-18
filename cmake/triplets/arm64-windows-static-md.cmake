# vcpkg triplet (doc/cmake_conventions.md "vcpkg")
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
# Release and debug: the C runtime of a library has to match the program
# The system's openssl.cnf belongs to the system's OpenSSL version
set(OPENSSL_NO_AUTOLOAD_CONFIG ON)
