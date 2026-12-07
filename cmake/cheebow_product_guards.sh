#!/bin/zsh
# SPDX-License-Identifier: AGPL-3.0-or-later
# The configuration guards of a CHEEBOW product, tested (cmake/CheebowProductBuild.cmake and the product's own
# checks before it). Shared by the products: each product's scripts/test_cmake_guards.sh calls this file.
# Only configures; nothing is built, so nothing can be copied. Wrong ways of passing options must stop with a
# non-zero exit and generate no copy step; the right ways must pass with the auto-copy OFF.
#
#   cheebow_product_guards.sh --root <product> --prefix <PREFIX> --copy <auto-copy option> --work <folder>
#                             [--dev <development identity option>] [--tests <tests option>] [--sdk-version <x.y.z>]
#                             [--kit-dir <local CheebowAudioKit>] [--sdk-repository <URL>]
#                             [--dependency <NAME>]... [--source <NAME>=<folder>]...
#                             [--extra-pass "<label>|<arg>|<arg>..."]...
#
#   --work          cmake-guard-* folders are created (and removed) inside it. The first configuration stays until
#                   the end: the sources it fetched (the dependencies named with --dependency) are reused by the
#                   others (-DFETCHCONTENT_SOURCE_DIR_<NAME>), so that they are downloaded once.
#   --source        a dependency's source that is already there (-DFETCHCONTENT_SOURCE_DIR_<NAME>=<folder>, in every
#                   configuration): the product's checks still decide whether it is the pinned version
#   --kit-dir       development configurations use this local development checkout
#                   (-DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT); distribution configurations never do
#   --sdk-repository  fetch the pinned commit from this URL (e.g. file://<local export> before it is published)
#   --extra-pass    one more configuration that must pass, with the auto-copy OFF added
# Distribution configurations never get a local source of a dependency (they must refuse one): they share the
# folder of the first configuration's fetched sources (-DFETCHCONTENT_BASE_DIR), where a dependency is downloaded
# once and its content is compared with the pinned content hash every time.
# Every cmake option is passed as its own argument. The environment variable CI is removed for the configurations,
# except in the one that tests it.
set -u
ROOT="" PREFIX="" COPY="" DEV="" TESTS="" WORK="" KIT_DIR="" SDK_REPOSITORY="" SDK_VERSION=""
DEPENDENCIES=() EXTRA_PASS=() SOURCES=()
while [ $# -gt 0 ]; do
    case "$1" in
        --root) ROOT="$2" ;; --prefix) PREFIX="$2" ;; --copy) COPY="$2" ;; --dev) DEV="$2" ;; --tests) TESTS="$2" ;;
        --work) WORK="$2" ;; --kit-dir) KIT_DIR="$2" ;; --sdk-repository) SDK_REPOSITORY="$2" ;; --sdk-version) SDK_VERSION="$2" ;;
        --dependency) DEPENDENCIES+=("$2") ;; --source) SOURCES+=("$2") ;; --extra-pass) EXTRA_PASS+=("$2") ;;
        *) echo "unknown option: $1" >&2; exit 2 ;;
    esac
    shift 2
done
if [ -z "$ROOT" ] || [ -z "$PREFIX" ] || [ -z "$COPY" ] || [ -z "$WORK" ]; then
    echo "--root, --prefix, --copy and --work are required" >&2; exit 2
fi
[ -d "$WORK" ] || { echo "the work folder does not exist: $WORK" >&2; exit 2; }

DIST_ARGS=()
[ -n "$SDK_REPOSITORY" ] && DIST_ARGS=("-D${PREFIX}_KIT_SDK_REPOSITORY=$SDK_REPOSITORY")
KIT_ARGS=("${DIST_ARGS[@]}")
[ -n "$KIT_DIR" ] && KIT_ARGS+=("-DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT=$KIT_DIR")
OVERRIDE="${KIT_DIR:-/nonexistent/CheebowAudioKit}"
OFF="-D$COPY=OFF"
ON="-D$COPY=ON"
RELEASE=() DEVELOPMENT=() NO_TESTS=()
[ -n "$DEV" ] && RELEASE=("-D$DEV=OFF") && DEVELOPMENT=("-D$DEV=ON")
[ -n "$TESTS" ] && NO_TESTS=("-D$TESTS=OFF")
common=(-G "Unix Makefiles")
for source in "${SOURCES[@]}"; do
    common+=("-DFETCHCONTENT_SOURCE_DIR_$(echo "${source%%=*}" | tr 'a-z' 'A-Z')=${source#*=}")
