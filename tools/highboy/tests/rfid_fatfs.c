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
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ram_disk.h"
#include "fat_vfs.h"
#include "rfid_file.h"
#include "rfid_favorites.h"

#define DRIVE "0:"
#define WORK_SIZE 4096U
#define FAT16_CLUSTER_SECTORS 4U
#define FILLER DRIVE "/fill.bin"
#define INITIAL_FILE RFID_FILE_DIRECTORY "/Original.rfid"

static FATFS s_volume;
static FIL s_file;
static FF_DIR s_directory;
static bool s_has_conflict;
static bool s_has_folders;
static bool s_has_archive;
static bool s_archive_card;
static bool s_archive_pages;
static bool s_is_empty_card;
static unsigned s_root_creations;
#define BOX_FOLDER RFID_FILE_DIRECTORY "/Box"
#define LEAF_FOLDER BOX_FOLDER "/QQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQQ"
#define ACCENT_FOLDER RFID_FILE_DIRECTORY "/Caf\x82"
#define RAW_SAMPLE ACCENT_FOLDER "/Bench.psk.raw"
#define ARCHIVE_ORIGINAL ACCENT_FOLDER "/Old.RFID"
#define ARCHIVE_MOVED BOX_FOLDER "/Historical.rfid"
#define IMPORT_FOLDER RFID_FILE_ARCHIVE_DIRECTORY "/Caf\x82"
#define IMPORT_FILE IMPORT_FOLDER "/Hist\xA2rico.RFID"
#define IMPORT_RAW RFID_FILE_ARCHIVE_DIRECTORY "/Sample.ask.RAW"
#define IMPORT_PSK RFID_FILE_ARCHIVE_DIRECTORY "/Sample.PsK.raw"
#define IMPORT_ASSETS IMPORT_FOLDER "/ASSETS"
#define IMPORT_SKIP IMPORT_ASSETS "/Ignored.rfid"
#define LIBRARY_RAW RFID_FILE_DIRECTORY "/Sample.ask.RAW"
#define LIBRARY_RECORD ACCENT_FOLDER "/Hist\xA2rico.RFID"
#define ARCHIVE_PAGE_FILES 103U

static const uint8_t s_sample[] = {0x52,0x49,0x46,0x4c,1,0,0,0,0,0x24,0x74,0x47,0,0,0x80,0x3e,
                                    0,8,0,0,4,0,0,0,1,4,2,8};

static const char s_archive[] = "Filetype: Flipper RFID key\r\nVersion: 1\r\n"
                                "# Preserve this comment\r\nKey type: I40134\r\nData: 00 00 00\r\n";

void rfid_fatfs_remount(void) {
  assert(!s_file.obj.fs && !s_directory.obj.fs);
  assert(f_mount(NULL, DRIVE, 0) == FR_OK);
  memset(&s_volume, 0, sizeof(s_volume));
  assert(f_mount(&s_volume, DRIVE, 1) == FR_OK);
}

static void fill_volume(void) {
  static const char RECORD[] =
      "Filetype: Flipper RFID key\nVersion: 1\nKey type: EM4100\nData: 00 00 00 00 00\n";
  UINT written;
  assert(f_mkdir(RFID_FILE_DIRECTORY) == FR_OK);
  assert(f_open(&s_file, INITIAL_FILE, FA_CREATE_NEW | FA_WRITE) == FR_OK);
  assert(f_write(&s_file, RECORD, sizeof(RECORD) - 1, &written) == FR_OK);
  assert(written == sizeof(RECORD) - 1 && f_close(&s_file) == FR_OK);
  assert(f_open(&s_file, FILLER, FA_CREATE_NEW | FA_WRITE) == FR_OK);
  DWORD clusters;
  FATFS *volume;
  assert(f_getfree(DRIVE, &clusters, &volume) == FR_OK && clusters);
  FSIZE_t remaining = (FSIZE_t)clusters * volume->csize * SECTOR_BYTES;
  assert(f_lseek(&s_file, remaining) == FR_OK && f_tell(&s_file) == remaining);
  assert(f_close(&s_file) == FR_OK);
  rfid_fatfs_remount();
  assert(f_getfree(DRIVE, &clusters, &volume) == FR_OK && !clusters);
}

