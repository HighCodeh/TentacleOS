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

#include "auth_otp.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"

#include "auth_crypto.h"

#define BYTE_BITS              8U
#define BASE32_BITS            5U
#define BASE32_MASK            31U
#define OTP_TRUNCATION_MASK    15U
#define OTP_SIGN_MASK          0x7fffffffU
#define OTP_DECIMAL_BASE       10U
#define URI_SECRET_ENCODED_MAX 104U
#define URI_FIELD_SECRET       1U
#define URI_FIELD_ISSUER       2U
#define URI_FIELD_ALGORITHM    4U
#define URI_FIELD_DIGITS       8U
#define URI_FIELD_PERIOD       16U
#define URI_FIELD_COUNTER      32U

static const char *TAG = "AUTH_OTP";

static int hex_digit(char value);
static bool valid_text(const char *text);
static bool decode_text(const char *data, size_t size, char *out, size_t capacity);
static bool parse_number(const char *text, uint64_t *out_value);
static bool decode_secret(const char *text, auth_otp_account_t *account);

esp_err_t auth_otp_validate(const auth_otp_account_t *account) {
  if (account == NULL || account->type >= AUTH_OTP_TYPE_COUNT ||
      account->hash >= AUTH_OTP_HASH_COUNT || account->secret_size == 0 ||
      account->secret_size > AUTH_OTP_SECRET_MAX || account->digits < AUTH_OTP_MIN_DIGITS ||
      account->digits > AUTH_OTP_MAX_DIGITS || account->period < AUTH_OTP_MIN_PERIOD ||
      account->period > AUTH_OTP_MAX_PERIOD || account->label[0] == '\0' ||
      memchr(account->label, '\0', sizeof(account->label)) == NULL ||
      memchr(account->issuer, '\0', sizeof(account->issuer)) == NULL ||
      !valid_text(account->label) || !valid_text(account->issuer))
    return ESP_ERR_INVALID_ARG;
  return ESP_OK;
}

