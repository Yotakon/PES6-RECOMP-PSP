# Cross-compile for Android aarch64 with Termux's clang and the ndk-sysroot /
# ndk-multilib packages, when a full Android NDK is not available (the phone).
#
#   cmake -S runtime/android -B build \
#         -DCMAKE_TOOLCHAIN_FILE=$PWD/tools/android-termux.cmake
#
# The compiler wrapper already targets aarch64-linux-android; the sysroot is
# $PREFIX (Termux's ndk-sysroot), and the platform .so stubs come from
# $PREFIX/opt/ndk-multilib/aarch64-linux-android/lib. At run time the system's
# own libEGL/libGLESv3/libaaudio/libvulkan are used.
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(TERMUX_PREFIX "$ENV{PREFIX}")
if(NOT TERMUX_PREFIX)
    set(TERMUX_PREFIX "/data/data/com.termux/files/usr")
endif()

set(CMAKE_C_COMPILER   "${TERMUX_PREFIX}/bin/aarch64-linux-android-clang")
set(CMAKE_CXX_COMPILER "${TERMUX_PREFIX}/bin/aarch64-linux-android-clang++")
set(CMAKE_C_COMPILER_TARGET   aarch64-linux-android26)
set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-android26)

# ndk-multilib has no AAudio stub (AAudio arrived in API 26): link against an empty
# libaaudio.so; at run time the phone's /system/lib64/libaaudio.so is the one that loads.
set(PES6_STUB_DIR "${CMAKE_BINARY_DIR}/termux-stubs")
if(NOT EXISTS "${PES6_STUB_DIR}/libaaudio.so")
  file(MAKE_DIRECTORY "${PES6_STUB_DIR}")
  file(WRITE "${PES6_STUB_DIR}/aaudio_stub.c" "int __pes6_aaudio_stub;\n")
  execute_process(COMMAND "${CMAKE_C_COMPILER}" -shared -fPIC "${PES6_STUB_DIR}/aaudio_stub.c"
                  -Wl,-soname,libaaudio.so -o "${PES6_STUB_DIR}/libaaudio.so" RESULT_VARIABLE _rstub)
  if(NOT _rstub EQUAL 0)
    message(FATAL_ERROR "Termux: could not create the libaaudio.so link stub")
  endif()
endif()

set(CMAKE_C_FLAGS_INIT   "-fPIC -D__ANDROID_API__=26 -U__TERMUX__")
set(CMAKE_CXX_FLAGS_INIT "-fPIC -D__ANDROID_API__=26 -U__TERMUX__")

set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-L${TERMUX_PREFIX}/lib -L${TERMUX_PREFIX}/opt/ndk-multilib/aarch64-linux-android/lib -L${PES6_STUB_DIR}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT
    "-L${TERMUX_PREFIX}/lib -L${TERMUX_PREFIX}/opt/ndk-multilib/aarch64-linux-android/lib -L${PES6_STUB_DIR}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT
    "-L${TERMUX_PREFIX}/lib -L${TERMUX_PREFIX}/opt/ndk-multilib/aarch64-linux-android/lib -L${PES6_STUB_DIR}")

# Android's libc has pthreads built in; CMake's check wants a separate -lpthread.
set(THREADS_PREFER_PTHREAD_FLAG OFF)
set(CMAKE_HAVE_LIBC_PTHREAD 1)
