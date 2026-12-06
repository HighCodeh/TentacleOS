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

#ifndef CONTROL_SKIN_UI_H
#define CONTROL_SKIN_UI_H

#include "lvgl.h"
#include "control_glyphs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  CONTROL_SKIN_REST,
  CONTROL_SKIN_FOCUS,
  CONTROL_SKIN_PRESSED,
  CONTROL_SKIN_DISABLED,
  CONTROL_SKIN_STATE_COUNT
} control_skin_state_t;

typedef struct {
  lv_obj_t *root;
  lv_obj_t *surface;
  lv_obj_t *icon;
  lv_obj_t *label;
  bool primary;
} control_skin_action_t;

/** Checked message surface inside an aligned row; delete its parent to remove the message. */
lv_obj_t *control_skin_message_create(lv_obj_t *parent, bool outgoing, int32_t width);

/** Checked themed progress/meter bar; caller sets geometry, range and value. */
lv_obj_t *control_skin_progress_create(lv_obj_t *parent);

/** Checked, non-scrolling card using the shared themed surface; parent owns it. */
lv_obj_t *control_skin_card_create(lv_obj_t *parent, int32_t width, int32_t height);

/** The same theme-derived surface is shared by cards, keys and media controls. */
void control_skin_surface_init(lv_obj_t *object, int height);
void control_skin_surface_state(lv_obj_t *object, control_skin_state_t state);

/** Create a compact footer tab. The root width can be resized by its flex parent. */
control_skin_action_t control_skin_action_create(lv_obj_t *parent, bool primary);
void control_skin_action_set(control_skin_action_t *action,
                             control_glyph_t glyph,
                             const char *text);
void control_skin_action_state(control_skin_action_t *action, control_skin_state_t state);

#define CONTROL_SKIN_FOOTER_H       32
#define CONTROL_SKIN_FOOTER_ACTIONS 3
/** Fixed bottom tabs; caller supplies three live action descriptors. */
lv_obj_t *control_skin_footer_create(lv_obj_t *parent, control_skin_action_t *actions);

/** A recolorable A8 glyph; its flash-backed pixels do not require an asset filesystem. */
lv_obj_t *control_skin_icon(lv_obj_t *parent, control_glyph_t glyph, int size, lv_color_t color);
void control_skin_keyboard(lv_obj_t *matrix);

/** Render legacy screen hints using the same physical-key tabs as structured actions. */
lv_obj_t *control_skin_hint_create(lv_obj_t *parent, const char *hint);

#ifdef __cplusplus
}
#endif
#endif
