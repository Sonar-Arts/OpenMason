#!/usr/bin/env bash
# Builds and runs a C++ and a C# program that have nothing but the SDK (samples/sdk-cpp, samples/sdk-csharp), and checks the C#
# bindings (OpenMason #224). Without Java, but for comparing the two binding generators.
#
#   sdk/check.sh [<unpacked SDK or its zip>] [--no-window]
#
# Without an SDK it takes this checkout, as built by the release preset. --no-window leaves out what needs a display. Runs on Linux and in
# Git Bash on Windows (from a Visual Studio prompt, or with CMAKE_GENERATOR and CXX set).
# For Windows programs under Wine: SDK_RUN=wine, SDK_DOTNET="wine <dotnet.exe>", SDK_CMAKE="<options of the cross build>".
set -euo pipefail
here=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
samples=$here/../samples
# A build server of .NET may still hold files on Windows: what cannot be removed is no failed check.
work=$(mktemp -d); trap 'rm -rf "$work" || true' EXIT

sdk=$here; window=()
for word in "$@"; do
  case $word in
    --no-window) window=(--no-window) ;;
    *.zip) zip=$(cd "$(dirname "$word")" && pwd)/$(basename "$word"); sdk=$work/sdk; mkdir "$sdk"
      (cd "$sdk" && cmake -E tar xf "$zip") ;;  # not unzip: Git Bash on the Windows runners has none
    *) sdk=$(cd "$word" && pwd) ;;
  esac
done
mixed() { echo "$1"; }
case "$(uname -s)" in
  MINGW* | MSYS* | CYGWIN*) platform=windows; mixed() { cygpath -m "$1"; } ;;
  Darwin) platform=macos ;;
  *) platform=linux ;;
esac
[[ -z ${SDK_RUN:-} ]] || platform=windows
case "$(uname -m)" in arm64 | aarch64) platform+=-aarch64 ;; *) platform+=-x86_64 ;; esac
read -ra run <<< "${SDK_RUN:-}"
read -ra dotnet <<< "${SDK_DOTNET:-dotnet}"
read -ra options <<< "${SDK_CMAKE:-}"
export DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1

