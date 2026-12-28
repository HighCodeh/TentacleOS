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

#include "console_editor.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_console.h"
#include "esp_log.h"
#include "linenoise/linenoise.h"

#include "cmd_rfid_native.h"

void highboy_linenoise_set_interrupt(bool (*callback)(void));

static const char *TAG = "CONSOLE_EDITOR";
#define LINE_CAPACITY      512
#define COMPLETION_LIMIT   32
#define ENTRY_LIMIT        256
#define HINT_COLOR         90
#define RFID_FOLDER_PREFIX "rfid folder "

typedef struct {
  const char *prefix;
  const char *words;
} console_editor_options_t;
static const console_editor_options_t OPTIONS[] = {
    {"c5 ",
     "status diagnostics ping linktest spiclock info sync wait reboot boot ota rom passthrough "
     "release"},
    {"c5 spiclock ", "2 4 10"},
    {"c5 diagnostics ", "clear"},
    {"battery ", "regs profiles profile charge turbo"},
    {"battery charge ", "on off"},
    {"battery turbo ", "on off"},
    {"battery profile ", "generic_2450 generic_2000 knlypow_604858"},
    {"wifi ", "scan connect ap config region spam deauth sniff probe clients target"},
    {"wifi region ", "list 01 BR US PT JP"},
    {"hostlink ", "psk regen status ble"},
    {"hostlink ble ", "on off"},
    {"led ", "status color clear blink signal"},
    {"sd ", "status toexfat"},
    {"rfid ",
     "catalog name scan job stop emulate write save load files file_info browse locate prepare "
     "folder delete rename edit info layout config signal detect tune adjust timer status bench "
     "selftest search field sweep raw raw_list raw_locate raw_analyze raw_rename raw_delete read "
     "watch listen modtest mkdir move on off favorites pin unpin fav_up fav_down"},
    {RFID_FOLDER_PREFIX,
     "browse locate load save edit rename delete file_info raw_list raw_locate raw_analyze "
     "raw_rename raw_delete move pin unpin fav_up fav_down"},
    {"rfid catalog ", "labels"},
    {"rfid timer ", "ticks"},
    {"rfid name ", "date date-first words words-first"},
    {"rfid scan ", "auto ask psk normal indala"},
    {"rfid read ", "normal ask indala psk"},
    {"rfid signal ", "ask psk"},
    {"rfid config ", "em4305"},
    {"rfid write ", "t5577 em4305"},
    {"ir ", "rx send flash"},
    {"ir flash ", "on off"},
    {"badusb ", "run type layout stop status"},
    {"auth ",
     "vault status create unlock lock next previous add code hotp delete passkey password backup "
     "erase help"},
    {"auth passkey ", "start stop"},
    {"quartermaster ",
     "help open status start stop pause resume quiet gps alerts devices logs upload keys theme "
     "lora sdr node"},
    {"quartermaster quiet ", "on off"},
    {"quartermaster gps ", "next"},
    {"quartermaster upload ", "status start cancel"},
    {"quartermaster upload start ", "wigle wdgwars wardrift"},
    {"quartermaster keys ", "status set remove"},
    {"quartermaster keys set ", "wigle-name wigle-token wdgwars wardrift"},
    {"quartermaster keys remove ", "wigle-name wigle-token wdgwars wardrift"},
    {"quartermaster theme ", "system dark light bwm wdgwars"},
    {"quartermaster lora ", "status start stop preset packet"},
    {"quartermaster sdr ", "status start stop mode preset down up step gain aircraft"},
    {"quartermaster node ", "status start pair stop"},
    {"quartermaster node start ", "jcmk biscuit"},
    {"p4 ", "boot"}};

// Keep the folder as typed. Only complete an action after a complete path argument.
static const char *folder_action_start(const char *path) {
  path += strspn(path, " ");
  bool is_quoted = *path == '"';
  if (is_quoted)
    ++path;
  const char *end = path + strcspn(path, is_quoted ? "\"\\" : " \"\\");
  if (end == path || (is_quoted && *end != '"'))
    return NULL;
  if (is_quoted)
    ++end;
  if (*end != ' ')
    return NULL;
  return end + strspn(end, " ");
}

