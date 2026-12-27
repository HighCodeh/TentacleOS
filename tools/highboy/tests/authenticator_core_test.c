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

#include <assert.h>
#include <errno.h>
#include <sys/wait.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "auth_accounts.h"
#include "auth_crypto.h"
#include "auth_fido.h"
#include "storage_atomic.h"

static unsigned allocations, fail_allocation, leases;
static unsigned writes;
static unsigned fs_calls, fail_fs_call, crash_fs_call;
static bool fail_stat, busy_card;
static bool fail_fs(void){++fs_calls;if(fs_calls==fail_fs_call){errno=EIO;return true;}return false;}
static int after_fs(int result){if(fs_calls==crash_fs_call)_exit(77);return result;}
int fixture_stat(const char *path,struct stat *info){if(fail_stat){errno=EIO;return -1;}return stat(path,info);}
int fixture_rename(const char *from,const char *to){if(fail_fs())return -1;return after_fs(rename(from,to));}
int fixture_unlink(const char *path){if(fail_fs())return -1;return after_fs(unlink(path));}
int fixture_rmdir(const char *path){if(fail_fs())return -1;return after_fs(rmdir(path));}
static bool mounted = true, fail_write;
static uint32_t mac_calls, fail_mac_call, short_mac_call;
static uint32_t checkpoint_calls, cancel_checkpoint;

psa_status_t fixture_mac_compute(psa_key_id_t key, psa_algorithm_t algorithm,
 const uint8_t *input, size_t input_size, uint8_t *output, size_t capacity, size_t *written) {
  ++mac_calls;
  if (mac_calls == fail_mac_call)
    return PSA_ERROR_GENERIC_ERROR;
  psa_status_t status = psa_mac_compute(key, algorithm, input, input_size, output, capacity, written);
  if (status == PSA_SUCCESS && mac_calls == short_mac_call)
    --*written;
  return status;
}

static esp_err_t checkpoint(void *context) {
  assert(context == &checkpoint_calls);
  ++checkpoint_calls;
  assert(mac_calls <= (checkpoint_calls - 1) * AUTH_CRYPTO_KDF_BATCH);
  return checkpoint_calls == cancel_checkpoint ? ESP_ERR_INVALID_STATE : ESP_OK;
}

