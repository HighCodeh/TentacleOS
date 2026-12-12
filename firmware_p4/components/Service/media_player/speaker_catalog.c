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

#include "speaker_catalog.h"

#include <stddef.h>

#define COUNT(a) ((uint16_t)(sizeof(a) / sizeof((a)[0])))

static const audio_note_t M_MARIO[] = {
    {659, 120},
    {0, 60},
    {659, 120},
    {0, 120},
    {659, 120},
    {0, 120},
    {523, 120},
    {659, 120},
    {0, 60},
    {784, 160},
    {0, 320},
    {392, 160},
};
static const audio_note_t M_TETRIS[] = {
    {659, 300}, {494, 150}, {523, 150}, {587, 300}, {523, 150}, {494, 150}, {440, 300},
    {440, 150}, {523, 150}, {659, 300}, {587, 150}, {523, 150}, {494, 420}, {523, 150},
    {587, 300}, {659, 300}, {523, 300}, {440, 360}, {0, 120},
};
static const audio_note_t M_ZELDA[] = {
    {784, 130},
    {740, 130},
    {622, 130},
    {440, 130},
    {415, 130},
    {659, 130},
    {831, 130},
    {1047, 440},
};
static const audio_note_t M_COIN[] = {{988, 90}, {1319, 520}};
static const audio_note_t M_POWERUP[] = {
    {523, 60},
    {659, 60},
    {784, 60},
    {1047, 60},
    {1319, 60},
    {1047, 60},
    {1175, 140},
};
static const audio_note_t M_LASER[] = {
    {2600, 40},
    {2100, 40},
    {1600, 40},
    {1100, 40},
    {700, 60},
    {400, 80},
};

static const audio_note_t M_ODE[] = {
    {659, 200},
    {659, 200},
    {698, 200},
    {784, 200},
    {784, 200},
    {698, 200},
    {659, 200},
    {587, 200},
    {523, 200},
    {523, 200},
    {587, 200},
    {659, 200},
    {659, 280},
    {587, 360},
};
static const audio_note_t M_ELISE[] = {
    {659, 160},
    {622, 160},
    {659, 160},
    {622, 160},
    {659, 160},
    {494, 160},
    {587, 160},
    {523, 160},
    {440, 360},
};
static const audio_note_t M_TWINKLE[] = {
    {523, 300},
    {523, 300},
    {784, 300},
    {784, 300},
    {880, 300},
    {880, 300},
    {784, 500},
    {698, 300},
    {698, 300},
    {659, 300},
    {659, 300},
    {587, 300},
    {587, 300},
    {523, 500},
};
static const audio_note_t M_MINUET[] = {
    {587, 380},
    {392, 190},
    {440, 190},
    {494, 190},
    {523, 190},
    {587, 380},
    {392, 380},
    {392, 380},
};

static const audio_note_t M_BEEP1K[] = {{1000, 350}};
static const audio_note_t M_BEEP2K[] = {{2000, 350}};
static const audio_note_t M_CHIME[] = {{523, 140}, {659, 140}, {784, 240}};
static const audio_note_t M_SIREN[] = {
    {600, 220},
    {900, 220},
    {600, 220},
    {900, 220},
    {600, 220},
    {900, 220},
    {600, 220},
    {900, 220},
};
static const audio_note_t M_ALARM[] = {
    {2500, 80},
    {0, 60},
    {2500, 80},
    {0, 60},
    {2500, 80},
    {0, 60},
    {2500, 80},
    {0, 60},
    {2500, 80},
    {0, 60},
    {2500, 80},
    {0, 60},
};
static const audio_note_t M_SOS[] = {
    {800, 100},
    {0, 90},
    {800, 100},
    {0, 90},
    {800, 100},
    {0, 260},
    {800, 320},
    {0, 90},
    {800, 320},
    {0, 90},
    {800, 320},
    {0, 260},
    {800, 100},
    {0, 90},
    {800, 100},
    {0, 90},
    {800, 100},
    {0, 260},
};
static const audio_note_t M_NOTIFY[] = {{880, 120}, {1175, 320}};

#define SONG(n, arr, t) {n, arr, (uint16_t)COUNT(arr), t}
static const speaker_catalog_song_t CHIPTUNE[] = {
    SONG("Mario", M_MARIO, 100),
    SONG("Tetris", M_TETRIS, 100),
    SONG("Zelda Secret", M_ZELDA, 100),
    SONG("Coin", M_COIN, 100),
    SONG("Power Up", M_POWERUP, 100),
    SONG("Laser", M_LASER, 100),
};
static const speaker_catalog_song_t CLASSICAL[] = {
    SONG("Ode to Joy", M_ODE, 100),
    SONG("Fur Elise", M_ELISE, 100),
    SONG("Twinkle", M_TWINKLE, 100),
    SONG("Minuet", M_MINUET, 100),
};
static const speaker_catalog_song_t ALERTS[] = {
    SONG("Beep 1kHz", M_BEEP1K, 100),
    SONG("Beep 2kHz", M_BEEP2K, 100),
    SONG("Chime", M_CHIME, 100),
    SONG("Siren", M_SIREN, 100),
    SONG("Alarm", M_ALARM, 100),
    SONG("SOS", M_SOS, 100),
    SONG("Notify", M_NOTIFY, 100),
};
static const speaker_catalog_category_t CATS[] = {
    {"Chiptunes", CHIPTUNE, COUNT(CHIPTUNE)},
    {"Classical", CLASSICAL, COUNT(CLASSICAL)},
    {"Alerts", ALERTS, COUNT(ALERTS)},
};

static const char *TAG = "SPEAKER_CATALOG";

uint16_t speaker_catalog_count(void) {
  (void)TAG;
  return COUNT(CATS);
}

const speaker_catalog_category_t *speaker_catalog_category(uint16_t index) {
  return index < COUNT(CATS) ? &CATS[index] : NULL;
}
