# OLED-DOOM (1-Bit Roguelite)

**Jugar ahora (GitHub Pages):** https://tolgrim-arch.github.io/oled-doom/

Roguelite ligero estilo DOOM en **128×64 píxeles monocromo (1-bit)** diseñado para simular una pantalla OLED 0.96" y controlarse mediante un **Arduino Mega 2560 / UNO** con módulo joystick **KY-023** vía **Web Serial API**.

## Características
- **Motor Raycaster DDA 1-bit (128×64):** Sombreado por dithering ordenado (`PAT_50`, `PAT_25`, `PAT_12`) y bordes de 1 px para máxima legibilidad.
- **3 Arquetipos de Enemigos:** Imp, Cacodemon y Lost Soul con IA de persecución, separación y sprites 1-bit creados con `pixelai`.
- **Progresión Roguelite:**
  - Pisos/salas rotativas (`FLOOR 1, 2, 3...`) con escalado de enemigos.
  - Sistema de **EXP** y **3 cartas de mejora** al subir de nivel (`DMG +1`, `HP +30`, `SPD +15`, `MAG +4`, `FIRE +20`), navegables con el joystick.
  - Cargador de arma con recarga automática/manual y pantalla de `GAME OVER`.
- **Control Dual:** Joystick KY-023 por USB (`115200 baud`) o teclado (`W/A/S/D`, `Espacio`, `M`, `R`).

## Hardware (Arduino Mega 2560 / UNO / Nano)
| Componente / Pin | Pin Arduino |
| :--- | :--- |
| KY-023 `GND` | `GND` |
| KY-023 `+5V` | `5V` |
| KY-023 `VRx` | `A0` |
| KY-023 `VRy` | `A1` |
| KY-023 `SW` | `D10` |
| Buzzer Pasivo `+` | `D8` |
| Buzzer Pasivo `-` | `GND` |

## Cómo Ejecutar (Con PC vía Web Serial)
1. Sube `arduino/doom_controller/doom_controller.ino` a tu Arduino desde Arduino IDE (cierra el Monitor Serie al terminar).
2. Levanta un servidor local en la carpeta `game/`:
   ```bash
   python -m http.server 8000 --directory game
   ```
3. Abre `http://localhost:8000` en **Chrome o Edge** y pulsa **Conectar Arduino (USB)**.

## Modo Autónomo (Arduino Mega 2560 + OLED 128×64 I2C)
Para jugar directamente en la maqueta con pilas (sin PC), usa el firmware autónomo `arduino/oled_doom_standalone/oled_doom_standalone.ino`. No requiere librerías externas (solo `Wire`, `EEPROM` y `avr/pgmspace` incluidos en Arduino IDE).

| Componente / Pin | Pin Arduino Mega 2560 |
| :--- | :--- |
| OLED 0.96" `VCC` | `5V` *(o `3.3V` si tu módulo indica solo 3.3V)* |
| OLED 0.96" `GND` | `GND` |
| OLED 0.96" `SDA` | `D20` (`SDA`) |
| OLED 0.96" `SCL` | `D21` (`SCL`) |
| KY-023 `GND` / `+5V` | `GND` / `5V` |
| KY-023 `VRx` / `VRy` / `SW` | `A0` / `A1` / `D10` |
| Buzzer Pasivo `+` / `-` | `D8` / `GND` |
| Portapilas 6×AA (9V) | Jack DC del Mega *(o `VIN` / `GND`)* |

1. Abre `arduino/oled_doom_standalone/oled_doom_standalone.ino` en Arduino IDE.
2. Selecciona **Placa: Arduino Mega or Mega 2560** y sube el sketch por USB (desconecta el portapilas mientras cargas el código).
3. Opciones rápidas al inicio del archivo:
   - `OLED_SH1106`: cambia a `1` si tu pantalla de 4 pines usa controlador SH1106 (imagen corrida 2 px).
   - `JOY_INVERT_X` / `JOY_INVERT_Y`: cambia a `1` si algún eje quedó invertido al montar el joystick.