done
failures=0
count=0

# CMake wraps its messages: the text is looked for with every run of white space as one space.
says() {
    tr -s '[:space:]' ' ' < "$1" | grep -qF -- "$2"
}

has_copy_step() {
    grep -rlq -e 'copyDir.cmake' -e 'Audio/Plug-Ins' "$1" --include='*.make' --include='Makefile' 2>/dev/null
}

# expect <stop|pass|copies> <description> <text the output must contain, or ""> <cmake arguments...>
# EXTRA (the Kit arguments; KIT_ARGS unless EXTRA_SET is set) and CI_VALUE (the environment variable CI) apply to one call.
expect() {
    local want="$1" label="$2" says="$3"; shift 3
    count=$((count + 1))
    local build="$WORK/cmake-guard-$count"
    rm -rf "$build" "$build.log"
    local -a extra
    if [ -n "${EXTRA_SET:-}" ]; then extra=("${EXTRA[@]}"); else extra=("${KIT_ARGS[@]}"); fi
    local -a base
    if [ -n "${DIST_SET:-}" ]; then base=(-G "Unix Makefiles" "-DFETCHCONTENT_BASE_DIR=$FIRST/_deps"); else base=("${common[@]}" "-DFETCHCONTENT_BASE_DIR=$build/_deps"); fi
    if [ -n "${CI_VALUE:-}" ]; then
        CI="$CI_VALUE" cmake -S "$ROOT" -B "$build" "${base[@]}" "$@" "${extra[@]}" > "$build.log" 2>&1
    else
        env -u CI cmake -S "$ROOT" -B "$build" "${base[@]}" "$@" "${extra[@]}" > "$build.log" 2>&1
    fi
    local code=$? copies=0
    has_copy_step "$build" && copies=1
    local ok=0
    case "$want" in
        stop)   [ $code -ne 0 ] && [ $copies -eq 0 ] && ok=1 ;;
        pass)   [ $code -eq 0 ] && [ $copies -eq 0 ] && grep -qx "$COPY:BOOL=OFF" "$build/CMakeCache.txt" && ok=1 ;;
        copies) [ $code -eq 0 ] && [ $copies -eq 1 ] && grep -qx "$COPY:BOOL=ON" "$build/CMakeCache.txt" && ok=1 ;;
    esac
    if [ -n "$says" ] && ! says "$build.log" "$says"; then
        echo "FAIL  the output does not say \"$says\": $label"
        ok=0
    fi
    if [ $ok -eq 1 ]; then
        echo "ok    $want: $label"
    else
        echo "FAIL  expected $want (exit $code, copy step generated: $copies): $label"
        tail -6 "$build.log"
        failures=$((failures + 1))
    fi
    [ "${KEEP:-}" = 1 ] || rm -rf "$build"
    rm -f "$build.log"
}

# The first configuration: the defaults. The auto-copy must be OFF without saying so.
KEEP=1 expect pass "the defaults (no auto-copy option given): nothing is copied" "" -DCMAKE_BUILD_TYPE=Release
FIRST="$WORK/cmake-guard-1"
for name in "${DEPENDENCIES[@]}"; do
    lower="$(echo "$name" | tr 'A-Z' 'a-z')"
    upper="$(echo "$name" | tr 'a-z' 'A-Z')"
    if [[ "${common[*]}" == *"-DFETCHCONTENT_SOURCE_DIR_$upper="* ]]; then
        :
    elif [ -d "$FIRST/_deps/$lower-src" ]; then
        common+=("-DFETCHCONTENT_SOURCE_DIR_$upper=$FIRST/_deps/$lower-src")
    else
        echo "note  $name was not fetched by the first configuration; each configuration fetches it"
    fi