static void archive_long_names(bool create) {
  const char *folders[] = {RFID_FILE_ARCHIVE_DIRECTORY "/Wide", RFID_FILE_ARCHIVE_DIRECTORY "/Over"};
  const size_t limit = UINT8_MAX / (sizeof("─") - 1U);
  for (size_t i = 0; i < sizeof(folders) / sizeof(*folders); i++) {
    char path[sizeof(RFID_FILE_ARCHIVE_DIRECTORY "/Wide/") + UINT8_MAX];
    size_t offset = strlen(folders[i]) + 1U;
    assert(snprintf(path, sizeof(path), "%s/", folders[i]) == (int)offset);
    memset(path + offset, 0xC4, limit + i); // CP437 horizontal line takes three UTF-8 bytes.
    path[offset + limit + i] = '\0';
    if (create) {
      assert(f_mkdir(folders[i]) == FR_OK);
      assert(f_open(&s_file, path, FA_CREATE_NEW | FA_WRITE) == FR_OK);
      assert(f_close(&s_file) == FR_OK);
    } else {
      assert(f_unlink(path) == FR_OK && f_unlink(folders[i]) == FR_OK);
    }
  }
}

static void prepare_archive_pages(void) {
  archive_long_names(true);
  assert(f_mkdir(RFID_FILE_DIRECTORY) == FR_OK && f_mkdir(ACCENT_FOLDER) == FR_OK);
  assert(f_mkdir(IMPORT_ASSETS) == FR_OK);
  const char *empty[] = {IMPORT_SKIP, LIBRARY_RAW, LIBRARY_RECORD};
  for (size_t i = 0; i < sizeof(empty) / sizeof(*empty); i++) {
    assert(f_open(&s_file, empty[i], FA_CREATE_NEW | FA_WRITE) == FR_OK);
    assert(f_close(&s_file) == FR_OK);
  }
  // The on-disk order must not accidentally match the search order.
  for (unsigned i = ARCHIVE_PAGE_FILES; i > 0; --i) {
    char path[sizeof(RFID_FILE_ARCHIVE_DIRECTORY "/Card000.rfid")];
    assert(snprintf(path, sizeof(path), RFID_FILE_ARCHIVE_DIRECTORY "/Card%03u.rfid", i - 1U) ==
           (int)sizeof(path) - 1);
    assert(f_open(&s_file, path, FA_CREATE_NEW | FA_WRITE) == FR_OK);
    assert(f_close(&s_file) == FR_OK);
  }
}

static void verify_archive_pages(void) {
  archive_long_names(false);
  FILINFO info;
  const char *empty[] = {IMPORT_SKIP, LIBRARY_RAW, LIBRARY_RECORD};
  for (size_t i = 0; i < sizeof(empty) / sizeof(*empty); i++) {
    assert(f_stat(empty[i], &info) == FR_OK && !info.fsize);
    assert(f_unlink(empty[i]) == FR_OK);
  }
  for (unsigned i = 0; i < ARCHIVE_PAGE_FILES; ++i) {
    char path[sizeof(RFID_FILE_ARCHIVE_DIRECTORY "/Card000.rfid")];
    assert(snprintf(path, sizeof(path), RFID_FILE_ARCHIVE_DIRECTORY "/Card%03u.rfid", i) ==
           (int)sizeof(path) - 1);
    assert(f_stat(path, &info) == FR_OK && !info.fsize);
    assert(f_unlink(path) == FR_OK);
  }
  assert(f_unlink(IMPORT_ASSETS) == FR_OK && f_unlink(ACCENT_FOLDER) == FR_OK);
  assert(f_unlink(RFID_FILE_DIRECTORY) == FR_OK);
}