static void derived_key_cases(void) {
  uint8_t password[AUTH_VAULT_PASSWORD_MAX], salt[AUTH_CRYPTO_SALT_SIZE];
  uint8_t expected[AUTH_CRYPTO_KEY_SIZE], actual[AUTH_CRYPTO_KEY_SIZE];
  const auth_crypto_progress_t progress = {.checkpoint = checkpoint, .context = &checkpoint_calls};
  const size_t sizes[] = {AUTH_VAULT_PASSWORD_MIN, AUTH_CRYPTO_DIGEST_MAX, sizeof(password)};
  for (size_t index = 0; index < sizeof(password); ++index)
    password[index] = (uint8_t)index;
  for (size_t index = 0; index < sizeof(salt); ++index)
    salt[index] = (uint8_t)index;
  const auth_crypto_span_t valid_password = {password, sizeof(password)};
  const auth_crypto_progress_t invalid_progress = {0};
  assert(auth_crypto_derive_with_progress(valid_password, salt, &invalid_progress, actual) == ESP_ERR_INVALID_ARG);
  assert(auth_crypto_derive_with_progress(valid_password, NULL, &progress, actual) == ESP_ERR_INVALID_ARG);
  assert(auth_crypto_derive_with_progress(valid_password, salt, &progress, NULL) == ESP_ERR_INVALID_ARG);
  assert(auth_crypto_derive_with_progress((auth_crypto_span_t){0}, salt, &progress, actual) == ESP_ERR_INVALID_ARG);
  for (size_t index = 0; index < sizeof(sizes) / sizeof(sizes[0]); ++index) {
    psa_key_derivation_operation_t reference = PSA_KEY_DERIVATION_OPERATION_INIT;
    assert(psa_key_derivation_setup(&reference, PSA_ALG_PBKDF2_HMAC(PSA_ALG_SHA_256)) == PSA_SUCCESS);
    assert(psa_key_derivation_input_integer(&reference, PSA_KEY_DERIVATION_INPUT_COST, AUTH_CRYPTO_KDF_ITERATIONS) == PSA_SUCCESS);
    assert(psa_key_derivation_input_bytes(&reference, PSA_KEY_DERIVATION_INPUT_SALT, salt, sizeof(salt)) == PSA_SUCCESS);
    assert(psa_key_derivation_input_bytes(&reference, PSA_KEY_DERIVATION_INPUT_PASSWORD, password, sizes[index]) == PSA_SUCCESS);
    assert(psa_key_derivation_output_bytes(&reference, expected, sizeof(expected)) == PSA_SUCCESS);
    assert(psa_key_derivation_abort(&reference) == PSA_SUCCESS);
    mac_calls = checkpoint_calls = 0;
    assert(auth_crypto_derive_with_progress((auth_crypto_span_t){password, sizes[index]}, salt, &progress, actual) == ESP_OK);
    assert(!memcmp(expected, actual, sizeof(actual)) && mac_calls == AUTH_CRYPTO_KDF_ITERATIONS);
    assert(checkpoint_calls == 1 + (AUTH_CRYPTO_KDF_ITERATIONS + AUTH_CRYPTO_KDF_BATCH - 1) / AUTH_CRYPTO_KDF_BATCH);
    assert(auth_crypto_derive((auth_crypto_span_t){password, sizes[index]}, salt, actual) == ESP_OK);
    assert(!memcmp(expected, actual, sizeof(actual)));
  }
  const uint32_t checkpoints[] = {1, 2, 1 + (AUTH_CRYPTO_KDF_ITERATIONS + AUTH_CRYPTO_KDF_BATCH - 1) / AUTH_CRYPTO_KDF_BATCH};
  for (size_t index = 0; index < sizeof(checkpoints) / sizeof(checkpoints[0]); ++index) {
    cancel_checkpoint = checkpoints[index];
    mac_calls = checkpoint_calls = 0;
    memset(actual, 0xa5, sizeof(actual));
    assert(auth_crypto_derive_with_progress((auth_crypto_span_t){password, sizeof(password)}, salt, &progress, actual) == ESP_ERR_INVALID_STATE);
    assert(checkpoint_calls == cancel_checkpoint);
    for (size_t byte = 0; byte < sizeof(actual); ++byte)
      assert(actual[byte] == 0);
  }
  cancel_checkpoint = 0;
  const uint32_t failures[] = {1, AUTH_CRYPTO_KDF_BATCH, AUTH_CRYPTO_KDF_BATCH + 1, AUTH_CRYPTO_KDF_ITERATIONS};
  for (size_t index = 0; index < sizeof(failures) / sizeof(failures[0]); ++index) {
    mac_calls = checkpoint_calls = 0;
    fail_mac_call = failures[index];
    assert(auth_crypto_derive_with_progress((auth_crypto_span_t){password, sizeof(password)}, salt, &progress, actual) == ESP_FAIL);
    for (size_t byte = 0; byte < sizeof(actual); ++byte)
      assert(actual[byte] == 0);
  }
  fail_mac_call = 0;
  mac_calls = checkpoint_calls = 0;
  short_mac_call = 1;
  assert(auth_crypto_derive_with_progress((auth_crypto_span_t){password, sizeof(password)}, salt, &progress, actual) == ESP_FAIL);
  for (size_t byte = 0; byte < sizeof(actual); ++byte)
    assert(actual[byte] == 0);
  short_mac_call = 0;
  puts("PASS: cooperative PBKDF2 matches original SDK output, keeps all iterations, bounds checkpoints, cancels before/during/after derivation and wipes failed output");
}

void *heap_caps_malloc(size_t size, unsigned caps) {
  assert(caps == 3);
  if (++allocations == fail_allocation)
    return NULL;
  return malloc(size);
}
void *heap_caps_calloc(size_t n, size_t size, unsigned caps) {
  void *p = heap_caps_malloc(n * size, caps);
  if (p != NULL)
    memset(p, 0, n * size);
  return p;
}
bool vfs_sdcard_try_acquire(void) { if(busy_card)return false; ++leases; return true; }
bool vfs_sdcard_is_mounted(void) { return mounted; }
void vfs_sdcard_release(void) { assert(leases); --leases; }
esp_err_t fixture_write_atomic(const char *p, const void *data, size_t size) {
  ++writes;
  return fail_write ? ESP_FAIL : storage_write_atomic(p, data, size);
}