esp_err_t auth_otp_parse_uri(const char *uri, auth_otp_account_t *out_account) {
  if (uri == NULL || out_account == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_account, 0, sizeof(*out_account));
  auth_otp_account_t candidate = {.digits = AUTH_OTP_MIN_DIGITS, .period = AUTH_OTP_DEFAULT_PERIOD};
  char value[URI_SECRET_ENCODED_MAX + 1] = {0};
  esp_err_t result = ESP_ERR_INVALID_ARG;
  size_t size = strnlen(uri, AUTH_OTP_URI_MAX + 1);
  if (size == 0 || size > AUTH_OTP_URI_MAX)
    goto cleanup;
  const char *label;
  if (strncmp(uri, "otpauth://totp/", sizeof("otpauth://totp/") - 1) == 0) {
    label = uri + sizeof("otpauth://totp/") - 1;
    candidate.type = AUTH_OTP_TOTP;
  } else if (strncmp(uri, "otpauth://hotp/", sizeof("otpauth://hotp/") - 1) == 0) {
    label = uri + sizeof("otpauth://hotp/") - 1;
    candidate.type = AUTH_OTP_HOTP;
  } else {
    goto cleanup;
  }
  const char *query = strchr(label, '?');
  if (query == NULL ||
      !decode_text(label, (size_t)(query - label), candidate.label, sizeof(candidate.label)))
    goto cleanup;
  unsigned fields = 0;
  for (const char *part = query + 1; *part != '\0';) {
    const char *end = strchr(part, '&');
    if (end == NULL)
      end = uri + size;
    const char *equals = memchr(part, '=', (size_t)(end - part));
    if (equals == NULL || equals == part ||
        !decode_text(equals + 1, (size_t)(end - equals - 1), value, sizeof(value)))
      goto cleanup;
    size_t name_size = (size_t)(equals - part);
    unsigned field = 0;
    uint64_t number = 0;
    if (name_size == sizeof("secret") - 1 && memcmp(part, "secret", name_size) == 0) {
      field = URI_FIELD_SECRET;
      if (!decode_secret(value, &candidate))
        goto cleanup;
    } else if (name_size == sizeof("issuer") - 1 && memcmp(part, "issuer", name_size) == 0) {
      field = URI_FIELD_ISSUER;
      if (strlen(value) > AUTH_OTP_LABEL_MAX)
        goto cleanup;
      memcpy(candidate.issuer, value, strlen(value) + 1);
    } else if (name_size == sizeof("algorithm") - 1 && memcmp(part, "algorithm", name_size) == 0) {
      field = URI_FIELD_ALGORITHM;
      if (strcmp(value, "SHA1") == 0)
        candidate.hash = AUTH_OTP_SHA1;
      else if (strcmp(value, "SHA256") == 0)
        candidate.hash = AUTH_OTP_SHA256;
      else if (strcmp(value, "SHA512") == 0)
        candidate.hash = AUTH_OTP_SHA512;
      else
        goto cleanup;
    } else if (name_size == sizeof("digits") - 1 && memcmp(part, "digits", name_size) == 0) {
      field = URI_FIELD_DIGITS;
      if (!parse_number(value, &number) || number < AUTH_OTP_MIN_DIGITS ||
          number > AUTH_OTP_MAX_DIGITS)
        goto cleanup;
      candidate.digits = (uint8_t)number;
    } else if (name_size == sizeof("period") - 1 && memcmp(part, "period", name_size) == 0) {
      field = URI_FIELD_PERIOD;
      if (!parse_number(value, &number) || number < AUTH_OTP_MIN_PERIOD ||
          number > AUTH_OTP_MAX_PERIOD)
        goto cleanup;
      candidate.period = (uint32_t)number;
    } else if (name_size == sizeof("counter") - 1 && memcmp(part, "counter", name_size) == 0) {
      field = URI_FIELD_COUNTER;
      if (!parse_number(value, &candidate.counter))
        goto cleanup;
    }
    if (field != 0 && (fields & field) != 0)
      goto cleanup;
    fields |= field;
    part = *end == '&' ? end + 1 : end;
    if (*end == '&' && *part == '\0')
      goto cleanup;
  }
  if ((fields & URI_FIELD_SECRET) == 0 ||
      (candidate.type == AUTH_OTP_HOTP &&
       ((fields & URI_FIELD_COUNTER) == 0 || (fields & URI_FIELD_PERIOD) != 0)) ||
      (candidate.type == AUTH_OTP_TOTP && (fields & URI_FIELD_COUNTER) != 0))
    goto cleanup;
  result = auth_otp_validate(&candidate);
  if (result == ESP_OK)
    *out_account = candidate;
cleanup:
  auth_crypto_wipe(value, sizeof(value));
  auth_crypto_wipe(&candidate, sizeof(candidate));
  return result;
}

esp_err_t auth_otp_code(const auth_otp_account_t *account,
                        uint64_t moving_factor,
                        char out_code[AUTH_OTP_CODE_SIZE]) {
  if (out_code == NULL)
    return ESP_ERR_INVALID_ARG;
  memset(out_code, 0, AUTH_OTP_CODE_SIZE);
  if (auth_otp_validate(account) != ESP_OK)
    return ESP_ERR_INVALID_ARG;
  const psa_algorithm_t hashes[] = {PSA_ALG_SHA_1, PSA_ALG_SHA_256, PSA_ALG_SHA_512};
  uint8_t counter[sizeof(moving_factor)];
  for (size_t i = 0; i < sizeof(counter); ++i)
    counter[sizeof(counter) - 1 - i] = (uint8_t)(moving_factor >> (i * BYTE_BITS));
  uint8_t digest[AUTH_CRYPTO_DIGEST_MAX] = {0};
  size_t digest_size = 0;
  auth_crypto_mac_t params = {.key = {account->secret, account->secret_size},
                              .hash = hashes[account->hash]};
  esp_err_t result = auth_crypto_mac(
      &params, (auth_crypto_span_t){counter, sizeof(counter)}, digest, &digest_size);
  if (result == ESP_OK) {
    size_t offset = digest[digest_size - 1] & OTP_TRUNCATION_MASK;
    uint32_t value = 0;
    for (size_t i = 0; i < sizeof(value); ++i)
      value = (value << BYTE_BITS) | digest[offset + i];
    value &= OTP_SIGN_MASK;
    uint32_t modulus = 1;
    for (unsigned i = 0; i < account->digits; ++i)
      modulus *= OTP_DECIMAL_BASE;
    int written = snprintf(
        out_code, AUTH_OTP_CODE_SIZE, "%0*u", account->digits, (unsigned)(value % modulus));
    if (written != account->digits) {
      memset(out_code, 0, AUTH_OTP_CODE_SIZE);
      result = ESP_FAIL;
    }
  } else {
    ESP_LOGE(TAG, "OTP computation failed");
  }
  auth_crypto_wipe(digest, sizeof(digest));
  return result;
}