void rfid_fatfs_start(const char *format, const char *scenario) {
  assert(FF_CODE_PAGE == 437 && FF_LFN_UNICODE == 0 && FF_USE_DYN_BUFFER);
  s_disk = calloc(SECTOR_COUNT, SECTOR_BYTES);
  assert(s_disk);
  BYTE work[WORK_SIZE];
  bool is_fat16 = !strcmp(format, "fat16");
  bool is_fat32 = !strcmp(format, "fat32");
  assert(is_fat16 || is_fat32 || !strcmp(format, "exfat"));
  MKFS_PARM options = {.fmt = is_fat16 ? FM_FAT : is_fat32 ? FM_FAT32 : FM_EXFAT,
                       .n_fat = 1, .au_size = is_fat16 ? FAT16_CLUSTER_SECTORS * SECTOR_BYTES : SECTOR_BYTES};
  assert(f_mkfs(DRIVE, &options, work, sizeof(work)) == FR_OK);
  assert(f_mount(&s_volume, DRIVE, 1) == FR_OK);
  assert(s_volume.fs_type == (is_fat16 ? FS_FAT16 : is_fat32 ? FS_FAT32 : FS_EXFAT));
  s_has_conflict = !strcmp(scenario, "conflict");
  if (s_has_conflict) {
    assert(f_open(&s_file, RFID_FILE_DIRECTORY, FA_CREATE_NEW | FA_WRITE) == FR_OK);
    assert(f_close(&s_file) == FR_OK);
    rfid_fatfs_remount();
  } else if (!strcmp(scenario, "empty")) {
    s_is_empty_card = true;
    FILINFO info;
    assert(f_stat(RFID_FILE_DIRECTORY, &info) == FR_NO_FILE);
  } else if (!strcmp(scenario, "full")) {
    fill_volume();
  } else if (!strcmp(scenario, "archive") || !strcmp(scenario, "archive-pages")) {
    s_archive_card = true;
    s_archive_pages = !strcmp(scenario, "archive-pages");
    UINT written;
    assert(f_mkdir(RFID_FILE_ARCHIVE_DIRECTORY) == FR_OK && f_mkdir(IMPORT_FOLDER) == FR_OK);
    assert(f_open(&s_file, IMPORT_FILE, FA_CREATE_NEW | FA_WRITE) == FR_OK);
    assert(f_write(&s_file, s_archive, sizeof(s_archive) - 1U, &written) == FR_OK);
    assert(written == sizeof(s_archive) - 1U && f_close(&s_file) == FR_OK);
    assert(f_open(&s_file, IMPORT_RAW, FA_CREATE_NEW | FA_WRITE) == FR_OK);
    assert(f_write(&s_file, s_sample, sizeof(s_sample), &written) == FR_OK);
    assert(written == sizeof(s_sample) && f_close(&s_file) == FR_OK);
    if (s_archive_pages) {
      prepare_archive_pages();
    } else {
      assert(f_open(&s_file, IMPORT_PSK, FA_CREATE_NEW | FA_WRITE) == FR_OK);
      for (unsigned i = 0; i < 2; i++) {
        size_t offset = i ? RFID_FILE_RAW_HEADER_SIZE : 0;
        assert(f_write(&s_file, s_sample + offset, sizeof(s_sample) - offset, &written) == FR_OK);
        assert(written == sizeof(s_sample) - offset);
      }
      assert(f_close(&s_file) == FR_OK);
    }
    rfid_fatfs_remount();
  } else if (!strcmp(scenario, "historical")) {
    s_has_archive = true;
    UINT written;
    assert(f_mkdir(RFID_FILE_DIRECTORY) == FR_OK && f_mkdir(ACCENT_FOLDER) == FR_OK);
    assert(f_mkdir(BOX_FOLDER) == FR_OK);
    assert(f_open(&s_file, ARCHIVE_ORIGINAL, FA_CREATE_NEW | FA_WRITE) == FR_OK);
    assert(f_write(&s_file, s_archive, sizeof(s_archive) - 1U, &written) == FR_OK);
    assert(written == sizeof(s_archive) - 1U && f_close(&s_file) == FR_OK);
    rfid_fatfs_remount();
  } else {
    assert(!strcmp(scenario, "library"));
    s_has_folders = true;
    assert(f_mkdir(RFID_FILE_DIRECTORY) == FR_OK && f_mkdir(BOX_FOLDER) == FR_OK);
    assert(f_mkdir(LEAF_FOLDER) == FR_OK && f_mkdir(ACCENT_FOLDER) == FR_OK);
    UINT written;
    assert(f_open(&s_file, RAW_SAMPLE, FA_CREATE_NEW | FA_WRITE) == FR_OK);
    assert(f_write(&s_file,s_sample,sizeof(s_sample),&written)==FR_OK&&written==sizeof(s_sample));
    assert(f_close(&s_file)==FR_OK);
    rfid_fatfs_remount();
  }
}

