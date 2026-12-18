# vcpkg triplet (doc/cmake_conventions.md "vcpkg")
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Darwin)
set(VCPKG_OSX_ARCHITECTURES arm64)
set(VCPKG_BUILD_TYPE release)
# The system's openssl.cnf belongs to the system's OpenSSL version
set(OPENSSL_NO_AUTOLOAD_CONFIG ON)