done

# Several options in one string (zsh does not split an unquoted variable; the quotes make the same shape here)
MERGED="Pass every -D option as its own argument"      # the reason, so that another failure (a fetch, a typo) is not taken for it
expect stop "merged string, $COPY first" "$MERGED" "-D$COPY=OFF -DCMAKE_BUILD_TYPE=Release -DJUCE_COPY_PLUGIN_AFTER_BUILD=OFF"
expect stop "merged string, $COPY not first (CMAKE_BUILD_TYPE first)" "$MERGED" "-DCMAKE_BUILD_TYPE=Release -D$COPY=OFF -DJUCE_COPY_PLUGIN_AFTER_BUILD=OFF"
expect stop "merged string, $COPY=ON hidden after another option" "$MERGED" "-DCMAKE_BUILD_TYPE=Release -D$COPY=ON"
expect stop "merged string with typed options" "$MERGED" "-DCMAKE_BUILD_TYPE:STRING=Release -D$COPY:BOOL=OFF"
expect stop "merged string in the middle of separate arguments" "$MERGED" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON "-DCMAKE_BUILD_TYPE=Release -D$COPY=OFF"
# A space between -D and the name (cmake accepts "-D name=value", so the rest of a merged string lands in the first value)
expect stop "merged string, a space after every -D" "$MERGED" "-D CMAKE_BUILD_TYPE=Release -D $COPY=OFF"
expect stop "merged string, a space after the second -D only" "$MERGED" "-DCMAKE_BUILD_TYPE=Release -D $COPY=OFF"

# The value is not ON / OFF
expect stop "$COPY=1" "must be exactly ON or OFF" "-D$COPY=1"
expect stop "$COPY=off (lower case)" "must be exactly ON or OFF" "-D$COPY=off"
expect stop "$COPY=FALSE" "must be exactly ON or OFF" "-D$COPY=FALSE"
expect stop "$COPY empty" "must be exactly ON or OFF" "-D$COPY="

# A copy is requested where it is not allowed, or the settings contradict each other
expect stop "auto-copy ON in a build that forbids it (CHEEBOW_FORBID_PLUGIN_COPY=ON)" "contradicts CHEEBOW_FORBID_PLUGIN_COPY=ON" \
    -DCMAKE_BUILD_TYPE=Release "${DEVELOPMENT[@]}" "$ON" -DCHEEBOW_FORBID_PLUGIN_COPY=ON
CI_VALUE=true expect stop "auto-copy ON on CI" "is not accepted on CI" -DCMAKE_BUILD_TYPE=Release "${DEVELOPMENT[@]}" "$ON"
expect stop "JUCE_COPY_PLUGIN_AFTER_BUILD=ON with the auto-copy OFF" "contradicts $COPY=OFF" \
    -DCMAKE_BUILD_TYPE=Release "$OFF" -DJUCE_COPY_PLUGIN_AFTER_BUILD=ON
if [ -n "$DEV" ]; then
    expect stop "release identity with auto-copy ON" "cannot be combined with $DEV=OFF" "${RELEASE[@]}" "$ON"
fi

# The right ways
expect pass "separate arguments, auto-copy OFF" "" -DCMAKE_BUILD_TYPE=Release "$OFF" -DJUCE_COPY_PLUGIN_AFTER_BUILD=OFF
expect pass "auto-copy OFF in a build that forbids copying" "" -DCMAKE_BUILD_TYPE=Release "$OFF" -DCHEEBOW_FORBID_PLUGIN_COPY=ON
CI_VALUE=true expect pass "the defaults on CI" "" -DCMAKE_BUILD_TYPE=Release
expect pass "release build, universal, auto-copy OFF" "" \
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" "${RELEASE[@]}" "$OFF" "${NO_TESTS[@]}"
expect pass "sanitizer flags with spaces in one value, auto-copy OFF" "" \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo "$OFF" "-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer -g"
for extra_case in "${EXTRA_PASS[@]}"; do
    parts=("${(@s:|:)extra_case}")
    expect pass "${parts[1]}" "" "$OFF" "${parts[@]:1}"
