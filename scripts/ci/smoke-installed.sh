#!/usr/bin/env bash
# Smoke-tests an installed UDA package from outside the source tree, with no server connection.
#
# Usage: smoke-installed.sh CORE_PREFIX CPP_PREFIX BUILD_DIR [CMAKE_ARG...]
#   CORE_PREFIX  where the UDA core package is installed (CMake and pkg-config files)
#   CPP_PREFIX   where the standalone C++ wrapper is built and installed
#   BUILD_DIR    the build tree the package was installed from (used to stage development files)
#   CMAKE_ARG    extra arguments for every CMake configure, e.g. toolchain or Boost flags
#
# Environment:
#   CONFIG     build configuration (default Release)
#   GENERATOR  CMake generator (default Ninja)
#   PKGCONFIG  1 to also check the pkg-config files (default 1; Unix only)
set -euo pipefail

if [[ $# -lt 3 ]]; then
  sed -n '2,11p' "$0" >&2
  exit 2
fi

core_prefix=$1
cpp_prefix=$2
build_dir=$3
shift 3
cmake_args=("$@")
# bash 3.2 (macOS) treats an empty array as unbound under set -u, so it is expanded as ${cmake_args[@]+...} below

root=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'status=$?; rm -rf "$work"; exit $status' EXIT
config=${CONFIG:-Release}
generator=${GENERATOR:-Ninja}
pkgconfig=${PKGCONFIG:-1}

# The pkg-config directory is lib/pkgconfig, or lib64/pkgconfig on some SYSTEM layouts.
pkgconfig_dir() {
  find "$1" -name uda-client.pc | sed -n '1{p;q;}' | xargs dirname
}

run_windows_executables() {
  local native_dir
  native_dir=$(cygpath -w "$1") || return 1
  UDA_SMOKE_CONSUMER_DIR="$native_dir" MSYS2_ARG_CONV_EXCL='*' \
    powershell.exe -NoLogo -NoProfile -NonInteractive -Command '
      $ErrorActionPreference = "Stop"
      Add-Type -Namespace UdaSmoke -Name NativeMethods -MemberDefinition @"
        [System.Runtime.InteropServices.DllImport("kernel32.dll")]
        public static extern uint SetErrorMode(uint mode);
"@
      # Children inherit this mode and can exit without dismissing a Windows error dialog.
      # SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX
      [void][UdaSmoke.NativeMethods]::SetErrorMode(3)
      $failed = $false
      foreach ($exe in (Get-ChildItem -LiteralPath $env:UDA_SMOKE_CONSUMER_DIR -Filter "*.exe" -File)) {
        $process = New-Object System.Diagnostics.Process
        try {
          $process.StartInfo.FileName = $exe.FullName
          $process.StartInfo.WorkingDirectory = $exe.DirectoryName
          $process.StartInfo.UseShellExecute = $false
          [void]$process.Start()
          if ($process.WaitForExit(30000)) {
            $status = "0x{0:X8}" -f $process.ExitCode
            $detail = switch ($status) {
              "0xC0000135" { " (DLL not found)" }
              "0xC0000139" { " (DLL entry point not found)" }
            }
            Write-Host "$($exe.Name) exited with Windows status $status$detail"
            if ($process.ExitCode -ne 0) { $failed = $true }
          } else {
            Write-Host "error: $($exe.Name) did not exit within 30 s"
            $failed = $true
            $process.Kill()
          }
        } catch {
          Write-Host "error: $($exe.Name): $($_.Exception.Message)"
          $failed = $true
        } finally {
          $process.Dispose()
        }
      }
      exit ([int]$failed)
    '
}

# Each test just runs one executable. On Windows they are launched directly instead of through ctest, so a
# missing DLL fails with its Windows status rather than an error dialog that blocks the run.
run_build_and_test() {
  local name=$1
  cmake --build "$name" --config "$config"
  if [[ "$OSTYPE" == msys* || "$OSTYPE" == cygwin* ]]; then
    if ! compgen -G "$name/*.exe" >/dev/null; then
      echo "error: no consumer executables found in $name" >&2
      exit 1
    fi
    run_windows_executables "$name"
  else
    (cd "$name" && ctest -C "$config" --timeout 120 --output-on-failure)
  fi
}

# Consumers are built as they would be on a compiler whose default is C++14 (GCC 8 on Rocky 8), with no standard of
# their own: the C++ wrapper must bring C++17 with it through its CMake targets, and pkg-config consumers add the
# -std the module documents (cxx_std), since its Cflags name none.
cxx14_args=()
if [[ "$OSTYPE" != msys* && "$OSTYPE" != cygwin* ]]; then
  cxx14_args=(-DCMAKE_CXX_FLAGS=-std=gnu++14)
fi

# Fail early, and say what is installed, if the core package is not where it was expected.
if ! find "$core_prefix" -name UDAConfig.cmake 2>/dev/null | grep -q .; then
  echo "error: no UDAConfig.cmake under $core_prefix; installed tree:" >&2
  find "$core_prefix" -maxdepth 4 >&2 || true
  exit 1
fi

# The standalone wrapper is the C++ consumer's package, so it is built against the installed core.
cmake -G "$generator" -S "$root/source/wrappers/c++" -B "$work/cpp-wrapper" \
  -DCMAKE_BUILD_TYPE="$config" -DBUILD_SHARED_LIBS=ON \
  "-DCMAKE_PREFIX_PATH=$core_prefix" "-DCMAKE_INSTALL_PREFIX=$cpp_prefix" ${cmake_args[@]+"${cmake_args[@]}"}
cmake --build "$work/cpp-wrapper" --config "$config"
cmake --install "$work/cpp-wrapper" --config "$config"

# Each installed target is consumed by its own executable.
cmake -G "$generator" -S "$root/test/consumer" -B "$work/consumer" \
  -DCMAKE_BUILD_TYPE="$config" "-DCMAKE_PREFIX_PATH=$cpp_prefix;$core_prefix" ${cxx14_args[@]+"${cxx14_args[@]}"} ${cmake_args[@]+"${cmake_args[@]}"}
run_build_and_test "$work/consumer"

shared_only_args=(
  -DCMAKE_DISABLE_FIND_PACKAGE_fmt=ON
  -DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON
  -DCMAKE_DISABLE_FIND_PACKAGE_LibXml2=ON
  -DCMAKE_DISABLE_FIND_PACKAGE_Threads=ON
  -DCMAKE_DISABLE_FIND_PACKAGE_LibMemcached=ON
)
cmake -G "$generator" -S "$root/test/consumer" -B "$work/consumer-shared" \
  -DCMAKE_BUILD_TYPE="$config" "-DCMAKE_PREFIX_PATH=$cpp_prefix;$core_prefix" \
  -DUDA_TEST_SHARED_ONLY=ON ${cxx14_args[@]+"${cxx14_args[@]}"} ${cmake_args[@]+"${cmake_args[@]}"} "${shared_only_args[@]}"
run_build_and_test "$work/consumer-shared"

# Since 2.10 the ABI version is part of the shared libraries' names (libuda_X.so.2.10): an old-style .so.2 name must not
# be installed, or an application built against 2.9 would load it and run against the new structure layout.
if find "$core_prefix" \( -name 'lib*uda_*.so.2' -o -name 'lib*uda_*.2.dylib' \) | grep -q .; then
  echo "error: libraries with the pre-2.10 ABI name are installed under $core_prefix:" >&2
  find "$core_prefix" \( -name 'lib*uda_*.so.2' -o -name 'lib*uda_*.2.dylib' \) >&2
  exit 1
fi

# The package carries no copy of a third-party dependency: jwt-cpp is fetched at build time and only linked, and its own
# headers and CMake files (installed by its unconditional install rules on CMake before 3.28) must not reach the prefix.
if [[ "$OSTYPE" != msys* && "$OSTYPE" != cygwin* ]]; then
  manifest="$build_dir/install_manifest.txt"
  if [[ -f "$manifest" ]]; then
    if grep -Eq '/(jwt-cpp|nlohmann|toml\+\+)(/|-)|/jwt-cpp-[a-z-]+\.cmake$' "$manifest"; then
      echo "error: the installation contains files of a third-party header-only dependency:" >&2
      grep -E '/(jwt-cpp|nlohmann|toml\+\+)(/|-)|/jwt-cpp-[a-z-]+\.cmake$' "$manifest" | head >&2
      exit 1
    fi
  fi
fi

# No installed header may include nlohmann/json: a consumer of the installed headers has no reason to have it. (The claims
# reach a plugin through the opaque AUTH_PAYLOAD; authentication/claims.h is not installed.) And the host header
# server/pluginInterface.h is C: it must compile as C.
if [[ "$OSTYPE" != msys* && "$OSTYPE" != cygwin* && -f "$build_dir/install_manifest.txt" ]]; then
  nlohmann_headers=$(grep -E '\.(h|hpp)$' "$build_dir/install_manifest.txt" | xargs grep -l 'nlohmann' 2>/dev/null || true)
  if [[ -n "$nlohmann_headers" ]]; then
    echo "error: installed headers include or name nlohmann/json:" >&2
    echo "$nlohmann_headers" >&2
    exit 1
  fi
  plugin_interface_h=$(grep '/server/pluginInterface\.h$' "$build_dir/install_manifest.txt" | sed -n '1p')
  if [[ -n "$plugin_interface_h" ]]; then
    include_dir=$(dirname "$(dirname "$plugin_interface_h")")
    tirpc_flags=$(pkg-config --cflags libtirpc 2>/dev/null || true)
    printf '#include <server/pluginInterface.h>\nint main(void) { (void)udaInvokePlugin; return 0; }\n' > "$work/pi.c"
    # shellcheck disable=SC2086
    ${CC:-cc} -std=c99 -Wall -Werror -fsyntax-only "-I$include_dir" $tirpc_flags "$work/pi.c" \
      || { echo "error: the installed server/pluginInterface.h does not compile as C" >&2; exit 1; }
  fi
fi

# The test plugins (TESTPLUGIN, TEMPLATEPLUGIN, LEGACYTEST) are installed but not registered by default: udaPlugins.conf
# must not name them, udaPlugins.test.conf (the opt-in) must, and "install_plugin install" must be able to add one.
if [[ "$OSTYPE" != msys* && "$OSTYPE" != cygwin* && -f "$build_dir/install_manifest.txt" ]]; then
  default_conf=$(grep '/udaPlugins\.conf$' "$build_dir/install_manifest.txt" | sed -n '1p')
  if [[ -n "$default_conf" ]]; then
    conf_dir=$(dirname "$default_conf")
    test_conf="$conf_dir/udaPlugins.test.conf"
    [[ -f "$test_conf" ]] || { echo "error: $test_conf is not installed" >&2; exit 1; }
    # Everything registered by default is registered in the opt-in file too
    while IFS= read -r line; do
      grep -qxF -- "$line" "$test_conf" || { echo "error: '$line' is in udaPlugins.conf but not in udaPlugins.test.conf" >&2; exit 1; }
    done < "$default_conf"
    found_test_plugin=0
    for name in TESTPLUGIN TEMPLATEPLUGIN LEGACYTEST; do
      grep -q "^$name," "$test_conf" || continue   # not built in this configuration
      found_test_plugin=1
      if grep -q "^$name," "$default_conf"; then
        echo "error: test plugin $name is registered in the default $default_conf" >&2
        exit 1
      fi
      [[ -f "$conf_dir/udaPlugins_$name.conf" ]] || { echo "error: $conf_dir/udaPlugins_$name.conf is not installed" >&2; exit 1; }
    done
    # Opt-in with install_plugin, on a copy of the installed configuration
    install_plugin_script=$(grep '/bin/install_plugin$' "$build_dir/install_manifest.txt" | sed -n '1p')
    if [[ $found_test_plugin == 1 && -n "$install_plugin_script" ]] && command -v python3 >/dev/null; then
      cp "$conf_dir"/udaPlugins*.conf "$work/"
      python3 "$install_plugin_script" --config-dir "$work" install TESTPLUGIN
      grep -q '^TESTPLUGIN,' "$work/udaPlugins.conf" || { echo "error: install_plugin did not register TESTPLUGIN" >&2; exit 1; }
    fi
  fi
fi

# Each runtime component must hold its own shared libraries, so that installing a component alone is enough to run
# against it. A library whose install rule has no component lands in the default one and is lost here.
component_has() {
  local component=$1 library=$2 prefix="$work/component-$1"
  [[ -d "$prefix" ]] || cmake --install "$build_dir" --config "$config" --component "$component" --prefix "$prefix" >/dev/null
  # The versioned file is required, so a component holding only the unversioned symlink fails:
  # libuda_X.so.<abi>.<n>, libuda_X.<abi>.dylib or (lib)uda_X-<abi>.dll (<abi> is the SOVERSION, 2.10 for 2.10)
  if ! find "$prefix" -type f -o -type l | grep -Eq "/(lib)?uda_${library}(\.so\.[0-9]+[0-9.]*|\.[0-9]+(\.[0-9]+)*\.dylib|(-[0-9]+(\.[0-9]+)*)?\.dll)$"; then
    echo "error: component $component installs no shared uda_$library; it installs:" >&2
    find "$prefix" -type f -o -type l >&2 || true
    exit 1
  fi
}
component_has client-runtime client
if grep -q '^ENABLE_CAPNP:BOOL=ON' "$build_dir/CMakeCache.txt" 2>/dev/null; then
  component_has client-runtime serialisation
fi
if grep -q '^BUILD_SHARED_LIBS:BOOL=ON' "$build_dir/CMakeCache.txt" 2>/dev/null \
   && grep -q '^CLIENT_ONLY:BOOL=OFF' "$build_dir/CMakeCache.txt" 2>/dev/null; then
  component_has plugins plugins
  component_has server server
fi

# A shared libuda_plugins in the package means the plugin SDK must be installed with it. Client-only and static
# builds install neither, so there is nothing to check for them.
sdk_file=$(find "$core_prefix" -name UDAPluginTargets.cmake -print -quit)
if find "$core_prefix" \( -name 'libuda_plugins.so*' -o -name 'libuda_plugins*.dylib' -o -name '*uda_plugins*.dll' \) | grep -q .; then
  if [[ -z "$sdk_file" ]]; then
    echo "error: shared libuda_plugins is installed under $core_prefix but UDAPluginTargets.cmake is not" >&2
    exit 1
  fi
fi
if [[ -n "$sdk_file" ]]; then
  plugin_prefix="$work/plugin-stage"
  cmake -G "$generator" -S "$root/test/plugin_consumer" -B "$work/plugin-consumer" \
    -DCMAKE_BUILD_TYPE="$config" "-DCMAKE_PREFIX_PATH=$core_prefix" \
    "-DCMAKE_INSTALL_PREFIX=$plugin_prefix" -DUDA_PLUGIN_INSTALL_LIBDIR=lib/plugins \
    -DUDA_PLUGIN_INSTALL_CONFIGDIR=etc/plugins ${cmake_args[@]+"${cmake_args[@]}"} "${shared_only_args[@]}"
  cmake --build "$work/plugin-consumer" --config "$config"
  if [[ "$OSTYPE" != msys* && "$OSTYPE" != cygwin* ]]; then
    (cd "$work/plugin-consumer" && ctest -C "$config" --timeout 120 --output-on-failure)
  fi
  cmake --install "$work/plugin-consumer" --config "$config" --component plugins
  grep -q '^CONSUMER, function, consumerPlugin,' "$plugin_prefix/etc/plugins/udaPlugins_CONSUMER.conf"
  grep -q '^CONSUMER_ALIAS, function, consumerPlugin,' "$plugin_prefix/etc/plugins/udaPlugins_CONSUMER.conf"
  grep -q '^CONSUMERCLIENT, function, consumerClientPlugin,' "$plugin_prefix/etc/plugins/udaPlugins_CONSUMERCLIENT.conf"
  # The deprecated-API plugin is built only when the package provides libuda_plugins_legacy
  if find "$core_prefix" \( -name 'libuda_plugins_legacy*' \) | grep -q .; then
    grep -q '^CONSUMERLEGACY, function, consumerLegacyPlugin,' "$plugin_prefix/etc/plugins/udaPlugins_CONSUMERLEGACY.conf"
  fi
fi

if [[ "$pkgconfig" != 1 ]]; then
  exit 0
fi

# Stage only development files, so the linker has to choose the static archives.
static_prefix="$work/static"
cmake --install "$build_dir" --config "$config" --component development --prefix "$static_prefix"
if find "$static_prefix" \( -name 'libuda_*.so*' -o -name 'libuda_*.dylib' \) | grep -q .; then
  echo "error: shared libraries were staged with the development files" >&2
  exit 1
fi

# Search the package under test first, then the system's .pc files for its dependencies, with any other installed UDA
# left out (the caller's PKG_CONFIG_PATH included) so that it cannot satisfy a uda-* module the package under test lacks.
system_pc_dir="$work/system-pc"
mkdir -p "$system_pc_dir"
# The caller's PKG_CONFIG_PATH comes first, so dependencies in conda, /opt or Homebrew kegs keep resolving
IFS=: read -r -a system_pc_dirs <<<"${PKG_CONFIG_PATH:-}:$(pkg-config --variable=pc_path pkg-config)"
for d in ${system_pc_dirs[@]+"${system_pc_dirs[@]}"}; do
  for f in "$d"/*.pc; do
    [[ -e "$f" && "$(basename "$f")" != uda-*.pc && ! -e "$system_pc_dir/$(basename "$f")" ]] && ln -s "$f" "$system_pc_dir/"
  done
done

# The plain modules name no private requirement (Libs.private carries the link flags instead), so a consumer needs neither
# the .pc files nor the headers of fmt, libxml2 or OpenSSL: leave their metadata out and query and build as a consumer.
nodev_pc_dir="$work/system-pc-nodev"
mkdir -p "$nodev_pc_dir"
for f in "$system_pc_dir"/*.pc; do
  case "$(basename "$f")" in fmt.pc|libxml-2.0.pc|openssl.pc|libssl.pc|libcrypto.pc|libmemcached.pc) ;; *) ln -s "$(readlink "$f")" "$nodev_pc_dir/" ;; esac
done
core_pc=$(pkgconfig_dir "$core_prefix")
for module in uda-client uda-client-shared; do
  PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$core_pc:$nodev_pc_dir" pkg-config --cflags --libs "$module" >/dev/null \
    || { echo "error: pkg-config $module needs more than the UDA metadata and libtirpc" >&2; exit 1; }
done
if grep -rq '^Requires.private:' "$core_pc"/uda-*.pc; then
  echo "error: a uda-*.pc module names Requires.private" >&2
  grep -r '^Requires.private:' "$core_pc"/uda-*.pc >&2
  exit 1
fi
static_libs=$(PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$core_pc:$nodev_pc_dir" pkg-config --static --libs uda-client)
for lib in -lssl -lcrypto -lfmt; do
  [[ " $static_libs " == *" $lib "* ]] || { echo "error: pkg-config --static --libs uda-client lacks $lib: $static_libs" >&2; exit 1; }
done
# libuda_plugins.a needs fmt: it must come first on a static fat-client link line
if PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$core_pc:$nodev_pc_dir" pkg-config --exists uda-fat-client 2>/dev/null; then
  fat_libs=" $(PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$core_pc:$nodev_pc_dir" pkg-config --static --libs uda-fat-client) "
  prefix=${fat_libs%% -luda_plugins *}
  [[ "$fat_libs" == *" -luda_plugins "* && "$prefix " != *" -lfmt "* ]] \
    || { echo "error: -luda_plugins must precede -lfmt in pkg-config --static --libs uda-fat-client:$fat_libs" >&2; exit 1; }
fi

# With Cap'n Proto: uda-serialisation (2.9.3 had -luda_serialisation in uda-client.pc) is a module of its own. The
# development component alone is the static one, which must carry what the archive needs.
if grep -q '^ENABLE_CAPNP:BOOL=ON' "$build_dir/CMakeCache.txt" 2>/dev/null && [[ "$OSTYPE" != msys* && "$OSTYPE" != cygwin* ]]; then
  static_pc=$(pkgconfig_dir "$static_prefix")
  for module in uda-serialisation uda-serialisation-shared; do
    [[ -f "$core_pc/$module.pc" ]] || { echo "error: $module.pc is not installed" >&2; exit 1; }
  done
  ser_pc_path="$static_pc:$system_pc_dir"
  ser_libs=$(PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$ser_pc_path" pkg-config --static --libs uda-serialisation)
  for lib in -luda_serialisation -lcapnp -lkj; do
    [[ " $ser_libs " == *" $lib "* ]] || { echo "error: pkg-config --static --libs uda-serialisation lacks $lib: $ser_libs" >&2; exit 1; }
  done
  # The archive must link: take the address of an API function
  printf '#include <serialisation/capnp_serialisation.h>\nint main() { return uda_capnp_num_children == nullptr; }\n' > "$work/ser.cpp"
  # shellcheck disable=SC2046
  "${CXX:-c++}" -std=c++17 "$work/ser.cpp" -o "$work/ser-static" \
    $(PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$ser_pc_path" pkg-config --static --cflags --libs uda-serialisation) \
    || { echo "error: a static link of uda-serialisation failed" >&2; exit 1; }
  "$work/ser-static"
  # shellcheck disable=SC2046
  "${CXX:-c++}" -std=c++17 "$work/ser.cpp" -o "$work/ser-shared" \
    $(PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$core_pc:$system_pc_dir" pkg-config --cflags --libs uda-serialisation-shared) \
    || { echo "error: a shared link of uda-serialisation-shared failed" >&2; exit 1; }
fi

for linkage in shared shared-nodev shared-only static; do
  pc_path=$(pkgconfig_dir "$core_prefix")
  linkage_system_pc_dir=$system_pc_dir
  if [[ "$linkage" == shared-nodev ]]; then linkage_system_pc_dir=$nodev_pc_dir; fi
  pc_static=OFF
  pc_shared_only=OFF
  if [[ "$linkage" == static ]]; then
    pc_path="$(pkgconfig_dir "$static_prefix"):$pc_path"
    pc_static=ON
  elif [[ "$linkage" == shared-only ]]; then
    pc_shared_only=ON
  fi
  PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$pc_path:$linkage_system_pc_dir" \
    cmake -G "$generator" -S "$root/test/pkgconfig" -B "$work/pkgconfig-$linkage" \
      -DCMAKE_BUILD_TYPE="$config" "-DUDA_PC_STATIC=$pc_static" "-DUDA_PC_SHARED_ONLY=$pc_shared_only" ${cxx14_args[@]+"${cxx14_args[@]}"} ${cmake_args[@]+"${cmake_args[@]}"}
  run_build_and_test "$work/pkgconfig-$linkage"
done

# A consumer that asks for C++14 explicitly must be told why it fails, not left with an error from deep in a header.
# (The module names no -std; a stray one is dropped so that the explicit one decides.)
if [[ "$OSTYPE" != msys* && "$OSTYPE" != cygwin* ]]; then
  pc_path=$(pkgconfig_dir "$core_prefix")
  cxx14_flags=$(PKG_CONFIG_PATH="" PKG_CONFIG_LIBDIR="$pc_path:$system_pc_dir" pkg-config --cflags uda-cpp | sed -E 's/(^| )-std=[^ ]*//g')
  printf '#include <UDA.hpp>\nint main() { return 0; }\n' >"$work/cxx14.cpp"
  # shellcheck disable=SC2086
  if "${CXX:-c++}" -std=c++14 $cxx14_flags -fsyntax-only "$work/cxx14.cpp" 2>"$work/cxx14.err"; then
    echo "error: the C++ wrapper headers compiled with -std=c++14" >&2
    exit 1
  fi
  if ! grep -q 'requires C++17' "$work/cxx14.err"; then
    echo "error: a -std=c++14 consumer did not get the C++17 requirement message:" >&2
    cat "$work/cxx14.err" >&2
    exit 1
  fi
fi
