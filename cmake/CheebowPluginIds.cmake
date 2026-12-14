# SPDX-License-Identifier: AGPL-3.0-or-later
# プラグイン識別子の検査。
# JUCE に依存しない。スクリプトモード (cmake -P) からも呼べる。
#
#   cheebow_validate_plugin_identity(
#       PRODUCT_NAME <name> MANUFACTURER_CODE <4 chars> PLUGIN_CODE <4 chars> BUNDLE_ID <id>
#       [REGISTRY <PLUGIN_IDS.json> ...])
#
# - 4 つとも必須。既定値はない。
# - PLUGIN_CODE は 4 文字で「先頭だけ大文字」(GarageBand の要件。JUCE の CMake API に記載)。
# - 台帳 (既定は開発リポジトリーの docs/PLUGIN_IDS.json。CheebowAudioKit-Shared では、その識別子の欄だけを写した直下の
#   PLUGIN_IDS.json。追加は REGISTRY か CHEEBOW_PLUGIN_IDS_EXTRA) と照合し、
#   コードだけ、または Bundle ID だけが既存の登録と重なる場合はエラーにする。
#   コードと Bundle ID の組が登録と完全に一致する場合は、その製品自身として通す。
# - どの台帳にもない組は、開発中は警告、配布モード (CHEEBOW_DISTRIBUTION_BUILD=ON) ではエラー。
include_guard(GLOBAL)