done
# The one way to copy: an explicit development build (positive control: a copy step is generated)
expect copies "explicit development build with auto-copy ON" "copies its plug-ins" -DCMAKE_BUILD_TYPE=Release "${DEVELOPMENT[@]}" "$ON"

# Distribution builds: the pinned SDK only
PACKAGE=(-DCMAKE_BUILD_TYPE=Release "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" "-D${PREFIX}_DISTRIBUTION_BUILD=ON" "${RELEASE[@]}" "$OFF" "${NO_TESTS[@]}")
EXTRA_SET=1
DIST_SET=1
EXTRA=("${DIST_ARGS[@]}")
# A distribution build is made of the files of one commit. With changed or untracked files in the product (during
# development) the pass case cannot run: the refusal is checked instead (CI runs on a clean checkout: the pass case).
if [ -e "$ROOT/.git" ] && [ -n "$(git -C "$ROOT" status --porcelain --untracked-files=all 2>/dev/null)" ]; then
    echo "note  the product has changed or untracked files: the distribution build must refuse them (the pass case runs on a clean checkout)"
    expect stop "distribution build of a source with changed or untracked files" "has changed or untracked files" "${PACKAGE[@]}"
else
    expect pass "distribution build as the packaging script (the pinned SDK, verified; no local source of a dependency)" "the pinned SDK ${SDK_VERSION}" "${PACKAGE[@]}"
fi
for name in "${DEPENDENCIES[@]}"; do
    upper="$(echo "$name" | tr 'a-z' 'A-Z')"
    expect stop "distribution build with a local $name" "does not accept a local source of a dependency: FETCHCONTENT_SOURCE_DIR_$upper" \
        "${PACKAGE[@]}" "-DFETCHCONTENT_SOURCE_DIR_$upper=$FIRST"
done
expect stop "distribution build with a local source of a dependency nobody named" "does not accept a local source of a dependency: FETCHCONTENT_SOURCE_DIR_ANYTHING" \
    "${PACKAGE[@]}" "-DFETCHCONTENT_SOURCE_DIR_ANYTHING=$FIRST"
expect stop "distribution build with every update disconnected" "FETCHCONTENT_UPDATES_DISCONNECTED=ON" \
    "${PACKAGE[@]}" -DFETCHCONTENT_UPDATES_DISCONNECTED=ON
expect stop "distribution build with auto-copy ON" "needs $COPY=OFF" \
    -DCMAKE_BUILD_TYPE=Release "-D${PREFIX}_DISTRIBUTION_BUILD=ON" "${RELEASE[@]}" "$ON" "${NO_TESTS[@]}"
if [ -n "$DEV" ]; then
    expect stop "distribution build with the development identity" "needs $DEV=OFF" \
        -DCMAKE_BUILD_TYPE=Release "-D${PREFIX}_DISTRIBUTION_BUILD=ON" "${DEVELOPMENT[@]}" "$OFF"
fi
expect stop "distribution build with FetchContent disconnected" "does not accept FETCHCONTENT_FULLY_DISCONNECTED" \
    "${PACKAGE[@]}" -DFETCHCONTENT_FULLY_DISCONNECTED=ON
expect stop "distribution build with the SDK's updates disconnected" "FETCHCONTENT_UPDATES_DISCONNECTED_CHEEBOWAUDIOKIT=ON: the SDK" \
    "${PACKAGE[@]}" -DFETCHCONTENT_UPDATES_DISCONNECTED_CHEEBOWAUDIOKIT=ON
EXTRA=("${DIST_ARGS[@]}" "-DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT=$OVERRIDE")
expect stop "distribution build with a local CheebowAudioKit" "does not accept the local CheebowAudioKit" "${PACKAGE[@]}"
unset EXTRA_SET EXTRA DIST_SET

