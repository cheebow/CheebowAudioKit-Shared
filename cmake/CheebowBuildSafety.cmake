# ビルドの安全検査: 意図しないプラグインのインストール (ビルド後の自動コピー) を、構成の時点で止める。
#
# 背景 (docs/QUALITY_LESSONS.md Q12、docs/LEGACY_ISSUES.md LEGACY-014):
#   シェルで複数の -D を 1 つの文字列にまとめて渡すと (zsh は引用符のない変数を分割しない)、
#   先頭のオプションの値に残り全部が入る。例: CHEEBOW_COPY_PLUGIN が "OFF -DCMAKE_BUILD_TYPE=Release" になる。
#   CMake は ON/OFF などの定数でない文字列を「真」と解釈するので、OFF のつもりの自動コピーが有効になり、
#   ビルドしただけで ~/Library/Audio/Plug-Ins へプラグインがコピーされる。FXtend で 2026-12-01 に実際に起きた。
#
# cheebow_check_build_arguments() は次を確かめ、満たさなければ FATAL_ERROR で止まる (ビルドファイルは生成されない):
#   1. CHEEBOW_COPY_PLUGIN は、厳密に ON か OFF (大文字)。
#   2. キャッシュ変数の値 (と名前) に「-D<名前>=」が紛れ込んでいない (まとめて渡された引数)。
#      -D と名前の間に空白がある形 (-D <名前>=) も同じ。
#   3. JUCE_COPY_PLUGIN_AFTER_BUILD をキャッシュ変数として渡した場合、真偽値で、CHEEBOW_COPY_PLUGIN と矛盾しない。
#      (JUCE 9.0.6 はこの名前のキャッシュ変数を読まない。コピーを決めるのは同名のターゲットプロパティで、
#       cheebow_add_plugin() が CHEEBOW_COPY_PLUGIN から設定する。矛盾した指定は、意図が分からないので止める。)
#
# 2 の例外:
#   - コンパイラーやリンカーのフラグの変数 (CMAKE_CXX_FLAGS など) は、-DNAME=value を正当に含む。
#     これらは、CMake の設定名 (CHEEBOW_* / CMAKE_* / FETCHCONTENT_* / JUCE_COPY_*) が入っているときだけ止める。
#   - CHEEBOW_BUILD_SAFETY_IGNORE に並べた名前のキャッシュ変数は調べない (製品が -D を含む値を正当に持つ場合)。
#     CHEEBOW_* の変数は、ここに書いても必ず調べる。
#
# Kit の最上位 CMakeLists.txt (依存を取得する前) と、CheebowPlugin.cmake の読み込み時、cheebow_add_plugin() の中で呼ぶ。
#
# 既存の製品 (自動コピーの変数の名前が製品ごとに違う) は、CheebowProductBuild.cmake を通して使う:
#   cheebow_check_build_arguments(COPY_VARIABLE <変数の名前> SETTING_PREFIX <製品の接頭辞>)
#   cheebow_verify_copy_setting(<ターゲット> COPY_VARIABLE <変数の名前>)
# 引数を省くと、これまでどおり CHEEBOW_COPY_PLUGIN を調べる。
include_guard(GLOBAL)

set(CHEEBOW_BUILD_SAFETY_IGNORE "" CACHE STRING
    "Cache variables that may contain '-D<name>=' on purpose (not checked for merged command-line arguments). CHEEBOW_* is always checked.")

