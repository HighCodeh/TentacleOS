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

#include "menu_component_ui.h"

#include "esp_log.h"
#include "lvgl.h"
#include "st7789.h"

#include "assets_manager.h"
#include "ui_chrome.h"
#include "ui_feedback.h"
#include "ui_metrics.h"
#include "ui_scroll.h"
#include "ui_list.h"
#include "control_skin_ui.h"
#include "ui_theme.h"

static const char *TAG = "MENU_COMPONENT";

#define HEADER_H         UI_CHROME_HEADER_H
#define FOOTER_H         MENU_COMP_FOOTER_H
#define ITEM_H           44
#define ICON_CELL        26
#define ITEMS_Y          HEADER_H
#define OVERFLOW_SLOP_PX 2

#define DEFAULT_HINT LV_SYMBOL_UP LV_SYMBOL_DOWN " Move   OK Open   BACK"

static lv_obj_t *make_icon_dsc(lv_obj_t *parent, const lv_image_dsc_t *dsc) {
  if (!dsc)
    return NULL;
  lv_obj_t *img = lv_image_create(parent);
  if (img == NULL) {
    ESP_LOGE(TAG, "Cannot allocate menu icon");
    return NULL;
  }
  lv_image_set_src(img, dsc);
  lv_obj_set_size(img, ICON_CELL, ICON_CELL);
  lv_image_set_inner_align(img, LV_IMAGE_ALIGN_CONTAIN);
  return img;
}

static lv_obj_t *make_icon(lv_obj_t *parent, const char *icon_path) {
  if (!icon_path)
    return NULL;
  lv_obj_t *image = make_icon_dsc(parent, assets_get(icon_path));
  if (image != NULL) {
    lv_obj_set_style_image_recolor(image, current_theme.border_accent, 0);
    lv_obj_set_style_image_recolor_opa(image, LV_OPA_COVER, 0);
  }
  return image;
}

static bool list_overflows(menu_component_t *m) {
  if (!m || !m->items_cont)
    return false;
  lv_obj_update_layout(m->items_cont);
  int32_t st = lv_obj_get_scroll_top(m->items_cont);
  int32_t sb = lv_obj_get_scroll_bottom(m->items_cont);
  return (st + sb) > OVERFLOW_SLOP_PX;
}

static void update_scroll_state(menu_component_t *menu) {
  if (menu != NULL && menu->items_cont != NULL) {
    ui_scroll_vertical(menu->items_cont);
    ui_scroll_move(menu->items_cont, 0);
  }
}

void menu_component_scroll_to_item(menu_component_t *m, lv_obj_t *item) {
  if (m == NULL || item == NULL || m->items_cont == NULL)
    return;
  update_scroll_state(m);
  if (list_overflows(m))
    ui_scroll_reveal(item);
}

void menu_component_scroll_content(menu_component_t *menu, int32_t delta_y) {
  if (menu != NULL)
    ui_scroll_move(menu->items_cont, delta_y);
}

static void update_selection(menu_component_t *m) {
  for (int i = 0; i < m->item_count; i++) {
    if (m->is_file[i]) {
      ui_list_row_focus(m->items[i], i == m->selected);
      continue;
    }
    for (uint32_t child = 0; child < lv_obj_get_child_count(m->items[i]); ++child) {
      lv_obj_t *name = lv_obj_get_child(m->items[i], child);
      if (lv_obj_check_type(name, &lv_label_class)) {
        lv_label_set_long_mode(
            name, i == m->selected ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT);
        break;
      }
    }
    if (i == m->selected) {
      control_skin_surface_state(m->items[i], CONTROL_SKIN_FOCUS);
      bool has_widget = m->has_toggle[i] || m->has_intensity[i] || m->val_labels[i];
      if (m->sel_dots[i]) {
        if (has_widget)
          lv_obj_add_flag(m->sel_dots[i], LV_OBJ_FLAG_HIDDEN);
        else
          lv_obj_remove_flag(m->sel_dots[i], LV_OBJ_FLAG_HIDDEN);
      }
    } else {
      control_skin_surface_state(m->items[i], CONTROL_SKIN_REST);
      if (m->sel_dots[i])
        lv_obj_add_flag(m->sel_dots[i], LV_OBJ_FLAG_HIDDEN);
    }
  }

  if (m->items[m->selected] && list_overflows(m)) {
    ui_scroll_reveal(m->items[m->selected]);
  }
}

