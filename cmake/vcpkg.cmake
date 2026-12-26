# Installs the packages of vcpkg.json and defines their targets: OpenSSL::SSL, OpenSSL::Crypto
# and, but for Android, miniupnpc::miniupnpc and libnatpmp::natpmp (doc/cmake_conventions.md "vcpkg"). vcpkg runs on its own here, not as the
# toolchain file, so it affects no other package and works in existing build trees.

# The packages have the versions of this vcpkg commit
set(_vcpkg_commit 97085b00efdb109e522b6a19ee6261358b3a7b31)
set(_vcpkg_sha256 3cf1c432cf81f85264ea9d33dd27febc1a7d158c9c5dee276160d4a0574fd628)

if (CPM_SOURCE_CACHE)
    set(_vcpkg_cache "${CPM_SOURCE_CACHE}/vcpkg")
else ()
    set(_vcpkg_cache "$ENV{CPM_SOURCE_CACHE}/vcpkg")
endif ()
# Short, because the paths below it reach the length limit of Windows
string(SUBSTRING "${_vcpkg_commit}" 0 10 _vcpkg_name)
set(_vcpkg_root "${_vcpkg_cache}/${_vcpkg_name}")

if (CMAKE_HOST_WIN32)
    set(_vcpkg_program   "${_vcpkg_root}/vcpkg.exe")
    set(_vcpkg_bootstrap cmd /c ".\\bootstrap-vcpkg.bat" -disableMetrics)
else ()
    set(_vcpkg_program   "${_vcpkg_root}/vcpkg")
    set(_vcpkg_bootstrap ./bootstrap-vcpkg.sh -disableMetrics)
endif ()

# Other build trees share the cache
file(MAKE_DIRECTORY "${_vcpkg_cache}/archives")
file(LOCK "${_vcpkg_cache}/lock" GUARD FILE TIMEOUT 1800)

if (NOT EXISTS "${_vcpkg_program}")
    message(STATUS "vcpkg: fetching ${_vcpkg_name}")
    set(_vcpkg_archive "${_vcpkg_cache}/${_vcpkg_name}.tar.gz")
    file(DOWNLOAD "https://github.com/microsoft/vcpkg/archive/${_vcpkg_commit}.tar.gz" "${_vcpkg_archive}"
        EXPECTED_HASH SHA256=${_vcpkg_sha256} TLS_VERIFY ON)
    file(REMOVE_RECURSE "${_vcpkg_root}" "${_vcpkg_cache}/vcpkg-${_vcpkg_commit}")
    file(ARCHIVE_EXTRACT INPUT "${_vcpkg_archive}" DESTINATION "${_vcpkg_cache}")
    file(RENAME "${_vcpkg_cache}/vcpkg-${_vcpkg_commit}" "${_vcpkg_root}")
    file(REMOVE "${_vcpkg_archive}")
    execute_process(COMMAND ${_vcpkg_bootstrap} WORKING_DIRECTORY "${_vcpkg_root}" RESULT_VARIABLE _vcpkg_result)
    if (NOT _vcpkg_result EQUAL 0)
        message(FATAL_ERROR "vcpkg: bootstrap failed (${_vcpkg_result})")
    endif ()
endif ()

if (ANDROID)
    set(_vcpkg_architectures_arm64-v8a arm64)
    set(_vcpkg_triplet "${_vcpkg_architectures_${ANDROID_ABI}}-android")