void rfid_fatfs_finish(void) {
  assert(s_root_creations == (unsigned)s_is_empty_card);
  FILINFO info;
  if (s_archive_card) {
    UINT count;
    uint8_t actual[sizeof(s_archive)] = {0};
    if (s_archive_pages) {
      verify_archive_pages();
    } else {
      assert(f_open(&s_file, IMPORT_PSK, FA_READ) == FR_OK);
      assert(f_read(&s_file, actual, sizeof(actual), &count) == FR_OK);
      assert(count == 2U * sizeof(s_sample) - RFID_FILE_RAW_HEADER_SIZE);
      assert(!memcmp(actual, s_sample, sizeof(s_sample)));
      assert(!memcmp(actual + sizeof(s_sample), s_sample + RFID_FILE_RAW_HEADER_SIZE,
                     sizeof(s_sample) - RFID_FILE_RAW_HEADER_SIZE));
      assert(f_close(&s_file) == FR_OK && f_unlink(IMPORT_PSK) == FR_OK);
      memset(actual, 0, sizeof(actual));
    }
    assert(f_stat(RFID_FILE_DIRECTORY, &info) == FR_NO_FILE);
    assert(f_open(&s_file, IMPORT_FILE, FA_READ) == FR_OK);
    assert(f_read(&s_file, actual, sizeof(actual), &count) == FR_OK);
    assert(count == sizeof(s_archive) - 1U && !memcmp(actual, s_archive, sizeof(actual)));
    assert(f_close(&s_file) == FR_OK && f_unlink(IMPORT_FILE) == FR_OK);
    assert(f_open(&s_file, IMPORT_RAW, FA_READ) == FR_OK);
    assert(f_read(&s_file, actual, sizeof(actual), &count) == FR_OK);
    assert(count == sizeof(s_sample) && !memcmp(actual, s_sample, sizeof(s_sample)));
    assert(f_close(&s_file) == FR_OK && f_unlink(IMPORT_RAW) == FR_OK);
    assert(f_unlink(IMPORT_FOLDER) == FR_OK && f_unlink(RFID_FILE_ARCHIVE_DIRECTORY) == FR_OK);
  } else {
    assert(f_stat(RFID_FILE_DIRECTORY, &info) == FR_OK);
    assert(!!(info.fattrib & AM_DIR) == !s_has_conflict);
  }
  if (s_has_archive) {
    char actual[sizeof(s_archive)] = {0};
    UINT count;
    assert(f_stat(ARCHIVE_ORIGINAL, &info) == FR_NO_FILE);
    assert(f_open(&s_file, ARCHIVE_MOVED, FA_READ) == FR_OK);
    assert(f_read(&s_file, actual, sizeof(actual), &count) == FR_OK);
    assert(count == sizeof(s_archive) - 1U && !memcmp(actual, s_archive, sizeof(actual)));
    assert(f_close(&s_file) == FR_OK && f_unlink(ARCHIVE_MOVED) == FR_OK);
    assert(f_unlink(RFID_FILE_DIRECTORY "/.favorites") == FR_OK);
    assert(f_unlink(ACCENT_FOLDER) == FR_OK && f_unlink(BOX_FOLDER) == FR_OK);
  }
  // Removing an empty directory also checks that edits left no temporary files behind.
  if (s_has_folders) {
    assert(f_unlink(RFID_FILE_DIRECTORY "/.favorites")==FR_OK);
    assert(f_stat(RAW_SAMPLE, &info)==FR_NO_FILE);
    assert(f_unlink(BOX_FOLDER "/Items")==FR_OK);
    assert(f_unlink(LEAF_FOLDER) == FR_OK && f_unlink(BOX_FOLDER) == FR_OK);
    assert(f_unlink(ACCENT_FOLDER) == FR_OK);
  }
  if (!s_archive_card) assert(f_unlink(RFID_FILE_DIRECTORY) == FR_OK);
  assert(f_mount(NULL, DRIVE, 0) == FR_OK);
  free(s_disk);
}

