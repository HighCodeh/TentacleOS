# Copyright (c) 2025 HIGH CODE LLC
#
# TentacleOS is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# TentacleOS is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

set(AUTH_UPSTREAM_SOURCES
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_asn1.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_credential_management.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_credential_store.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_credentials.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_encode.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_get_info.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_parse.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_pin.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_pin_protocol.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_pin_uv_auth_token.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_reset.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_selection.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctap_string.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/ctaphid.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core/utils.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/crypto/sha256/sha256.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/crypto/hmac/hmac.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/crypto/hkdf/hkdf.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/lib/tinycbor/src/cborencoder.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/lib/tinycbor/src/cborencoder_close_container_checked.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/lib/tinycbor/src/cborerrorstrings.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/lib/tinycbor/src/cborparser.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/lib/tinycbor/src/cborvalidation.c"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/lib/tinycbor/src/cborparser_dup_string.c"
)
set(AUTH_UPSTREAM_INCLUDES
  "${CMAKE_CURRENT_LIST_DIR}/upstream/core"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/crypto/hash"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/crypto/sha256"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/crypto/hmac"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/crypto/hkdf"
  "${CMAKE_CURRENT_LIST_DIR}/upstream/lib/tinycbor/src"
  "${CMAKE_CURRENT_LIST_DIR}/cbor_config"
)
set(AUTH_COMPILE_DEFINITIONS
  LIONKEY_DEBUG_LEVEL=0 LIONKEY_DEVELOPMENT_OVERRIDE=0
  CBOR_PARSER_MAX_RECURSIONS=4 CBOR_NO_FLOATING_POINT CBOR_STATIC_DEFINE)
if(NOT CMAKE_SCRIPT_MODE_FILE)
  set_source_files_properties(${AUTH_UPSTREAM_SOURCES} PROPERTIES
    COMPILE_DEFINITIONS "${AUTH_COMPILE_DEFINITIONS}"
    COMPILE_OPTIONS "-Wno-unused-parameter;-Wno-unused-variable;-Wno-unused-but-set-variable;-Wno-unused-function")
  set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/auth_fido.c"
    "${CMAKE_CURRENT_LIST_DIR}/auth_service.c" PROPERTIES
    COMPILE_DEFINITIONS "${AUTH_COMPILE_DEFINITIONS}")
endif()
