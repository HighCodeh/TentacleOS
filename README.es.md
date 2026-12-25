<!--
Copyright (c) 2025 HIGH CODE LLC

TentacleOS is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

TentacleOS is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.
-->

<p align="center">
  <img src="pics/banner.png" alt="HighBoy Banner" width="1000"/>
</p>


# Firmware de High Boy (Beta)

[![License](https://img.shields.io/github/license/HighCodeh/TentacleOS)](LICENSE)
[![GitHub Stars](https://img.shields.io/github/stars/HighCodeh/TentacleOS)](https://github.com/HighCodeh/TentacleOS/stargazers)
[![GitHub Forks](https://img.shields.io/github/forks/HighCodeh/TentacleOS)](https://github.com/HighCodeh/TentacleOS/network/members)
[![Pull Requests](https://img.shields.io/github/issues-pr/HighCodeh/TentacleOS)](https://github.com/HighCodeh/TentacleOS/pulls)

> **Idiomas**:  [🇺🇸 English](README.md) | [🇧🇷 Português](README.pt.md) | [🇪🇸 Español](README.es.md)

Este repositorio contiene un **firmware en desarrollo** para la plataforma **High Boy**.
**Atención:** este firmware está en **fase beta** y **todavía está incompleto**.


## Objetivos con soporte oficial

Estamos ampliando el soporte para los chips más recientes de Espressif:

| Objetivo | Estado |
| :--- | :--- |
| **ESP32-P4** | Desarrollo principal |
| **ESP32-C5** | Desarrollo principal |


## Estructura del firmware

A diferencia de los ejemplos básicos con un único `main.c`, este proyecto utiliza una estructura modular organizada en **components**, que se dividen de la siguiente manera:

- **Drivers** – Gestiona los controladores y las interfaces de hardware.
- **Services** – Implementa funciones de soporte y lógica auxiliar.
- **Core** – Contiene la lógica central del sistema y los gestores principales.
- **Applications** – Aplicaciones específicas que utilizan los módulos anteriores.

Esta división facilita la escalabilidad, la reutilización del código y la organización del firmware.

Consulta la arquitectura general del proyecto:
<p align="center">
  <img src="pics/architecture.png" alt="Arquitectura del firmware" width="40%"/>
</p>


## Cómo usar este proyecto

Recomendamos usar este proyecto como base para proyectos personalizados con el ESP32-P4 y el ESP32-C5.
Para empezar un proyecto nuevo con ESP-IDF, sigue la guía oficial:
[Documentación de ESP-IDF - Crear un proyecto nuevo](https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html#start-a-new-project)

### Estructura inicial del proyecto

A pesar de la estructura modular, el proyecto mantiene una organización compatible con el sistema de compilación de ESP-IDF (CMake).

Ejemplo de estructura:

```bash
├── CMakeLists.txt
├── components
│   ├── Drivers
│   ├── Services
│   ├── Core
│   └── Applications
├── main
│   ├── CMakeLists.txt
│   └── main.c
└── README.md
```


## Simulador HLE nativo

El objetivo de emulación a nivel de host (HLE) ejecuta en Linux la interfaz del
P4, LVGL, el almacenamiento respaldado por el host y un puente SPI simulado para
el C5. Está pensado para desarrollar la interfaz y los flujos del firmware sin un
High Boy conectado.

<p align="center">
  <img src="pics/hle-emulator.png" alt="Pantalla de arranque del emulador HLE de TentacleOS" width="240"/>
  <br/>
  <em>Pantalla de arranque renderizada por el simulador SDL nativo.</em>
</p>

### Requisitos

- Linux
- CMake 3.16 o posterior
- Un conjunto de herramientas de compilación para C11/C++17
- Git y las cabeceras de desarrollo de SDL2
- Acceso a internet durante la primera configuración, que descarga LVGL, cJSON y
  GoogleTest

En Ubuntu o Debian:

```bash
sudo apt update
sudo apt install build-essential cmake git libsdl2-dev
```

El simulador nativo no requiere ESP-IDF, herramientas de compilación para ESP32
ni un High Boy conectado.

### Compilar y ejecutar

Ejecuta estos comandos desde la raíz del repositorio:

```bash
cmake -S tools/hle -B build
cmake --build build --target hle_interactive -j
./build/hle_interactive
```

La primera compilación también convierte los recursos de `firmware_p4/assets`.
Después de cambiar la interfaz o el firmware, vuelve a ejecutar el comando
`cmake --build` y reinicia el simulador; solo hace falta reconfigurar tras cambios
en CMake o en la organización de los archivos fuente.

### Controles

| Entrada del High Boy | Teclado |
| :--- | :--- |
| Botones de dirección | Flechas o W/A/S/D |
| OK | Enter, Enter del teclado numérico o Espacio |
| Atrás | Retroceso o Escape |
| Salir del simulador | Ctrl+Q o cerrar la ventana |

### Almacenamiento

El simulador guarda por defecto los datos de `/sdcard` en `/tmp/hle_storage`.
Usa `HLE_STORAGE_PATH` para cambiar la ubicación:

```bash
HLE_STORAGE_PATH="$HOME/.local/state/tentacleos-hle" ./build/hle_interactive
```

Apunta `HLE_STORAGE_PATH` a un directorio nuevo y vacío para volver a probar el
flujo de primer arranque del firmware.

### Capturas sin entorno gráfico

Para obtener capturas deterministas de la interfaz sin entorno gráfico:

```bash
SDL_VIDEODRIVER=dummy \
HLE_SNAPSHOT_PATH=/tmp/high-boy.ppm \
HLE_SNAPSHOT_MS=6500 \
./build/hle_interactive
```

El ejemplo renderiza durante 6500 ms, escribe una imagen PPM y termina. También
sirve para CI o sesiones SSH sin servidor gráfico.

### Pruebas

Ejecuta la batería de pruebas de regresión nativas con:

```bash
cmake --build build --target hle_tests -j
ctest --test-dir build --output-on-failure
```

#### Ejemplo: probar la salida de la pantalla

Cada archivo `*.cpp` de `tools/hle/tests` se compila en `hle_tests` y se registra
automáticamente en GoogleTest. Por ejemplo, crea
`tools/hle/tests/test_my_ui.cpp`:

```cpp
#include <array>
#include <cstdint>

#include <gtest/gtest.h>

#include "hle/hle_display.h"

TEST(MyUIScreen, DrawsExpectedPixel) {
    auto &display = hle::Display::instance();
    display.fill_screen(0);

    constexpr uint16_t expected_color = 0xF81F;
    display.draw_bitmap(12, 20, 13, 21, &expected_color);

    std::array<uint16_t, hle::LCD_H_RES * hle::LCD_V_RES> framebuffer{};
    ASSERT_TRUE(display.copy_pixels_if_dirty(
        framebuffer.data(), hle::LCD_H_RES * sizeof(uint16_t)));
    EXPECT_EQ(framebuffer[(20 * hle::LCD_H_RES) + 12], expected_color);
}
```

Compila y ejecuta solo esa prueba:

```bash
cmake --build build --target hle_tests -j
./build/hle_tests --gtest_filter=MyUIScreen.DrawsExpectedPixel
```

Usa el mismo patrón para NVS, el puente SPI, la entrada y otros contratos
emulados en el host. Las pruebas que incluyan cabeceras C del firmware deben
colocar esas inclusiones dentro de un bloque `extern "C"`.

### Alcance y limitaciones

El HLE cubre la interfaz y los flujos del firmware emulados en el host. El Wi-Fi,
el Bluetooth, la radio y otros comportamientos del hardware físico siguen
requiriendo pruebas en el dispositivo.


## Cómo contribuir

Las contribuciones son lo que hace de la comunidad de código abierto un lugar increíble para aprender, inspirar y crear. Cualquier contribución que hagas es **muy apreciada**.

1. Haz un fork del proyecto
2. Crea tu rama de trabajo (`git checkout -b feat/AmazingFeature`)
3. Haz commit de tus cambios usando **Conventional Commits** (`git commit -m 'feat(scope): add some AmazingFeature'`)
4. Haz push a la rama (`git push origin feat/AmazingFeature`)
5. Abre un Pull Request

Lee nuestro [**CONTRIBUTING.md**](CONTRIBUTING.md) (en inglés) para más detalles sobre el estilo de código y el proceso de compilación.


## Código de conducta

Nos comprometemos a ofrecer un entorno amigable, seguro y acogedor para todas las personas. Lee nuestro [**Código de conducta**](CODE_OF_CONDUCT.md) (en inglés) para conocer lo que se espera de quienes participan en este proyecto.


## Quienes nos apoyan

Un agradecimiento especial a los socios que apoyan este proyecto:

[![PCBWay](pics/PCBway.png)](https://www.pcbway.com)


## Créditos

El catálogo de protocolos Sub-GHz se importa de
[RogueMaster](https://github.com/RogueMaster/flipperzero-firmware-wPlugins), bajo la
GNU GPL v3.0. El crédito corresponde a RogueMaster, a quienes contribuyen al firmware
de Flipper Zero y a los autores originales de los protocolos. Se conservan los avisos
originales y la licencia del proyecto de origen; consulta los
[créditos de los protocolos y los detalles de integración](docs/flipper_subghz/README.md#credits).

## Licencia
Este proyecto está licenciado bajo la **GNU General Public License v3.0**. Consulta el archivo [LICENSE](LICENSE) para más detalles.