int storage_mkdir_recursive(const char *path) {
  assert(!strcmp(path, RFID_FILE_DIRECTORY));
  FRESULT result = f_mkdir(path);
  if (result == FR_OK) s_root_creations++;
  FILINFO info;
  if (result == FR_EXIST && f_stat(path, &info) == FR_OK && (info.fattrib & AM_DIR)) {
    return ESP_OK;
  }
  return result == FR_OK ? ESP_OK : ESP_FAIL;
}

// Single-worker POSIX/stdio boundary. FatFS performs all name lookup, I/O and persistence.
static int convert_result(FRESULT result) {
  if (result == FR_OK) return 0;
  errno = fresult_to_errno(result);
  return -1;
}

static int disk_stat(const char *path, struct stat *out) {
  FILINFO info;
  if (convert_result(f_stat(path, &info))) return -1;
  out->st_mode = (info.fattrib & AM_DIR) ? S_IFDIR : S_IFREG;
  out->st_size = (off_t)info.fsize;
  return 0;
}

static FF_DIR *open_directory(const char *path) {
  assert(!s_directory.obj.fs);
  return convert_result(f_opendir(&s_directory, path)) == 0 ? &s_directory : NULL;
}

static struct dirent *next_entry(FF_DIR *directory) {
  static struct dirent entry;
  FILINFO info;
  if (convert_result(f_readdir(directory, &info)) || !info.fname[0]) return NULL;
  assert(strlen(info.fname) < sizeof(entry.d_name));
  strcpy(entry.d_name, info.fname);
  entry.d_type = info.fattrib & AM_DIR ? DT_DIR : DT_REG;
  return &entry;
}

static int disk_open(const char *path, int flags) {
  assert(!s_file.obj.fs);
  return convert_result(f_open(&s_file, path, fat_mode_conv(flags)));
}

static ssize_t disk_write_record(int fd, const void *data, size_t length) {
  assert(fd == 0 && length < RFID_FAVORITES_BUFFER_SIZE);
  UINT written;
  if (convert_result(f_write(&s_file, data, length, &written))) return -1;
  return written;
}

static size_t disk_read_record(void *data, size_t size, size_t count, FIL *file) {
  assert(size == 1 && count <= RFID_FAVORITES_BUFFER_SIZE);
  UINT read_count;
  if (convert_result(f_read(file, data, count, &read_count))) return 0;
  return read_count;
}

static int disk_get_byte(FIL *file) {
  BYTE value = 0;
  UINT read_count = 0;
  if (convert_result(f_read(file, &value, 1, &read_count))) return EOF;
  return read_count ? value : EOF;
}

#define stat(...) disk_stat(__VA_ARGS__)
#define lstat(...) disk_stat(__VA_ARGS__)
#define DIR FF_DIR
#define opendir(path) open_directory(path)
#define readdir(dir) next_entry(dir)
#define closedir(dir) convert_result(f_closedir(dir))
#define open(path, flags, mode) disk_open(path, flags)
#define write(fd, buf, len) disk_write_record(fd, buf, len)
#define fsync(fd) convert_result(f_sync(&s_file))
#define close(fd) convert_result(f_close(&s_file))
#define FILE FIL
#define fopen(path, mode) (disk_open(path, O_RDONLY) == 0 ? &s_file : NULL)
#define fread(...) disk_read_record(__VA_ARGS__)
#define fgetc(file) disk_get_byte(file)
#define ferror(file) f_error(file)
#define fclose(file) convert_result(f_close(file))
#define unlink(path) convert_result(f_unlink(path))
#define rename(src, dst) convert_result(f_rename(src, dst))
#define mkdir(path, mode) convert_result(f_mkdir(path))
#include "rfid_file.c"

// Exercise the real Files listing and stat path. Other operations have a separate POSIX fixture.
#define TAG s_files_tag
#define fseek(file, offset, origin) convert_result(f_lseek(file, offset))
#define fwrite(data, size, count, file) ((void)(data), abort(), (size_t)0)
#define remove(path) (abort(), -1)
#define rmdir(path) (abort(), -1)
#include "host_link_files.c"