static int hex_digit(char value) {
  if (value >= '0' && value <= '9')
    return value - '0';
  if (value >= 'a' && value <= 'f')
    return value - 'a' + OTP_DECIMAL_BASE;
  if (value >= 'A' && value <= 'F')
    return value - 'A' + OTP_DECIMAL_BASE;
  return -1;
}

static bool decode_text(const char *data, size_t size, char *out, size_t capacity) {
  size_t written = 0;
  for (size_t i = 0; i < size; ++i) {
    unsigned char value = (unsigned char)data[i];
    if (value == '%') {
      if (size - i < 3)
        return false;
      int high = hex_digit(data[i + 1]), low = hex_digit(data[i + 2]);
      if (high < 0 || low < 0)
        return false;
      value = (unsigned char)((high << 4) | low);
      i += 2;
    }
    if (value < ' ' || value == 0x7f || written + 1 >= capacity)
      return false;
    out[written++] = (char)value;
  }
  out[written] = '\0';
  return written != 0 && valid_text(out);
}

static bool parse_number(const char *text, uint64_t *out_value) {
  if (*text == '\0')
    return false;
  uint64_t value = 0;
  for (; *text != '\0'; ++text) {
    if (*text < '0' || *text > '9' ||
        value > (UINT64_MAX - (unsigned)(*text - '0')) / OTP_DECIMAL_BASE)
      return false;
    value = value * OTP_DECIMAL_BASE + (unsigned)(*text - '0');
  }
  *out_value = value;
  return true;
}

static bool decode_secret(const char *text, auth_otp_account_t *account) {
  uint32_t bits = 0;
  unsigned available = 0;
  size_t count = 0, characters = 0, padding = 0;
  for (; *text != '\0'; ++text) {
    unsigned char value = (unsigned char)*text;
    if (value == '=') {
      ++padding;
      continue;
    }
    if (padding != 0)
      return false;
    if (value >= 'a' && value <= 'z')
      value -= 'a' - 'A';
    if (value >= 'A' && value <= 'Z')
      value -= 'A';
    else if (value >= '2' && value <= '7')
      value = (uint8_t)(value - '2' + 26);
    else
      return false;
    bits = (bits << BASE32_BITS) | (value & BASE32_MASK);
    available += BASE32_BITS;
    ++characters;
    if (available >= BYTE_BITS) {
      if (count >= AUTH_OTP_SECRET_MAX)
        return false;
      available -= BYTE_BITS;
      account->secret[count++] = (uint8_t)(bits >> available);
    }
  }
  if (count == 0 || available >= BASE32_BITS || (bits & ((1U << available) - 1)) != 0 ||
      (padding != 0 && (padding > 6 || (characters + padding) % 8 != 0)))
    return false;
  account->secret_size = (uint8_t)count;
  return true;
}

static bool valid_text(const char *text) {
  const unsigned char *cursor = (const unsigned char *)text;
  while (*cursor != 0) {
    uint32_t value = *cursor++;
    if (value < 0x80) {
      if (value < 0x20 || value == 0x7f)
        return false;
      continue;
    }
    unsigned remaining;
    uint32_t minimum;
    if (value >= 0xc2 && value <= 0xdf) {
      remaining = 1;
      minimum = 0x80;
      value &= 0x1f;
    } else if (value >= 0xe0 && value <= 0xef) {
      remaining = 2;
      minimum = 0x800;
      value &= 0x0f;
    } else if (value >= 0xf0 && value <= 0xf4) {
      remaining = 3;
      minimum = 0x10000;
      value &= 0x07;
    } else
      return false;
    while (remaining-- != 0) {
      if ((*cursor & 0xc0) != 0x80)
        return false;
      value = (value << 6) | (*cursor++ & 0x3f);
    }
    if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
      return false;
  }
  return true;
}