static const char *INVALID_DEMO_URI =
    "otpauth://totp/batman%3Auser?secret=FEIJAO&issuer=batman&algorithm=SHA1&digits=6&period=30";

static void print_hex(const void *data, size_t size) {
  const uint8_t *bytes = data;
  for (size_t index = 0; index < size; ++index)
    printf("%02x", bytes[index]);
  putchar('\t');
}

static void otp_server(void) {
  char line[AUTH_OTP_URI_MAX * 2];
  while (fgets(line, sizeof(line), stdin) != NULL) {
    size_t size = strlen(line);
    assert(size > 0 && line[size - 1] == '\n');
    line[size - 1] = '\0';
    char *uri = strchr(line, '\t');
    assert(uri != NULL);
    *uri++ = '\0';
    char *end;
    uint64_t factor = strtoull(line, &end, 10);
    assert(*end == '\0');
    auth_otp_account_t account;
    memset(&account, 0xa5, sizeof(account));
    if (auth_otp_parse_uri(uri, &account) != ESP_OK) {
      for (size_t index = 0; index < sizeof(account); ++index)
        assert(((const uint8_t *)&account)[index] == 0);
      puts("INVALID");
      continue;
    }
    char code[AUTH_OTP_CODE_SIZE];
    assert(auth_otp_code(&account, factor, code) == ESP_OK);
    printf("OK\t%u\t%u\t%u\t%" PRIu32 "\t%" PRIu64 "\t", account.type,
           account.hash, account.digits, account.period, account.counter);
    print_hex(account.label, strlen(account.label));
    print_hex(account.issuer, strlen(account.issuer));
    print_hex(account.secret, account.secret_size);
    puts(code);
  }
}

static void otp_vectors(void) {
  const char *hotp[] = {"755224", "287082", "359152", "969429", "338314",
                        "254676", "287922", "162583", "399871", "520489"};
  auth_otp_account_t a = {.label = "RFC", .period = 30, .digits = 6, .secret_size = 20};
  memcpy(a.secret, "12345678901234567890", 20);
  char code[AUTH_OTP_CODE_SIZE];
  for (size_t i = 0; i < 10; ++i) {
    assert(auth_otp_code(&a, i, code) == ESP_OK);
    assert(strcmp(code, hotp[i]) == 0);
  }
  const uint64_t times[] = {59, 1111111109, 1111111111, 1234567890, 2000000000, 20000000000ULL};
  const char *expected[3][6] = {
    {"94287082", "07081804", "14050471", "89005924", "69279037", "65353130"},
    {"46119246", "68084774", "67062674", "91819424", "90698825", "77737706"},
    {"90693936", "25091201", "99943326", "93441116", "38618901", "47863826"}};
  const unsigned sizes[] = {20, 32, 64};
  a.digits = 8;
  for (unsigned hash = 0; hash < 3; ++hash) {
    a.hash = hash;
    a.secret_size = sizes[hash];
    for (unsigned i = 0; i < a.secret_size; ++i)
      a.secret[i] = "1234567890"[i % 10];
    for (unsigned i = 0; i < 6; ++i) {
      assert(auth_otp_code(&a, times[i] / 30, code) == ESP_OK);
      assert(strcmp(code, expected[hash][i]) == 0);
    }
  }
  a.hash = AUTH_OTP_HASH_COUNT;
  assert(auth_otp_code(&a, 0, code) != ESP_OK && code[0] == 0);
}