static void add_words(const char *line, linenoiseCompletions *out) {
  if (strnlen(line, LINE_CAPACITY) >= LINE_CAPACITY)
    return;
  char candidate[LINE_CAPACITY];
  for (size_t i = 0; i < sizeof(OPTIONS) / sizeof(OPTIONS[0]); ++i) {
    size_t prefix = strlen(OPTIONS[i].prefix);
    if (strncmp(line, OPTIONS[i].prefix, prefix) != 0)
      continue;
    const char *partial = line + prefix;
    if (strcmp(OPTIONS[i].prefix, RFID_FOLDER_PREFIX) == 0) {
      partial = folder_action_start(partial);
      if (!partial)
        continue;
      prefix = (size_t)(partial - line);
    }
    if (strchr(partial, ' ') != NULL)
      continue;
    const char *word = OPTIONS[i].words;
    while (*word != 0 && out->len < COMPLETION_LIMIT) {
      size_t length = strcspn(word, " ");
      if (strlen(partial) <= length && strncmp(word, partial, strlen(partial)) == 0) {
        int n = snprintf(
            candidate, sizeof(candidate), "%.*s%.*s", (int)prefix, line, (int)length, word);
        if (n > 0 && (size_t)n < sizeof(candidate))
          linenoiseAddCompletion(out, candidate);
      }
      word += length;
      if (*word == ' ')
        ++word;
    }
  }
}

static void add_paths(const char *line, linenoiseCompletions *out) {
  const char *token = strchr(line, ' ');
  if (token == NULL)
    return;
  size_t command = token - line;
  if (!((command == 2 && (!strncmp(line, "ls", command) || !strncmp(line, "cd", command))) ||
        (command == 3 && !strncmp(line, "cat", command)) ||
        (command == 6 && !strncmp(line, "apprun", command))))
    return;
  while (*token == ' ')
    ++token;
  /* Quoted paths and options stay with the command parser. */
  if (strpbrk(token, "\"\\ ") != NULL || *token == '-')
    return;
  const char *slash = strrchr(token, '/');
  size_t directory_length = slash ? (size_t)(slash - token + 1) : 0;
  char directory[LINE_CAPACITY], candidate[LINE_CAPACITY], full[LINE_CAPACITY];
  int n = snprintf(directory,
                   sizeof(directory),
                   "%s%s%.*s",
                   *token == '/' ? "" : console_editor_cwd(),
                   *token == '/' ? "" : "/",
                   (int)directory_length,
                   token);
  if (n < 0 || (size_t)n >= sizeof(directory))
    return;
  DIR *dir = opendir(directory);
  if (dir == NULL)
    return;
  const char *partial = token + directory_length;
  struct dirent *entry;
  unsigned visited = 0;
  while (out->len < COMPLETION_LIMIT && visited++ < ENTRY_LIMIT && (entry = readdir(dir)) != NULL) {
    if (entry->d_name[0] == '.' || strncmp(entry->d_name, partial, strlen(partial)) != 0 ||
        strpbrk(entry->d_name, " \"\\\r\n\t") != NULL)
      continue;
    n = snprintf(full, sizeof(full), "%s%s", directory, entry->d_name);
    struct stat st;
    if (n < 0 || (size_t)n >= sizeof(full) || stat(full, &st) != 0)
      continue;
    if (command == 2 && !strncmp(line, "cd", command) && !S_ISDIR(st.st_mode))
      continue;
    n = snprintf(candidate,
                 sizeof(candidate),
                 "%.*s%.*s%s%s",
                 (int)(token - line),
                 line,
                 (int)directory_length,
                 token,
                 entry->d_name,
                 S_ISDIR(st.st_mode) ? "/" : "");
    if (n > 0 && (size_t)n < sizeof(candidate))
      linenoiseAddCompletion(out, candidate);
  }
  closedir(dir);
}

static void complete(const char *line, linenoiseCompletions *out) {
  if (strchr(line, ' ') == NULL)
    esp_console_get_completion(line, out);
  else {
    add_words(line, out);
    add_paths(line, out);
  }
}

static char *hint(const char *line, int *color, int *bold) {
  static char suffix[LINE_CAPACITY];
  linenoiseCompletions options = {0};
  /* Avoid directory I/O on every keystroke; paths are expanded only by Tab. */
  if (*line != 0) {
    if (strchr(line, ' ') == NULL)
      esp_console_get_completion(line, &options);
    else
      add_words(line, &options);
  }
  suffix[0] = 0;
  if (options.len == 1 && strlen(options.cvec[0]) > strlen(line))
    snprintf(suffix, sizeof(suffix), "%s", options.cvec[0] + strlen(line));
  for (size_t i = 0; i < options.len; ++i)
    free(options.cvec[i]);
  free(options.cvec);
  *color = HINT_COLOR;
  *bold = 0;
  if (suffix[0] != 0)
    return suffix;
  const char *usage = esp_console_get_hint(line, color, bold);
  *color = HINT_COLOR;
  *bold = 0;
  if (usage == NULL)
    return NULL;
  snprintf(suffix, sizeof(suffix), "%s", usage);
  return suffix;
}

void console_editor_init(void) {
  linenoiseSetCompletionCallback(complete);
  linenoiseSetHintsCallback(hint);
  highboy_linenoise_set_interrupt(cmd_rfid_native_interrupt);
  ESP_LOGD(TAG, "Completion and hints ready");
}
