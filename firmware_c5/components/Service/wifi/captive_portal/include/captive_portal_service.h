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

#ifndef CAPTIVE_PORTAL_SERVICE_H
#define CAPTIVE_PORTAL_SERVICE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"
#include "esp_http_server.h"

typedef struct {
  const httpd_uri_t *routes;
  size_t route_count;
  esp_err_t (*portal_handler)(httpd_req_t *req);
  const char *portal_path;
} captive_portal_service_config_t;

/**
 * @brief Start the shared captive portal infrastructure.
 *
 * The caller owns the application routes and portal handler. The service
 * copies only the portal path and keeps the route descriptors registered with
 * the HTTP server until captive_portal_service_stop() is called.
 */
esp_err_t captive_portal_service_start(const captive_portal_service_config_t *config);

/**
 * @brief Stop DNS and HTTP services owned by the captive portal.
 */
esp_err_t captive_portal_service_stop(void);

/**
 * @brief Return whether the shared captive portal services are running.
 */
bool captive_portal_service_is_running(void);

#ifdef __cplusplus
}
#endif

#endif // CAPTIVE_PORTAL_SERVICE_H