function(cheebow_check_build_arguments)
    cmake_parse_arguments(PARSE_ARGV 0 ARG "" "COPY_VARIABLE;SETTING_PREFIX" "")
    if(NOT ARG_COPY_VARIABLE)
        set(ARG_COPY_VARIABLE CHEEBOW_COPY_PLUGIN)
    endif()
    set(_copy_name "${ARG_COPY_VARIABLE}")
    set(_setting_prefixes "CHEEBOW_|CMAKE_|FETCHCONTENT_|JUCE_COPY_")
    if(ARG_SETTING_PREFIX)
        string(APPEND _setting_prefixes "|${ARG_SETTING_PREFIX}")
    endif()
    set(_advice "Pass every -D option as its own argument (in a shell: an array, or separately quoted words). Nothing was configured; use a fresh build directory.")

    # 1. 自動コピーの設定は、厳密に ON か OFF
    if(DEFINED ${_copy_name} AND NOT "${${_copy_name}}" MATCHES "^(ON|OFF)$")
        message(FATAL_ERROR "cheebow: ${_copy_name} must be exactly ON or OFF, but is \"${${_copy_name}}\". ${_advice}")
    endif()

    # 2. まとめて渡された -D
    set(_merged "(^|[ \t])-D[ \t]*[A-Za-z_][A-Za-z0-9_]*(:[A-Za-z]+)?=")
    set(_merged_setting "(^|[ \t])-D[ \t]*(${_setting_prefixes})[A-Za-z0-9_]*(:[A-Za-z]+)?=")
    set(_flag_variable "^CMAKE_(C|CXX|OBJC|OBJCXX|ASM|Swift)_FLAGS(_[A-Za-z0-9]+)?(_INIT)?$|^CMAKE_(EXE|SHARED|MODULE|STATIC)_LINKER_FLAGS(_[A-Za-z0-9]+)?(_INIT)?$")
    get_cmake_property(_cache_variables CACHE_VARIABLES)
    foreach(_variable IN LISTS _cache_variables)
        if(_variable STREQUAL "CHEEBOW_BUILD_SAFETY_IGNORE")
            continue()
        endif()
        if(_variable IN_LIST CHEEBOW_BUILD_SAFETY_IGNORE AND NOT _variable MATCHES "^CHEEBOW_")
            continue()
        endif()
        get_property(_type CACHE "${_variable}" PROPERTY TYPE)
        if(_type STREQUAL "INTERNAL" OR _type STREQUAL "STATIC")
            continue()   # CMake やモジュールが内部で持つ値。コマンドラインの -D は INTERNAL にならない
        endif()
        set(_text "${_variable} ${${_variable}}")
        if(_variable MATCHES "${_flag_variable}")
            set(_pattern "${_merged_setting}")
        else()
            set(_pattern "${_merged}")
        endif()
        if(_text MATCHES "${_pattern}")
            message(FATAL_ERROR "cheebow: several -D options seem to have been passed as one string: the cache variable \"${_variable}\" is \"${${_variable}}\". ${_advice} (If this value is intended, add the variable's name to CHEEBOW_BUILD_SAFETY_IGNORE.)")
        endif()
    endforeach()

    # 3. JUCE の同名のキャッシュ変数との矛盾
    if(DEFINED CACHE{JUCE_COPY_PLUGIN_AFTER_BUILD})
        set(_juce_copy "$CACHE{JUCE_COPY_PLUGIN_AFTER_BUILD}")
        if(NOT _juce_copy MATCHES "^(ON|OFF|TRUE|FALSE|YES|NO|1|0)$")
            message(FATAL_ERROR "cheebow: JUCE_COPY_PLUGIN_AFTER_BUILD must be a plain boolean, but is \"${_juce_copy}\". ${_advice}")
        endif()
        if(_juce_copy AND NOT ${_copy_name})
            message(FATAL_ERROR "cheebow: JUCE_COPY_PLUGIN_AFTER_BUILD=${_juce_copy} contradicts ${_copy_name}=OFF. Copying after the build is controlled by ${_copy_name} only (JUCE does not read a cache variable of that name).")
        endif()
    endif()
endfunction()

# juce_add_plugin() のあとで、JUCE 側の設定 (ターゲットプロパティ JUCE_COPY_PLUGIN_AFTER_BUILD) が
# CHEEBOW_COPY_PLUGIN と一致していることを確かめる。cheebow_add_plugin() が呼ぶ。
function(cheebow_verify_copy_setting target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "COPY_VARIABLE" "")
    if(NOT ARG_COPY_VARIABLE)
        set(ARG_COPY_VARIABLE CHEEBOW_COPY_PLUGIN)
    endif()
    set(_copy_name "${ARG_COPY_VARIABLE}")
    set(_copy "${${_copy_name}}")
    set(_targets "${target}")
    foreach(_format AU AUv3 VST VST3 AAX LV2 Unity Standalone)
        if(TARGET "${target}_${_format}")
            list(APPEND _targets "${target}_${_format}")
        endif()
    endforeach()
    foreach(_each IN LISTS _targets)
        get_target_property(_wants_copy "${_each}" JUCE_COPY_PLUGIN_AFTER_BUILD)
        if(_copy STREQUAL "ON")
            if(_each STREQUAL target AND NOT _wants_copy)
                message(FATAL_ERROR "cheebow: ${_copy_name}=ON, but JUCE has copying disabled for ${_each}")
            endif()
        elseif(_wants_copy)
            message(FATAL_ERROR "cheebow: ${_copy_name}=OFF, but JUCE has copying enabled for ${_each} (JUCE_COPY_PLUGIN_AFTER_BUILD is \"${_wants_copy}\"). Building would install the plugin into the user's plug-in folder.")
        endif()
    endforeach()
endfunction()