static void uri_cases(void) {
  auth_otp_account_t a;
  assert(auth_otp_parse_uri("otpauth://totp/Example%3Aalice?secret=JBSWY3DPEHPK3PXP&issuer=Example", &a) == ESP_OK);
  assert(strcmp(a.label, "Example:alice") == 0 && a.secret_size == 10 && a.period == 30);
  const char *invalid[] = {
    INVALID_DEMO_URI,
    "", "https://totp/a?secret=AA", "otpauth://totp/a", "otpauth://totp/a?secret=A",
    "otpauth://totp/a?secret=AB", "otpauth://totp/a?secret=AA&secret=AA",
    "otpauth://totp/%00?secret=AA", "otpauth://totp/%?secret=AA", "otpauth://totp/a?secret=AA&",
    "otpauth://hotp/a?secret=AA", "otpauth://hotp/a?secret=AA&counter=-1",
    "otpauth://hotp/a?secret=AA&counter=18446744073709551616",
    "otpauth://totp/a?secret=AA&counter=1", "otpauth://totp/a?secret=AA&period=0",
    "otpauth://totp/a?secret=AA&digits=9", "otpauth://totp/a?secret=AA&algorithm=MD5",
    "otpauth://totp/%C0%AF?secret=AA", "otpauth://totp/%ED%A0%80?secret=AA",
    "otpauth://totp/%F4%90%80%80?secret=AA", "otpauth://totp/%E2%82?secret=AA",
    "otpauth://totp/a?secret=AA=A", "otpauth://totp/a?secret=AA&issuer=%01"
  };
  for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
    memset(&a, 0xa5, sizeof(a));
    assert(auth_otp_parse_uri(invalid[i], &a) != ESP_OK);
    for (size_t j = 0; j < sizeof(a); ++j)
      assert(((uint8_t *)&a)[j] == 0);
  }
}