function(_cheebow_check_registry file code bundle_id out_registered)
    if(NOT EXISTS "${file}")
        message(FATAL_ERROR "cheebow: plugin ID registry not found: ${file}")
    endif()
    file(READ "${file}" _json)
    string(TOLOWER "${code}" _code_l)
    string(TOLOWER "${bundle_id}" _bundle_l)
    set(_registered FALSE)
    foreach(_section plugins kitInternal)
        string(JSON _count ERROR_VARIABLE _err LENGTH "${_json}" ${_section})
        if(_err OR _count EQUAL 0)
            continue()
        endif()
        math(EXPR _last "${_count} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _e_code GET "${_json}" ${_section} ${_i} pluginCode)
            string(JSON _e_bundle GET "${_json}" ${_section} ${_i} bundleId)
            string(JSON _e_name ERROR_VARIABLE _err GET "${_json}" ${_section} ${_i} productName)
            string(TOLOWER "${_e_code}" _e_code_l)
            string(TOLOWER "${_e_bundle}" _e_bundle_l)
            if(_e_code STREQUAL code AND _e_bundle_l STREQUAL _bundle_l)
                set(_registered TRUE)
            elseif(_e_code_l STREQUAL _code_l)
                message(FATAL_ERROR "cheebow: plugin code '${code}' is already reserved by '${_e_name}' (${_e_bundle}) in ${file}")
            elseif(_e_bundle_l STREQUAL _bundle_l)
                message(FATAL_ERROR "cheebow: bundle ID '${bundle_id}' is already reserved by '${_e_name}' (code ${_e_code}) in ${file}")
            endif()
        endforeach()
    endforeach()
    set(${out_registered} ${_registered} PARENT_SCOPE)
endfunction()

function(cheebow_validate_plugin_identity)
    cmake_parse_arguments(PARSE_ARGV 0 ARG "" "PRODUCT_NAME;MANUFACTURER_CODE;PLUGIN_CODE;BUNDLE_ID" "REGISTRY")
    foreach(_required PRODUCT_NAME MANUFACTURER_CODE PLUGIN_CODE BUNDLE_ID)
        if(NOT DEFINED ARG_${_required} OR "${ARG_${_required}}" STREQUAL "")
            message(FATAL_ERROR "cheebow: ${_required} is required (plugin identifiers have no defaults)")
        endif()
    endforeach()

    if(NOT ARG_PLUGIN_CODE MATCHES "^[A-Z][a-z0-9][a-z0-9][a-z0-9]$")
        message(FATAL_ERROR "cheebow: PLUGIN_CODE '${ARG_PLUGIN_CODE}' must be 4 characters: one upper-case letter, then lower-case letters or digits")
    endif()
    if(NOT ARG_MANUFACTURER_CODE MATCHES "^[A-Za-z0-9][A-Za-z0-9][A-Za-z0-9][A-Za-z0-9]$" OR NOT ARG_MANUFACTURER_CODE MATCHES "[A-Z]")
        message(FATAL_ERROR "cheebow: MANUFACTURER_CODE '${ARG_MANUFACTURER_CODE}' must be 4 alphanumeric characters with at least one upper-case letter")
    endif()
    if(NOT ARG_BUNDLE_ID MATCHES "^[a-z0-9]+(\\.[a-z0-9-]+)+$")
        message(FATAL_ERROR "cheebow: BUNDLE_ID '${ARG_BUNDLE_ID}' must be lower-case reverse-DNS (e.g. info.cheebow.newplugin)")
    endif()

    # 関数はどのディレクトリからも呼ばれるので、変数ではなく関数の定義場所から台帳を探す
    # 開発リポジトリーでは docs/PLUGIN_IDS.json (正本)。Shared には docs/ がないので、公開した製品の識別子の欄だけを写した
    # 直下の PLUGIN_IDS.json を使う (Shared 0.16.0)。docs/ の台帳があれば、今までと同じ
    set(_default_registry "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../docs/PLUGIN_IDS.json")
    if(NOT EXISTS "${_default_registry}" AND EXISTS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../PLUGIN_IDS.json")
        set(_default_registry "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../PLUGIN_IDS.json")
    endif()
    set(_registries "${_default_registry}" ${ARG_REGISTRY} ${CHEEBOW_PLUGIN_IDS_EXTRA})
    set(_registered FALSE)
    foreach(_file IN LISTS _registries)
        _cheebow_check_registry("${_file}" "${ARG_PLUGIN_CODE}" "${ARG_BUNDLE_ID}" _in_this)
        if(_in_this)
            set(_registered TRUE)
        endif()
    endforeach()
    if(NOT _registered)
        # 開発中は警告、配布モードではエラー (製品側の台帳は CHEEBOW_PLUGIN_IDS_EXTRA か REGISTRY で足す)
        if(CHEEBOW_DISTRIBUTION_BUILD)
            message(FATAL_ERROR "cheebow: '${ARG_PRODUCT_NAME}' (${ARG_PLUGIN_CODE}, ${ARG_BUNDLE_ID}) is not in the ID registry. A distribution build needs a registered identity: add it to the ID registry of CheebowAudioKit (PLUGIN_IDS.json), or to a registry file listed in CHEEBOW_PLUGIN_IDS_EXTRA.")
        else()
            message(WARNING "cheebow: '${ARG_PRODUCT_NAME}' (${ARG_PLUGIN_CODE}, ${ARG_BUNDLE_ID}) is not in the ID registry yet - reserve it before release (a distribution build will refuse it)")
        endif()
    endif()

    # 同じビルドの中での重複 (スクリプトモードではグローバルプロパティが使えないので省く)
    if(NOT CMAKE_SCRIPT_MODE_FILE)
        get_property(_seen GLOBAL PROPERTY CHEEBOW_PLUGIN_IDENTITIES)
        foreach(_key "code:${ARG_PLUGIN_CODE}" "bundle:${ARG_BUNDLE_ID}")
            if(_key IN_LIST _seen)
                message(FATAL_ERROR "cheebow: ${_key} is used by two plugins in this build")
            endif()
        endforeach()
        set_property(GLOBAL APPEND PROPERTY CHEEBOW_PLUGIN_IDENTITIES "code:${ARG_PLUGIN_CODE}" "bundle:${ARG_BUNDLE_ID}")
    endif()
endfunction()