void menu_component_attach_scroll(menu_component_t *menu, lv_obj_t *parent, lv_obj_t *content) {
  menu->screen = parent;
  menu->items_cont = content;
  ui_scroll_vertical(content);
}

static menu_component_t *s_rotation_menu;

bool menu_component_supports_rotation(void) {
  return s_rotation_menu != NULL && s_rotation_menu->screen != NULL &&
         lv_obj_get_screen(s_rotation_menu->screen) == lv_screen_active();
}

static void menu_rotation_event(lv_event_t *event) {
  menu_component_t *m = lv_event_get_user_data(event);
  if (lv_event_get_code(event) == LV_EVENT_DELETE) {
    if (s_rotation_menu == m)
      s_rotation_menu = NULL;
    return;
  }
  int width = lv_obj_get_width(m->screen);
  int height = lv_obj_get_height(m->screen);
  int items_h = height - ITEMS_Y - FOOTER_H;
  if (items_h < ITEM_H)
    items_h = ITEM_H;
  lv_obj_set_size(m->items_cont, width, items_h);
  for (int i = 0; i < m->item_count; ++i)
    if (m->val_labels[i] != NULL)
      lv_obj_set_style_max_width(m->val_labels[i], (width - 70) / 2, 0);
  update_scroll_state(m);
  if (m->selected >= 0 && m->selected < m->item_count)
    lv_obj_scroll_to_view(m->items[m->selected], LV_ANIM_OFF);
}