static void vault_cases(void) {
  auth_vault_t *v = NULL;
  const char *password = "test passphrase for SD persistence";
  const auth_crypto_progress_t invalid_progress = {0};
  assert(auth_vault_open_with_progress(password, true, &invalid_progress, &v) == ESP_ERR_INVALID_ARG && !v && leases == 0);
  mounted = false;
  assert(auth_vault_open(password, true, &v) != ESP_OK && v == NULL && leases == 0);
  mounted = true;
  for (unsigned i = 1; i <= 3; ++i) {
    allocations = 0; fail_allocation = i;
    assert(auth_vault_open(password, true, &v) != ESP_OK && v == NULL && leases == 0);
  }
  fail_allocation = 0;
  const auth_crypto_progress_t progress = {.checkpoint = checkpoint, .context = &checkpoint_calls};
  mac_calls = checkpoint_calls = 0; cancel_checkpoint = 2;
  assert(auth_vault_open_with_progress(password, true, &progress, &v) == ESP_ERR_INVALID_STATE && !v && leases == 0);
  assert(access(AUTH_VAULT_DIRECTORY "/vault0.bin", F_OK) != 0);
  assert(access(AUTH_VAULT_DIRECTORY "/vault1.bin", F_OK) != 0);
  cancel_checkpoint = 0;
  assert(auth_vault_open(password, true, &v) == ESP_OK && leases == 1);
  auth_accounts_entry_t entry;
  assert(auth_accounts_previous(v, 0, &entry) == ESP_ERR_NOT_FOUND && entry.id == 0);
  assert(auth_accounts_previous(v, 0, NULL) == ESP_ERR_INVALID_ARG);
  assert(auth_accounts_previous(NULL, 0, &entry) == ESP_ERR_INVALID_ARG);
  assert(auth_accounts_previous(v, AUTH_VAULT_RECORD_COUNT + 1, &entry) == ESP_ERR_INVALID_ARG && entry.id == 0);
  uint32_t totp, hotp;
  assert(auth_accounts_add(v, "otpauth://totp/alice?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ&digits=8", &totp) == ESP_OK);
  assert(auth_accounts_add(v, "otpauth://hotp/bob?secret=GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ&counter=0", &hotp) == ESP_OK);
  unsigned writes_before = writes;
  uint32_t rejected = UINT32_MAX;
  assert(auth_accounts_add(v, INVALID_DEMO_URI, &rejected) == ESP_ERR_INVALID_ARG);
  assert(rejected == 0 && writes == writes_before);
  assert(auth_accounts_next(v, 0, &entry) == ESP_OK && entry.id == totp);
  assert(auth_accounts_next(v, totp, &entry) == ESP_OK && entry.id == hotp);
  assert(auth_accounts_next(v, hotp, &entry) == ESP_ERR_NOT_FOUND);
  char code[AUTH_OTP_CODE_SIZE]; uint32_t remaining;
  assert(auth_accounts_code(v, totp, 59, false, false, code, &remaining) != ESP_OK && code[0] == 0);
  assert(auth_accounts_code(v, totp, 59, true, false, code, &remaining) == ESP_OK);
  assert(strcmp(code, "94287082") == 0 && remaining == 1);
  assert(auth_accounts_code(v, hotp, 0, false, false, code, &remaining) != ESP_OK);
  assert(auth_accounts_code(v, hotp, 0, false, true, code, &remaining) == ESP_OK);
  assert(strcmp(code, "755224") == 0);
  auth_vault_close(v); v = NULL;
  assert(leases == 0);
  mac_calls = checkpoint_calls = 0; cancel_checkpoint = 2;
  assert(auth_vault_open_with_progress(password, false, &progress, &v) == ESP_ERR_INVALID_STATE && !v && leases == 0);
  cancel_checkpoint = 0;
  assert(auth_vault_open("wrong password", false, &v) != ESP_OK && v == NULL && leases == 0);
  assert(auth_vault_open(password, true, &v) != ESP_OK && v == NULL && leases == 0);
  assert(auth_vault_open(password, false, &v) == ESP_OK);
  assert(auth_accounts_code(v, hotp, 0, false, true, code, &remaining) == ESP_OK);
  assert(strcmp(code, "287082") == 0);
  assert(auth_accounts_next(v, 0, &entry) == ESP_OK && entry.id == totp && strcmp(entry.label, "alice") == 0);
  assert(auth_accounts_next(v, totp, &entry) == ESP_OK && entry.id == hotp);
  assert(auth_accounts_next(v, hotp, &entry) == ESP_ERR_NOT_FOUND);
  assert(auth_accounts_previous(v, 0, &entry) == ESP_OK && entry.id == hotp);
  assert(auth_accounts_previous(v, hotp, &entry) == ESP_OK && entry.id == totp);
  assert(auth_accounts_previous(v, totp, &entry) == ESP_ERR_NOT_FOUND && entry.id == 0);
  assert(auth_vault_clear_fido(v) == ESP_OK);
  assert(auth_accounts_next(v, 0, &entry) == ESP_OK && entry.id == totp);
  fail_write = true;
  assert(auth_accounts_code(v, hotp, 0, false, true, code, &remaining) != ESP_OK && code[0] == 0);
  assert(auth_accounts_next(v, 0, &entry) != ESP_OK);
  assert(auth_accounts_previous(v, 0, &entry) != ESP_OK && entry.id == 0);
  auth_vault_close(v); fail_write = false;
  assert(auth_vault_open(password, false, &v) == ESP_OK);
  assert(auth_accounts_code(v, hotp, 0, false, true, code, &remaining) == ESP_OK);
  assert(strcmp(code, "359152") == 0);
  assert(auth_accounts_delete(v, totp) == ESP_OK);
  assert(auth_accounts_previous(v, 0, &entry) == ESP_OK && entry.id == hotp);
  assert(auth_accounts_previous(v, hotp, &entry) == ESP_ERR_NOT_FOUND && entry.id == 0);
  assert(auth_accounts_code(v, totp, 59, true, false, code, &remaining) != ESP_OK && code[0] == 0);
  auth_vault_close(v);
  FILE *file = fopen(AUTH_VAULT_DIRECTORY "/vault0.bin.tmp", "wb");
  assert(file && fwrite("partial", 1, 7, file) == 7 && fclose(file) == 0);
  assert(auth_vault_open(password, false, &v) == ESP_OK);
  auth_vault_close(v);
  file = fopen(AUTH_VAULT_DIRECTORY "/vault0.bin", "r+b");
  assert(file && fseek(file, 64, SEEK_SET) == 0);
  int byte = fgetc(file); assert(byte != EOF && fseek(file, 64, SEEK_SET) == 0);
  assert(fputc(byte ^ 1, file) != EOF && fclose(file) == 0);
  assert(auth_vault_open(password, false, &v) != ESP_OK && v == NULL && leases == 0);
}

