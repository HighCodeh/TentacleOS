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

#include "tos_app_ctx.h"

#include <string.h>

#include "esp_console.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "host_link_dispatch.h"
#include "tos_api_subghz.h"
#include "tos_api_nfc_session.h"
#include "tos_api_lora.h"
#include "tos_api_header.h"
#include "tos_api_sdr.h"
#include "tos_api_wardrive.h"
#include "tos_api_thermal.h"
#include "tos_api_uhf.h"

// One binding per running app task, plus headroom for handoffs.
#define TOS_MAX_APP_BINDINGS 8

typedef struct {
  void *task;
  tos_app_ctx_t *ctx;
} binding_t;

static binding_t s_bindings[TOS_MAX_APP_BINDINGS];
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

esp_err_t tos_app_ctx_bind(void *task, tos_app_ctx_t *ctx) {
  if (task == NULL || ctx == NULL)
    return ESP_ERR_INVALID_ARG;

  tos_api_subghz_cancel_owner(task);
  tos_api_nfc_session_cancel_owner(task);
  tos_api_lora_cancel_owner(task);
  tos_api_header_cancel_owner(task);
  tos_api_sdr_cancel_owner(task);
  tos_api_wardrive_cancel_owner(task);
  tos_api_thermal_cancel_owner(task);
  tos_api_uhf_cancel_owner(task);
  esp_err_t err = ESP_ERR_NO_MEM;
  portENTER_CRITICAL(&s_lock);
  int free_slot = -1;
  for (int i = 0; i < TOS_MAX_APP_BINDINGS; i++) {
    if (s_bindings[i].task == task) { // rebind
      s_bindings[i].ctx = ctx;
      err = ESP_OK;
      goto out;
    }
    if (free_slot < 0 && s_bindings[i].task == NULL)
      free_slot = i;
  }
  if (free_slot >= 0) {
    s_bindings[free_slot].task = task;
    s_bindings[free_slot].ctx = ctx;
    err = ESP_OK;
  }

out:
  portEXIT_CRITICAL(&s_lock);
  return err;
}

void tos_app_ctx_unbind(void *task) {
  if (task == NULL)
    return;
  tos_api_subghz_cancel_owner(task);
  tos_api_nfc_session_cancel_owner(task);
  tos_api_lora_cancel_owner(task);
  tos_api_header_cancel_owner(task);
  tos_api_sdr_cancel_owner(task);
  tos_api_wardrive_cancel_owner(task);
  tos_api_thermal_cancel_owner(task);
  tos_api_uhf_cancel_owner(task);
  portENTER_CRITICAL(&s_lock);
  for (int i = 0; i < TOS_MAX_APP_BINDINGS; i++) {
    if (s_bindings[i].task == task) {
      s_bindings[i].task = NULL;
      s_bindings[i].ctx = NULL;
      break;
    }
  }
  portEXIT_CRITICAL(&s_lock);
}

tos_app_ctx_t *tos_app_ctx_current(void) {
  void *self = xTaskGetCurrentTaskHandle();
  tos_app_ctx_t *ctx = NULL;
  portENTER_CRITICAL(&s_lock);
  for (int i = 0; i < TOS_MAX_APP_BINDINGS; i++) {
    if (s_bindings[i].task == self) {
      ctx = s_bindings[i].ctx;
      break;
    }
  }
  portEXIT_CRITICAL(&s_lock);
  return ctx;
}

bool tos_app_cap_check(uint32_t cap) {
  tos_app_ctx_t *ctx = tos_app_ctx_current();
  if (ctx == NULL)
    return true; // trusted firmware caller
  return (ctx->granted_caps & cap) == cap;
}

void tos_app_ctx_signal_resource_lost(void *task) {
  if (task == NULL)
    return;
  portENTER_CRITICAL(&s_lock);
  for (int i = 0; i < TOS_MAX_APP_BINDINGS; i++) {
    if (s_bindings[i].task == task) {
      tos_app_ctx_t *ctx = s_bindings[i].ctx;
      if (ctx != NULL && ctx->set_resource_lost != NULL)
        ctx->set_resource_lost(ctx->user, true);
      else if (ctx != NULL && ctx->res_lost != NULL)
        *ctx->res_lost = true;
      break;
    }
  }
  portEXIT_CRITICAL(&s_lock);
}

void tos_app_ctx_clear_resource_lost(void) {
  tos_app_ctx_t *ctx = tos_app_ctx_current();
  if (ctx != NULL && ctx->set_resource_lost != NULL)
    ctx->set_resource_lost(ctx->user, false);
  else if (ctx != NULL && ctx->res_lost != NULL)
    *ctx->res_lost = false;
}

static const char *REG_TAG = "TOS_APP_CTX";

void tos_app_regs_record_console(tos_app_regs_t *regs, const char *cmd) {
  if (regs == NULL || cmd == NULL || regs->count >= TOS_MAX_APP_REGS)
    return;
  tos_app_reg_t *r = &regs->items[regs->count++];
  r->kind = 0;
  strlcpy(r->console_cmd, cmd, sizeof(r->console_cmd));
}

void tos_app_regs_record_hostlink(tos_app_regs_t *regs, uint8_t category, uint8_t op_min) {
  if (regs == NULL || regs->count >= TOS_MAX_APP_REGS)
    return;
  tos_app_reg_t *r = &regs->items[regs->count++];
  r->kind = 1;
  r->hl_category = category;
  r->hl_op_min = op_min;
}

bool tos_app_regs_has_hostlink(const tos_app_regs_t *regs, uint8_t category, uint8_t op_min) {
  if (regs == NULL)
    return false;
  for (int i = 0; i < regs->count; i++) {
    const tos_app_reg_t *registration = &regs->items[i];
    if (registration->kind == 1 && registration->hl_category == category &&
        registration->hl_op_min == op_min)
      return true;
  }
  return false;
}

void tos_app_regs_forget_hostlink(tos_app_regs_t *regs, uint8_t category, uint8_t op_min) {
  if (regs == NULL)
    return;
  for (int i = 0; i < regs->count; i++) {
    tos_app_reg_t *registration = &regs->items[i];
    if (registration->kind == 1 && registration->hl_category == category &&
        registration->hl_op_min == op_min) {
      memmove(
          registration, registration + 1, (size_t)(regs->count - i - 1) * sizeof(*registration));
      regs->count--;
      memset(&regs->items[regs->count], 0, sizeof(*registration));
      return;
    }
  }
}

void tos_app_regs_teardown(tos_app_regs_t *regs) {
  if (regs == NULL)
    return;
  for (int i = 0; i < regs->count; i++) {
    tos_app_reg_t *r = &regs->items[i];
    if (r->kind == 0) {
      esp_console_cmd_deregister(r->console_cmd);
      ESP_LOGI(REG_TAG, "unregistered app console command '%s'", r->console_cmd);
    } else {
      host_link_unregister(r->hl_category, r->hl_op_min);
      ESP_LOGI(REG_TAG, "unregistered app host_link op %u/%u", r->hl_category, r->hl_op_min);
    }
  }
  regs->count = 0;
}
