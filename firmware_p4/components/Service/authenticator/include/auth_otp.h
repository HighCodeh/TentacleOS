// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

#ifndef AUTH_OTP_H
#define AUTH_OTP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUTH_OTP_LABEL_MAX      64U
#define AUTH_OTP_SECRET_MAX     64U
#define AUTH_OTP_URI_MAX        1024U
#define AUTH_OTP_CODE_SIZE      9U
#define AUTH_OTP_DEFAULT_PERIOD 30U
#define AUTH_OTP_MIN_PERIOD     15U
#define AUTH_OTP_MAX_PERIOD     120U
#define AUTH_OTP_MIN_DIGITS     6U
#define AUTH_OTP_MAX_DIGITS     8U

typedef enum { AUTH_OTP_TOTP = 0, AUTH_OTP_HOTP, AUTH_OTP_TYPE_COUNT } auth_otp_type_t;

typedef enum {
  AUTH_OTP_SHA1 = 0,
  AUTH_OTP_SHA256,
  AUTH_OTP_SHA512,
  AUTH_OTP_HASH_COUNT
} auth_otp_hash_t;

typedef struct {
  char label[AUTH_OTP_LABEL_MAX + 1];
  char issuer[AUTH_OTP_LABEL_MAX + 1];
  uint8_t secret[AUTH_OTP_SECRET_MAX];
  uint8_t secret_size;
  uint8_t digits;
  uint8_t type;
  uint8_t hash;
  uint32_t period;
  uint64_t counter;
} auth_otp_account_t;

esp_err_t auth_otp_parse_uri(const char *uri, auth_otp_account_t *out_account);
esp_err_t auth_otp_validate(const auth_otp_account_t *account);
esp_err_t auth_otp_code(const auth_otp_account_t *account,
                        uint64_t moving_factor,
                        char out_code[AUTH_OTP_CODE_SIZE]);

#ifdef __cplusplus
}
#endif
#endif