static auth_fido_presence_t presence = AUTH_FIDO_ALLOW;
static auth_fido_presence_t user_presence(void *ctx) { (void)ctx; return presence; }
static void keepalive(void *ctx, uint8_t status) { (void)ctx; (void)status; }
static uint32_t now(void *ctx) { (void)ctx; return 100; }
static void copy_file(const char *source,const char *destination);
static void fido_server(bool is_create) {
  const char *password = "interop fixture passphrase";
  auth_vault_t *vault = NULL;
  auth_fido_t *fido = NULL;
  auth_fido_hooks_t hooks = {.presence=user_presence, .keepalive=keepalive, .now=now};
  assert(auth_vault_open(password, is_create, &vault) == ESP_OK);
  assert(auth_fido_open(vault, &hooks, &fido) == ESP_OK);
  char line[AUTH_FIDO_MESSAGE_MAX * 2 + 16];
  uint8_t request[AUTH_FIDO_MESSAGE_MAX], response[AUTH_FIDO_MESSAGE_MAX + 1];
  while (fgets(line, sizeof(line), stdin) != NULL) {
    if (strcmp(line, "backup-rekey\n") == 0 || strcmp(line, "restore-backup\n") == 0) {
      auth_fido_close(fido); fido=NULL;
      if (line[0]=='b') {
        assert(auth_vault_backup(vault,"interop")==ESP_OK);
        password="replacement fixture passphrase";
        assert(auth_vault_change_password(vault,password,NULL)==ESP_OK);
        auth_vault_close(vault);
      } else {
        assert(auth_vault_erase(vault)==ESP_OK);auth_vault_close(vault);
        assert(mkdir(AUTH_VAULT_DIRECTORY,0700)==0);
        copy_file(AUTH_VAULT_BACKUP_DIRECTORY "/interop.bin",AUTH_VAULT_DIRECTORY "/vault0.bin");
        password="interop fixture passphrase";
      }
      assert(auth_vault_open(password,false,&vault)==ESP_OK);
      assert(auth_fido_open(vault,&hooks,&fido)==ESP_OK);
      puts("OK");fflush(stdout);continue;
    }
    if (strcmp(line, "reopen\n") == 0) {
      auth_fido_close(fido); auth_vault_close(vault);
      assert(auth_vault_open(password, false, &vault) == ESP_OK);
      assert(auth_fido_open(vault, &hooks, &fido) == ESP_OK);
      puts("OK"); fflush(stdout); continue;
    }
    if (strcmp(line, "deny\n") == 0 || strcmp(line, "allow\n") == 0 || strcmp(line, "cancel\n") == 0) {
      presence = line[0] == 'd' ? AUTH_FIDO_DENY : line[0] == 'c' ? AUTH_FIDO_CANCEL : AUTH_FIDO_ALLOW;
      puts("OK"); fflush(stdout); continue;
    }
    if (strcmp(line, "fail-write\n") == 0) {
      fail_write = true; puts("OK"); fflush(stdout); continue;
    }
    size_t size = strcspn(line, "\n");
    assert(size % 2 == 0 && size / 2 <= sizeof(request));
    for (size_t i = 0; i < size / 2; ++i) {
      unsigned byte; assert(sscanf(line + i * 2, "%2x", &byte) == 1); request[i] = byte;
    }
    size_t written = 0;
    esp_err_t result = auth_fido_request(fido, request, size / 2, response, sizeof(response), &written);
    if (result != ESP_OK)
      puts("FAIL");
    else {
      for (size_t i = 0; i < written; ++i) printf("%02x", response[i]);
      putchar('\n');
    }
    fflush(stdout);
  }
  auth_fido_close(fido); auth_vault_close(vault);
  assert(leases == 0);
}

#include "authenticator_vault_maintenance_test.c"

int main(int argc, char **argv) {
  assert(psa_crypto_init() == PSA_SUCCESS);
  if (argc == 2 && strcmp(argv[1], "otp") == 0) { otp_server(); return 0; }
  if (argc > 1) { fido_server(argc < 3 || strcmp(argv[2], "existing") != 0); return 0; }
  derived_key_cases(); otp_vectors(); uri_cases(); vault_cases(); maintenance_cases();
  puts("PASS: real PSA RFC4226/6238, bounded URI, encrypted SD reload, checked HOTP counter, time gate, allocation/write failures and corruption refusal");
  return 0;
}