cpp() {
  local to=$work/cpp log=$work/cpp.log
  { cmake -S "$(mixed "$samples/sdk-cpp")" -B "$(mixed "$to")" -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$(mixed "$sdk")" "${options[@]}" \
      && cmake --build "$(mixed "$to")" --config Release; } > "$log" 2>&1 || { cat "$log"; return 1; }
  local resources=("$sdk/resources") exe
  [[ -d ${resources[0]} ]] || resources=("$sdk/../engine-core/src/main/resources" "$sdk/../engine-voxel/src/main/resources")
  exe=$(find "$to" -name sdk_consumer -type f -o -name sdk_consumer.exe -type f | head -1)
  local code=0
  "${run[@]}" "$exe" "${resources[@]}" "${window[@]}" ${SDK_PICTURE:+--picture "$SDK_PICTURE"} || code=$?
  if [[ $code == 77 ]]; then echo "NOT CHECKED: drawing, there is no display"; code=0; fi
  return $code
}

build_csharp() { # <sdk> <folder>
  dotnet build "$(mixed "$samples/sdk-csharp/Consumer.csproj")" -c Release -v q "-p:OpenMasonSdk=$(mixed "$1")" --artifacts-path "$(mixed "$2")"
}

csharp() {
  build_csharp "$sdk" "$work/cs" > "$work/cs.log" 2>&1 || { sort -u "$work/cs.log"; return 1; }
  local libraries=$sdk/lib/$platform
  if [[ ! -d $libraries ]]; then  # a checkout has them in three folders
    libraries=$work/libraries; mkdir "$libraries"
    find "$sdk"/build/release/native/{kernels,paint,platform} -maxdepth 1 \( -name '*.so' -o -name '*.dylib' -o -name '*.dll' \) -exec cp {} "$libraries" \;
  fi
  "${dotnet[@]}" "$(mixed "$work/cs/bin/Consumer/release/Consumer.dll")" "$(mixed "$libraries")"
}

# A changed signature stops the C# build where it is called, and a header the generator cannot read stops it too.
breaks() {
  local copy=$work/copy header; mkdir "$copy"
  (cd "$sdk" && tar cf - native/*/include) | tar xf - -C "$copy"
  cp -r "$sdk/csharp" "$copy/"
  header=$copy/native/kernels/include/mason/settings.h
  sed -i.bak 's/mst_set_number(mst_store\* store, int32_t setting, double value)/mst_set_number(mst_store* store, const char* setting, double value)/' "$header"
  ! cmp -s "$header" "$header.bak" || { echo "the header has no such function any more"; return 1; }
  if build_csharp "$copy" "$work/broken" > "$work/broken.log" 2>&1; then echo "C# builds although a signature changed"; return 1; fi
  grep -q 'Program.cs.*error CS1503' "$work/broken.log" || { sort -u "$work/broken.log"; return 1; }
  mv "$header.bak" "$header"
  echo 'typedef struct odd { union { int a; float b; } u; } odd;' >> "$header"
  if build_csharp "$copy" "$work/broken" > "$work/broken.log" 2>&1; then echo "C# builds although a header cannot be read"; return 1; fi
  grep -q 'error MASON001: mason/settings.h' "$work/broken.log" || { sort -u "$work/broken.log"; return 1; }
  echo "C#: a changed signature stops the build"
}

# The generator's reading of the headers, held to a C compiler and to the Java generator.
readings() {
  local config=$sdk/csharp/OpenMason.Native/bindings.txt includes=() out=$work/readings; mkdir "$out"
  # A copy of its own: the SDK's is being built by the C# program at this moment.
  cp -r "$sdk/csharp" "$out/"
  dotnet build "$(mixed "$out/csharp/Bindgen/Bindgen.csproj")" -c Release -v q > "$out/log" 2>&1 || { sort -u "$out/log"; return 1; }
  local gen; gen=$(mixed "$out/build/csharp/bin/Bindgen/Release/net11.0/Bindgen.dll")
  if command -v cc > /dev/null; then
    dotnet "$gen" "$(mixed "$config")" --check "$(mixed "$out/check.c")"
    for part in kernels paint ui ui_author platform; do includes+=("-I$sdk/native/$part/include"); done
    cc -std=c11 -Wall -Werror -Wno-unused-const-variable -fsyntax-only "${includes[@]}" "$out/check.c"
    echo "bindings: $(grep -c _Static_assert "$out/check.c") sizes, offsets, types and constants as the C compiler has them"
  else
    echo "NOT CHECKED: layouts, there is no cc"
  fi
  if command -v java > /dev/null; then
    dotnet "$gen" "$(mixed "$config")" --list | tr -d '\r' > "$out/list-csharp"
    for module in core voxel ui platform; do
      java "$(mixed "$here/../bindgen/Bindgen.java")" "$(mixed "$here/../engine-$module/bindings.txt")" --list > "$out/list-java-$module" &
    done; wait
    cat "$out"/list-java-* | tr -d '\r' | sed 's/ VOID/ void/g;s/ JAVA_BYTE/ i8/g;s/ JAVA_SHORT/ i16/g;s/ JAVA_CHAR/ u16/g;s/ JAVA_INT/ i32/g;s/ JAVA_LONG/ i64/g;s/ JAVA_FLOAT/ f32/g;s/ JAVA_DOUBLE/ f64/g;s/ ADDRESS/ ptr/g' \
      | LC_ALL=C sort > "$out/list-java"
    local other; other=$(LC_ALL=C comm -23 "$out/list-java" "$out/list-csharp")
    [[ -s $out/list-java && -z $other ]] || { echo "the Java generator reads these another way:"; echo "$other"; return 1; }
    echo "bindings: all $(wc -l < "$out/list-java") functions Java has read alike"
  fi
}

failed=0
declare -A jobs
for part in cpp csharp breaks readings; do
  ("$part") > "$work/$part.out" 2>&1 & jobs[$part]=$!
done
for part in cpp csharp breaks readings; do
  if wait "${jobs[$part]}"; then sed 's/^/  /' "$work/$part.out"; else failed=1; echo "FAILED: $part"; cat "$work/$part.out"; fi
done
[[ $failed == 0 ]] && echo "The SDK is good: $sdk"
exit $failed