# A build folder that a development build configured with a local dependency is then used for a distribution build
if [ ${#DEPENDENCIES[@]} -gt 0 ]; then
    upper="$(echo "${DEPENDENCIES[1]}" | tr 'a-z' 'A-Z')"
    count=$((count + 1))
    reuse="$WORK/cmake-guard-$count"
    rm -rf "$reuse"
    env -u CI cmake -S "$ROOT" -B "$reuse" "${common[@]}" "-DFETCHCONTENT_BASE_DIR=$reuse/_deps" -DCMAKE_BUILD_TYPE=Release "$OFF" "${NO_TESTS[@]}" \
        "${DIST_ARGS[@]}" > "$reuse.log" 2>&1
    if ! grep -q "^FETCHCONTENT_SOURCE_DIR_$upper:" "$reuse/CMakeCache.txt" 2>/dev/null; then
        echo "note  no local ${DEPENDENCIES[1]} to leave in a cache; the case is not run"
    else
        env -u CI cmake -S "$ROOT" -B "$reuse" -G "Unix Makefiles" "-D${PREFIX}_DISTRIBUTION_BUILD=ON" "${RELEASE[@]}" "$OFF" >> "$reuse.log" 2>&1
        if [ $? -ne 0 ] && says "$reuse.log" "does not accept a local source of a dependency: FETCHCONTENT_SOURCE_DIR_"; then
            echo "ok    stop: distribution build in a folder whose cache still has a local ${DEPENDENCIES[1]}"
        else
            echo "FAIL  not stopped: distribution build in a folder whose cache still has a local ${DEPENDENCIES[1]}"
            tail -6 "$reuse.log"
            failures=$((failures + 1))
        fi
    fi
    rm -rf "$reuse" "$reuse.log"
fi

# A build folder that was configured for a development build is then used for something else
count=$((count + 1))
reuse="$WORK/cmake-guard-$count"
rm -rf "$reuse"
env -u CI cmake -S "$ROOT" -B "$reuse" "${common[@]}" "-DFETCHCONTENT_BASE_DIR=$reuse/_deps" -DCMAKE_BUILD_TYPE=Release "$OFF" "${NO_TESTS[@]}" \
    "${DIST_ARGS[@]}" "-DFETCHCONTENT_SOURCE_DIR_CHEEBOWAUDIOKIT=$OVERRIDE" > "$reuse.log" 2>&1
env -u CI cmake -S "$ROOT" -B "$reuse" "${common[@]}" "-D${PREFIX}_DISTRIBUTION_BUILD=ON" "${RELEASE[@]}" "$OFF" >> "$reuse.log" 2>&1
if [ $? -ne 0 ] && says "$reuse.log" "possibly left in the CMake cache"; then
    echo "ok    stop: distribution build in a folder whose cache still has a local CheebowAudioKit"
else
    echo "FAIL  not stopped: distribution build in a folder whose cache still has a local CheebowAudioKit"
    failures=$((failures + 1))
fi
rm -rf "$reuse" "$reuse.log"
count=$((count + 1))
reuse="$WORK/cmake-guard-$count"
rm -rf "$reuse"
env -u CI cmake -S "$ROOT" -B "$reuse" "${common[@]}" "-DFETCHCONTENT_BASE_DIR=$reuse/_deps" -DCMAKE_BUILD_TYPE=Release "${DEVELOPMENT[@]}" "$ON" \
    "${KIT_ARGS[@]}" > "$reuse.log" 2>&1
env -u CI cmake -S "$ROOT" -B "$reuse" "${common[@]}" -DCHEEBOW_FORBID_PLUGIN_COPY=ON >> "$reuse.log" 2>&1
if [ $? -ne 0 ] && says "$reuse.log" "possibly left in the CMake cache"; then
    echo "ok    stop: a verification build in a folder whose cache still has the auto-copy ON"
else
    echo "FAIL  not stopped: a verification build in a folder whose cache still has the auto-copy ON"
    tail -6 "$reuse.log"
    failures=$((failures + 1))
fi
rm -rf "$reuse" "$reuse.log"

if [ -n "$KIT_DIR" ]; then
    expect pass "development build with the local CheebowAudioKit (says so)" "local development checkout" \
        -DCMAKE_BUILD_TYPE=Release "$OFF" "${NO_TESTS[@]}"
fi

rm -rf "$FIRST"
if [ $failures -ne 0 ]; then
    echo "$failures of $count checks FAILED"
    exit 1
fi
echo "all $count checks passed"