menu_component_t
menu_component_create(lv_obj_t *parent, const char *title, const char *title_icon_path) {
  menu_component_t m = {0};
  (void)title_icon_path; // the shared status header carries its own icons now

  m.screen = lv_obj_create(parent);
  if (m.screen == NULL)
    goto cleanup;
  lv_obj_set_size(m.screen, lv_pct(100), lv_pct(100));
  lv_obj_align(m.screen, LV_ALIGN_TOP_LEFT, 0, 0);
  lv_obj_remove_flag(m.screen, LV_OBJ_FLAG_SCROLLABLE);
  ui_chrome_gradient(m.screen, current_theme.screen_base, current_theme.bg_primary, ui_screen_h());
  lv_obj_set_style_pad_all(m.screen, 0, 0);
  lv_obj_set_style_border_width(m.screen, 0, 0);
  lv_obj_set_style_radius(m.screen, 0, 0);

  // Every menu carries the dynamic home header; ui_chrome_light_title adds the
  // breadcrumb letreiro only on browse screens (operation menus get the header
  // alone). Kept in title_bar (transparent) so callers that fade_in(title_bar)
  // still animate the whole area.
  m.title_bar = lv_obj_create(m.screen);
  if (m.title_bar == NULL)
    goto cleanup;
  lv_obj_set_size(m.title_bar, lv_pct(100), HEADER_H);
  lv_obj_align(m.title_bar, LV_ALIGN_TOP_LEFT, 0, 0);
  lv_obj_remove_flag(m.title_bar, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_remove_flag(m.title_bar, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_bg_opa(m.title_bar, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(m.title_bar, 0, 0);
  lv_obj_set_style_pad_all(m.title_bar, 0, 0);
  lv_obj_set_style_radius(m.title_bar, 0, 0);
  m.title_label = ui_chrome_light_title(m.title_bar, title);

  int items_h = ui_screen_h() - ITEMS_Y - FOOTER_H;
  if (items_h < ITEM_H)
    items_h = ITEM_H;

  m.items_cont = lv_obj_create(m.screen);
  if (m.items_cont == NULL)
    goto cleanup;
  lv_obj_set_size(m.items_cont, ui_screen_w(), items_h);
  lv_obj_align(m.items_cont, LV_ALIGN_TOP_LEFT, 0, ITEMS_Y);
  ui_list_style(m.items_cont);

  menu_component_attach_scroll(&m, m.screen, m.items_cont);

  m.footer = ui_chrome_footer(m.screen, DEFAULT_HINT);
  if (m.footer == NULL)
    goto cleanup;
  m.hint_label = lv_obj_get_child(m.footer, 0);
  lv_obj_move_foreground(m.footer);

  m.item_count = 0;
  m.selected = 0;

  // This list is a menu/category level: its title becomes the breadcrumb root, so
  // leaf screens opened from it render their title as "title / leaf".
  ui_chrome_set_breadcrumb_root(title);

  return m;
cleanup:
  if (m.screen != NULL)
    lv_obj_delete(m.screen);
  ESP_LOGE(TAG, "Cannot allocate menu");
  return (menu_component_t){0};
}

// Build the item container (styling + flex). The icon (if any) is created by the
// caller next, so it lands before the label in flex order; then item_finish adds
// the label, the selection pointer, and registers the row.
static lv_obj_t *item_begin(menu_component_t *menu) {
  if (menu == NULL || menu->items_cont == NULL)
    return NULL;
  lv_obj_t *item = lv_obj_create(menu->items_cont);
  if (item == NULL) {
    ESP_LOGE(TAG, "Cannot allocate menu row");
    return NULL;
  }
  lv_obj_set_width(item, lv_pct(100));
  lv_obj_set_height(item, ITEM_H);
  lv_obj_remove_flag(item, LV_OBJ_FLAG_SCROLLABLE);
  control_skin_surface_init(item, ITEM_H);
  lv_obj_set_style_pad_left(item, 6, 0);
  lv_obj_set_style_pad_right(item, 18, 0);
  lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(item, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(item, 8, 0);
  return item;
}

static void bind_rotation(menu_component_t *menu) {
  if (menu->item_count == 0 && menu->title_bar != NULL) {
    lv_obj_remove_event_cb_with_user_data(menu->screen, menu_rotation_event, menu);
    lv_obj_add_event_cb(menu->screen, menu_rotation_event, LV_EVENT_SIZE_CHANGED, menu);
    lv_obj_add_event_cb(menu->screen, menu_rotation_event, LV_EVENT_DELETE, menu);
    s_rotation_menu = menu;
  }
}

lv_obj_t *menu_component_add_file(menu_component_t *menu,
                                  file_icon_kind_t kind,
                                  const char *title,
                                  const char *detail) {
  if (menu == NULL || menu->items_cont == NULL || menu->item_count >= MENU_COMP_MAX_ITEMS)
    return NULL;
  ui_list_entry_t entry = {.title = title, .detail = detail, .icon = kind};
  ui_list_row_t row = ui_list_row_create(menu->items_cont, &entry);
  if (row.root == NULL)
    return NULL;
  bind_rotation(menu);
  int index = menu->item_count++;
  menu->items[index] = row.root;
  menu->is_file[index] = true;
  ui_list_row_focus(row.root, index == menu->selected);
  update_scroll_state(menu);
  return row.root;
}

static lv_obj_t *item_finish(menu_component_t *menu, lv_obj_t *item, const char *label) {
  if (item == NULL)
    return NULL;
  lv_obj_t *lbl = lv_label_create(item);
  if (lbl == NULL)
    goto cleanup;
  lv_label_set_text(lbl, label ? label : "");
  lv_obj_set_style_text_color(lbl, current_theme.text_main, 0);
  lv_obj_set_style_text_font(lbl, &lv_font_montserrat_12, 0);
  lv_obj_set_width(lbl, 0);
  lv_obj_set_flex_grow(lbl, 1);
  lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
  lv_obj_set_style_pad_left(lbl, 0, 0);

  static lv_image_dsc_t *pointer_dsc = NULL;
  if (!pointer_dsc)
    pointer_dsc = assets_get("/assets/icons/chevron_right.bin");

  lv_obj_t *ptr = lv_image_create(item);
  if (ptr == NULL)
    goto cleanup;
  if (pointer_dsc)
    lv_image_set_src(ptr, pointer_dsc);
  lv_obj_set_style_image_recolor(ptr, current_theme.border_accent, 0);
  lv_obj_set_style_image_recolor_opa(ptr, LV_OPA_COVER, 0);
  lv_obj_add_flag(ptr, LV_OBJ_FLAG_HIDDEN | LV_OBJ_FLAG_FLOATING);
  lv_obj_align(ptr, LV_ALIGN_RIGHT_MID, -6, 0);

  int idx = menu->item_count;
  bind_rotation(menu);
  menu->items[idx] = item;
  menu->sel_dots[idx] = ptr;
  menu->val_labels[idx] = NULL;
  menu->has_toggle[idx] = false;
  menu->has_intensity[idx] = false;
  menu->item_count++;

  if (idx == menu->selected) {
    control_skin_surface_state(item, CONTROL_SKIN_FOCUS);
    lv_obj_remove_flag(ptr, LV_OBJ_FLAG_HIDDEN);
  }

  update_scroll_state(menu);

  return item;
cleanup:
  lv_obj_delete(item);
  ESP_LOGE(TAG, "Cannot complete menu row");
  return NULL;
}

lv_obj_t *
menu_component_add_item(menu_component_t *menu, const char *icon_path, const char *label) {
  if (!menu || menu->item_count >= MENU_COMP_MAX_ITEMS)
    return NULL;
  lv_obj_t *item = item_begin(menu);
  if (item == NULL)
    return NULL;
  make_icon(item, icon_path);
  return item_finish(menu, item, label);
}

lv_obj_t *
menu_component_add_item_dsc(menu_component_t *menu, const lv_image_dsc_t *dsc, const char *label) {
  if (!menu || menu->item_count >= MENU_COMP_MAX_ITEMS)
    return NULL;
  lv_obj_t *item = item_begin(menu);
  if (item == NULL)
    return NULL;
  make_icon_dsc(item, dsc);
  return item_finish(menu, item, label);
}

static void remove_last_item(menu_component_t *menu, int index) {
  lv_obj_delete(menu->items[index]);
  menu->items[index] = NULL;
  menu->sel_dots[index] = NULL;
  menu->val_labels[index] = NULL;
  menu->item_count--;
  update_scroll_state(menu);
}

lv_obj_t *menu_component_add_selector(menu_component_t *menu,
                                      const char *icon_path,
                                      const char *label,
                                      const char *initial_value) {
  if (!menu || menu->item_count >= MENU_COMP_MAX_ITEMS)
    return NULL;
  int idx = menu->item_count;

  lv_obj_t *item = menu_component_add_item(menu, icon_path, label);
  if (!item)
    return NULL;

  lv_obj_t *val = lv_label_create(item);
  if (val == NULL) {
    remove_last_item(menu, idx);
    ESP_LOGE(TAG, "Cannot allocate menu selector value");
    return NULL;
  }
  lv_label_set_text_fmt(
      val, LV_SYMBOL_LEFT " %s " LV_SYMBOL_RIGHT, initial_value ? initial_value : "");
  lv_obj_set_style_text_color(val, current_theme.border_accent, 0);
  lv_obj_set_style_text_font(val, &lv_font_montserrat_12, 0);
  lv_obj_set_style_max_width(val, (ui_screen_w() - 70) / 2, 0);
  lv_label_set_long_mode(val, LV_LABEL_LONG_DOT);

  menu->val_labels[idx] = val;
  lv_obj_add_flag(menu->sel_dots[idx], LV_OBJ_FLAG_HIDDEN);

  return item;
}

void menu_component_set_selector_value(menu_component_t *menu, int index, const char *value) {
  if (!menu || index < 0 || index >= menu->item_count || !menu->val_labels[index])
    return;
  lv_label_set_text_fmt(
      menu->val_labels[index], LV_SYMBOL_LEFT " %s " LV_SYMBOL_RIGHT, value ? value : "");
}

lv_obj_t *menu_component_add_toggle(menu_component_t *menu,
                                    const char *icon_path,
                                    const char *label,
                                    bool initial_state) {
  if (!menu || menu->item_count >= MENU_COMP_MAX_ITEMS)
    return NULL;
  int idx = menu->item_count;

  lv_obj_t *item = menu_component_add_item(menu, icon_path, label);
  if (!item)
    return NULL;

  toggle_ui_create(&menu->toggles[idx], item);
  if (menu->toggles[idx].obj == NULL) {
    remove_last_item(menu, idx);
    return NULL;
  }
  lv_obj_remove_flag(menu->toggles[idx].obj, LV_OBJ_FLAG_FLOATING);
  toggle_ui_set(&menu->toggles[idx], initial_state);
  menu->has_toggle[idx] = true;
  lv_obj_add_flag(menu->sel_dots[idx], LV_OBJ_FLAG_HIDDEN);

  return item;
}

void menu_component_toggle_item(menu_component_t *menu, int index) {
  if (!menu || index < 0 || index >= menu->item_count || !menu->has_toggle[index])
    return;
  toggle_ui_toggle(&menu->toggles[index]);
}

bool menu_component_get_toggle(menu_component_t *menu, int index) {
  if (!menu || index < 0 || index >= menu->item_count || !menu->has_toggle[index])
    return false;
  return toggle_ui_get(&menu->toggles[index]);
}

void menu_component_set_toggle(menu_component_t *menu, int index, bool state) {
  if (!menu || index < 0 || index >= menu->item_count || !menu->has_toggle[index])
    return;
  toggle_ui_set(&menu->toggles[index], state);
}

lv_obj_t *menu_component_add_intensity(menu_component_t *menu,
                                       const char *icon_path,
                                       const char *label,
                                       int initial_level) {
  if (!menu || menu->item_count >= MENU_COMP_MAX_ITEMS)
    return NULL;
  int idx = menu->item_count;

  lv_obj_t *item = menu_component_add_item(menu, icon_path, label);
  if (!item)
    return NULL;

  intensity_bar_create(&menu->intensities[idx], item);
  if (menu->intensities[idx].obj == NULL) {
    remove_last_item(menu, idx);
    return NULL;
  }
  lv_obj_remove_flag(menu->intensities[idx].obj, LV_OBJ_FLAG_FLOATING);
  intensity_bar_set(&menu->intensities[idx], initial_level);
  menu->has_intensity[idx] = true;
  lv_obj_add_flag(menu->sel_dots[idx], LV_OBJ_FLAG_HIDDEN);

  return item;
}

void menu_component_intensity_inc(menu_component_t *menu, int index) {
  if (!menu || index < 0 || index >= menu->item_count || !menu->has_intensity[index])
    return;
  intensity_bar_inc(&menu->intensities[index]);
}

void menu_component_intensity_dec(menu_component_t *menu, int index) {
  if (!menu || index < 0 || index >= menu->item_count || !menu->has_intensity[index])
    return;
  intensity_bar_dec(&menu->intensities[index]);
}

int menu_component_get_intensity(menu_component_t *menu, int index) {
  if (!menu || index < 0 || index >= menu->item_count || !menu->has_intensity[index])
    return 0;
  return intensity_bar_get(&menu->intensities[index]);
}

void menu_component_select(menu_component_t *menu, int index) {
  if (!menu || index < 0 || index >= menu->item_count)
    return;
  menu->selected = index;
  update_selection(menu);
}

void menu_component_next(menu_component_t *menu) {
  if (!menu || menu->item_count == 0)
    return;
  menu->selected = (menu->selected + 1) % menu->item_count;
  update_selection(menu);
  ui_feedback(UI_FB_NAV);
}

void menu_component_prev(menu_component_t *menu) {
  if (!menu || menu->item_count == 0)
    return;
  menu->selected = (menu->selected == 0) ? menu->item_count - 1 : menu->selected - 1;
  update_selection(menu);
  ui_feedback(UI_FB_NAV);
}

int menu_component_get_selected(menu_component_t *menu) {
  return menu ? menu->selected : -1;
}

void menu_component_set_item_label_color(menu_component_t *menu, int index, lv_color_t color) {
  if (!menu || index < 0 || index >= menu->item_count)
    return;
  lv_obj_t *item = menu->items[index];
  if (!item)
    return;
  uint32_t n = lv_obj_get_child_count(item);
  for (uint32_t i = 0; i < n; i++) {
    lv_obj_t *child = lv_obj_get_child(item, i);
    if (lv_obj_check_type(child, &lv_label_class)) {
      lv_obj_set_style_text_color(child, color, 0);
      return;
    }
  }
}

void menu_component_set_hint(menu_component_t *menu, const char *text) {
  if (!menu || !menu->footer)
    return;
  ui_chrome_footer_set_text(menu->footer, text);
}

void menu_component_add_section(menu_component_t *menu, const char *title) {
  if (!menu || !menu->items_cont)
    return;
  lv_obj_t *sec = lv_label_create(menu->items_cont);
  if (sec == NULL) {
    ESP_LOGE(TAG, "Cannot allocate menu section");
    return;
  }
  lv_label_set_text(sec, title ? title : "");
  lv_obj_set_width(sec, lv_pct(100));
  lv_obj_set_style_text_align(sec, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_color(sec, current_theme.border_accent, 0);
  lv_obj_set_style_text_opa(sec, LV_OPA_60, 0);
  lv_obj_set_style_text_font(sec, &lv_font_montserrat_12, 0);
  lv_obj_set_style_pad_top(sec, 6, 0);
  lv_obj_set_style_pad_bottom(sec, 1, 0);
}
