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

#ifndef QM_TEST_UI_HAL_H
#define QM_TEST_UI_HAL_H
#include "qm_test_hal.h"
#include "lvgl.h"
typedef enum {SCREEN_NONE,SCREEN_GAMES_MENU,SCREEN_QUARTERMASTER} screen_id_t;
typedef enum {INPUT_BTN_LEFT,INPUT_BTN_RIGHT,INPUT_BTN_UP,INPUT_BTN_DOWN,INPUT_BTN_OK,INPUT_BTN_BACK} input_button_t;
typedef struct {int action;input_button_t button;} input_event_t;
#define INPUT_ACTION_PRESS 1
#define NOTIFY_WARNING 1
#define UI_COL_WARNING 0xff8c42
typedef struct {lv_color_t screen_base,bg_secondary,text_main,text_secondary,border_inactive,accent;} ui_theme_t;
extern ui_theme_t current_theme;
bool lvgl_glue_is_landscape(void);
void lvgl_glue_toggle_rotation(void);
lv_obj_t *ui_chrome_screen_create(void);
void ui_screen_load_owned(lv_obj_t **,lv_obj_t *);
void ui_input_set_screen_handler(void (*)(const input_event_t *,void *),void *);
void ui_switch_screen(screen_id_t);
int ui_screen_w(void);
int ui_screen_h(void);
lv_color_t ui_theme_get_accent(void);
void notify(int,const char *);
#endif