else ()
    set(_vcpkg_processor "${CMAKE_SYSTEM_PROCESSOR}")
    if (APPLE AND CMAKE_OSX_ARCHITECTURES)
        set(_vcpkg_processor "${CMAKE_OSX_ARCHITECTURES}")
    elseif (MSVC)
        set(_vcpkg_processor "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
    endif ()
    if (_vcpkg_processor MATCHES "^(aarch64|arm64|ARM64)$")
        set(_vcpkg_triplet arm64)
    elseif (_vcpkg_processor MATCHES "^(x86_64|AMD64|amd64|x64)$")
        set(_vcpkg_triplet x64)
    endif ()
    if (WIN32)
        string(APPEND _vcpkg_triplet "-windows-static-md")
    elseif (APPLE)
        string(APPEND _vcpkg_triplet "-osx")
    else ()
        string(APPEND _vcpkg_triplet "-linux")
    endif ()
endif ()
if (NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/triplets/${_vcpkg_triplet}.cmake")
    message(FATAL_ERROR "vcpkg: no triplet '${_vcpkg_triplet}' in cmake/triplets for ${CMAKE_SYSTEM_NAME} ${_vcpkg_processor}${ANDROID_ABI}")
endif ()

set(_vcpkg_environment --unset=MAKEFLAGS)
if (ANDROID)
    # project() puts the NDK compiler into CC and CXX, with which vcpkg would build its tools for the host
    list(APPEND _vcpkg_environment --unset=CC --unset=CXX "ANDROID_NDK_HOME=${ANDROID_NDK}")
endif ()
list(APPEND _vcpkg_environment "VCPKG_DEFAULT_BINARY_CACHE=${_vcpkg_cache}/archives" VCPKG_DISABLE_METRICS=1)
set(_vcpkg_installed "${CMAKE_BINARY_DIR}/vcpkg_installed")
message(STATUS "vcpkg: installing packages for ${_vcpkg_triplet}")
execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${_vcpkg_environment}
        "${_vcpkg_program}" install
        "--vcpkg-root=${_vcpkg_root}"
        "--x-manifest-root=${CMAKE_CURRENT_SOURCE_DIR}"
        "--x-install-root=${_vcpkg_installed}"
        "--overlay-triplets=${CMAKE_CURRENT_LIST_DIR}/triplets"
        "--triplet=${_vcpkg_triplet}"
        --clean-after-build
    OUTPUT_VARIABLE _vcpkg_output
    ERROR_VARIABLE  _vcpkg_output
    RESULT_VARIABLE _vcpkg_result
)
file(LOCK "${_vcpkg_cache}/lock" RELEASE)
if (NOT _vcpkg_result EQUAL 0)
    message(FATAL_ERROR "vcpkg: install failed (${_vcpkg_result}):\n${_vcpkg_output}")
endif ()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg.json"
    "${CMAKE_CURRENT_LIST_DIR}/triplets/${_vcpkg_triplet}.cmake"
)

function (erhe_add_vcpkg_library target name)
    set(_directory "${_vcpkg_installed}/${_vcpkg_triplet}")
    add_library(${target} STATIC IMPORTED GLOBAL)
    set_target_properties(${target} PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${_directory}/include"
        IMPORTED_LOCATION "${_directory}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}${name}${CMAKE_STATIC_LIBRARY_SUFFIX}"
    )
    if (WIN32)
        set_target_properties(${target} PROPERTIES
            IMPORTED_LOCATION_DEBUG "${_directory}/debug/lib/${CMAKE_STATIC_LIBRARY_PREFIX}${name}${CMAKE_STATIC_LIBRARY_SUFFIX}"
        )
    endif ()
    if (ARGN)
        target_link_libraries(${target} INTERFACE ${ARGN})
    endif ()
endfunction ()

if (WIN32)
    erhe_add_vcpkg_library(OpenSSL::Crypto libcrypto ws2_32 crypt32 advapi32 user32 gdi32)
    erhe_add_vcpkg_library(OpenSSL::SSL    libssl    OpenSSL::Crypto)
    erhe_add_vcpkg_library(miniupnpc::miniupnpc libminiupnpc ws2_32 iphlpapi)
    erhe_add_vcpkg_library(libnatpmp::natpmp    natpmp    ws2_32 iphlpapi)
else ()
    find_package(Threads REQUIRED)
    erhe_add_vcpkg_library(OpenSSL::Crypto crypto Threads::Threads ${CMAKE_DL_LIBS})
    erhe_add_vcpkg_library(OpenSSL::SSL    ssl    OpenSSL::Crypto)
    if (NOT ANDROID)
        erhe_add_vcpkg_library(miniupnpc::miniupnpc miniupnpc)
        erhe_add_vcpkg_library(libnatpmp::natpmp    natpmp)
    endif ()
endif ()
