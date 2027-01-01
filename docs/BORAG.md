# Port `borag` — Motorola Moto E22 (MT6765)

Documentación técnica del port de **CosmicLK** para el **Motorola Moto E22** (`borag`, XT2239, MediaTek MT6765 / Helio G37). CosmicLK es un fork de NovaLK; el port mantiene el segundo objetivo `rmx2180` (Realme C21) sin cambios funcionales en esta documentación.

- **Crédito del proyecto:** `Developed by Puszek/elmendezz` (se muestra en la UI, en este README y en los comandos OEM de información).
- **Alcance de modificación:** solo el bootloader LK. No se modifica ni se flashea `boot`, `recovery`, `vbmeta` ni el kernel.
- **Layout de arranque:** A/B con recovery-as-boot (`first_stage_ramdisk`) y DTBO de una sola entrada (`id = 0`).
- **Validación:** dos unidades físicas (una con panel/touch Chipone ICNL9911C variante BOE y otra con FocalTech FT8006S), únicamente sobre la ranura `a` (`lk_a`).
- **Nomenclatura:** el código conserva prefijos históricos `nova_*`, `novalk_*` y `NOVALK_*`; el nombre visible de la interfaz es CosmicLK / CosmicOS.

> Antes de flashear, guarda una copia de la partición `lk_a` original de tu unidad. No flashes las dos ranuras a ciegas ni otras particiones para probar este port.

---

## 1. Hardware y variantes

### 1.1 Plataforma

| Elemento | Configuración |
|:---|:---|
| SoC | MediaTek MT6765 (Helio G37) |
| PMIC | MediaTek MT6357 |
| Cargador | MediaTek MT6370 |
| Pantalla | 720x1600, 4 lanes, DSI video mode (VDO), 90 Hz |
| Backlight | DCS `0x51`; API común 0..255 (`NOVALK_BACKLIGHT_DBV_MAX=255`) |
| Bias de pantalla | NT50358A en I2C6 (`0x3E`), `ENP` GPIO172, `ENN` GPIO173, I2C6 en GPIO161/162 |
| Touch | SPI2 (`0x11012000`), CS0, modo 0; reset GPIO174, IRQ GPIO0 |
| Pines SPI2 (función 2) | GPIO17 = `SPI2_MO`, GPIO18 = `CLK`, GPIO19 = `MI`, GPIO20 = `CSB` |
| Almacenamiento / arranque | A/B, recovery-as-boot (`first_stage_ramdisk`), DTBO con un solo `id = 0` |

### 1.2 Variantes de LCM y touch

El port incluye tres drivers de LCM y dos transportes táctiles. La detección se realiza por ID de LCM; el registro `0xf6` se lee al inicializar la pantalla y se pasa al kernel mediante `androidboot.reg0xf6=`.

| LCM | Controlador de pantalla | PLL | IDs de sondeo | Touch asociado |
|:---|:---|:---:|:---|:---|
| `ontim_icnl9911c_hdplus_dsi_vdo_dj` | Chipone ICNL9911C | 424 MHz | `id1=0x40`, `id3=0x98` | Chipone ICNL9911C |
| `ontim_icnl9911c_hdplus_dsi_vdo_boe` | Chipone ICNL9911C | 424 MHz | `id1=0x02`, `id3=0x05` | Chipone ICNL9911C |
| `ontim_ft8006s_hdplus_dsi_vdo_jz` | FocalTech FT8006S-AN | 450 MHz | `id1=0x22`, `id3=0x98` | FocalTech FT8006S-AN |

Detalles de backlight:

- La API común usa un rango de 0 a 255 (`NOVALK_BACKLIGHT_DBV_MAX=255`).
- En **ICNL9911C**, el brillo se envía por DCS `0x51` con 8 bits.
- En **FT8006S**, el valor se envía por DCS `0x51` con 12 bits (byte bajo y nibble alto).
- En la variante **BOE** de ICNL9911C se aplica la conversión `raw <= 0x2F ? raw + 0x10 : 0x3F` antes de enviar el brillo.
- La selección de transporte táctil la hace `tpd_init()` exclusivamente a partir del ID de LCM: `strstr(lcm, "ft8006s")` elige el camino FocalTech; en caso contrario se usa el transporte Chipone de este port. **No existe fallback** entre transportes.

---

## 2. Arquitectura y archivos principales

| Componente | Rutas | Función |
|:---|:---|:---|
| Compositor y temas | `platform/common/boot_menu/nova_gfx.c/.h` | Renderizado true-color de 32 bits, regiones sucias, volcado por líneas (`video_flush_region`), temas, widgets, barra de estado y helpers de hora/zona horaria |
| Entrada y hápticos | `platform/common/boot_menu/nova_input.c/.h` | Eventos de tap/release, teclas, swipes y vibración no bloqueante por PMIC MT6357 |
| Menú de arranque | `platform/common/boot_menu/boot_menu.c` | Tarjetas de arranque, dock, autoarranque, apagado, bloqueo y limpieza de flags RTC/WDT |
| Launcher CosmicOS | `platform/common/boot_menu/novaos.c` | Escritorio, widget principal, barra rápida, rejilla de apps y dock |
| Apps de sistema | `platform/common/boot_menu/nova_apps_sys.c` | Settings, Info, Storage, Logs, Diag y Wi-Fi CONSYS |
| Apps y juegos | `platform/common/boot_menu/nova_apps_util.c`, `snake.c`, `pacman.c`, `nova_cat.h` | Clock, Calculator, Paint Studio, 2048, Snake, Pac-Man y datos del gatito |
| Persistencia y bloqueo | `platform/common/boot_menu/lock_store.c/.h`, `lock_ui.c` | Preferencias persistentes, PIN/patrón, KDF, lockout y UI de desbloqueo/Security |
| Interfaz Fastboot | `platform/common/boot_menu/fastboot_ui.c` | Pantalla de estado Fastboot, consola de actividad, transferencias, reloj y acciones táctiles |
| Comandos OEM | `target/borag/fastboot_oem_commands.c` | Comandos `fastboot oem` del port |
| Touch | `platform/common/touch/tpd.c`, `tpd_chipone_spi.c`, `tpd_focaltech_spi.c` y cabeceras/firmware asociadas | Selección de transporte, inicialización, lectura, mapeo, CRC y diagnóstico |
| Wizard táctil | `target/borag/touch_wizard.c` | Objetivos numerados en pantalla, medición raw y ajuste por mínimos cuadrados |
| Configuración y build | `project/borag.mk`, `scripts/build_borag.sh`, `scripts/setup_wsl_env.sh`, `.github/workflows/build.yml` | Configuración del objetivo, dependencias, build y CI |

---

## 3. Flujo de arranque

1. **Trigger inicial:** `fastboot_trigger()` comprueba y limpia el bit 13 de RTC y luego espera 500 ms por la tecla VOLUME DOWN (`MT65XX_MENU_OK_KEY`).
2. **Selección de modo:** `boot_mode_select()` (`platform/mt6765/boot_mode.c`) atiende las solicitudes de recovery por RTC/WDT, el BCB, la ventana de 50 ms y la detección de carga:
   - cámara o VOLUME DOWN en la ventana -> `FASTBOOT`;
   - tecla factory -> `FACTORY_BOOT`;
   - tecla recovery -> `RECOVERY_BOOT`;
   - detección de carga -> `kernel_power_off_charging_detection()`.
3. **Solicitud directa por RTC:** si está marcado `Check_RTC_PDN1_bit13()`, se limpia el bit 13. Si además `Check_RTC_Recovery_Mode()` está activo, se limpia también ese flag y se arranca en `RECOVERY_BOOT`; si no, se arranca en `FASTBOOT`. Esto permite que el botón `RECOVERY` de la UI Fastboot marque recovery + bit 13 de forma inequívoca.
4. **Entrada normal al menú:** `borag` usa `HAVE_LK_TEXT_MENU`; no se ejecuta el bloque específico C21. Tras la detección de carga, una entrada normal llega a `boot_menu_select()`, que limpia los flags RTC (`Set_Clr_RTC_PDN1_bit13(false)`), reinicia el watchdog y llama a `mtk_wdt_fastboot_set(0)`.
5. **Fallo de arranque del kernel:** si el kernel no arranca y el modo no es `FASTBOOT`, `mt_boot.c` reinicia para volver al menú en lugar de caer a Fastboot.
6. **Entrada a Fastboot:** `target_fastboot_init()` (`target/borag/init.c`) llama a `novalk_fastboot_ui_show()` para pintar la interfaz al entrar en Fastboot.
7. **Comprobaciones de bloqueo:** `novalk_lock_check()` se invoca antes de arrancar recovery/factory (`mt_boot.c`) y en `fastboot continue` (`sys_commands.c`); el menú de arranque aplica `novalk_lock_gate()` en `boot_menu_select()`.

La detección de RTC/WDT, BCB y la ventana de teclas se realiza antes de llegar al menú; el menú no dispara un arranque alternativo por su cuenta, sino que devuelve el modo seleccionado al flujo de arranque.

---

## 4. Menú de arranque

`platform/common/boot_menu/boot_menu.c` implementa el menú gráfico de arranque:

- **Cabecera y crédito:** marca CosmicLK con versión `V1.1` y crédito exacto `Developed by Puszek/elmendezz`; tema visual persistente.
- **Dock:** `CosmicOS`, `Pac-Man`, `Lock` y `Power`.
- **Tarjetas de arranque:** la tarjeta `Boot to System` está preseleccionada (índice 1). El comportamiento táctil es:
  - si la tarjeta tocada ya está seleccionada, un solo tap confirma;
  - si no lo está, el primer tap selecciona y el segundo confirma.
- **Teclas:** `VOL+` y `VOL-` mueven la selección; `POWER` confirma. El texto de ayuda cambia según haya touch disponible (`Tap card twice or use VOL / POWER` o `VOL+/- move    POWER confirm`).
- **Autoarranque:** si hay tiempo de autoarranque configurado (`timeout_tot_ms`/`timeout_rem_ms`), se muestra una tarjeta con `Auto-booting System in Ns` y barra de progreso.
- **Diagnóstico táctil en menú:** con diagnósticos activos se dibuja la línea de `tpd_diag_line(0, ...)`.
- **Apagado desde el dock:** requiere dos taps en menos de 3,5 s. Muestra `POWERING OFF...`, ejecuta `rtc_bbpu_power_down()`, espera hasta 10×100 ms si no hay cargador y finalmente llama a `mtk_arch_reset(0)`.
- **Arranque directo a Android desde CosmicOS:** `Android` en el dock del launcher requiere confirmación; un doble tap en menos de 3 s devuelve `NORMAL_BOOT` (el botón muestra `CONFIRM` cuando está armado).

---

## 5. CosmicOS: launcher, temas y apps

### 5.1 Launcher

- Sustituye el menú textual por un launcher gráfico con fondo procedural de espacio profundo (nebulosa, estrellas, planeta con anillos y cometa) y paneles tipo vidrio.
- **Widget principal:** `COSMIC OS`, con reloj/telemetría en vivo y crédito del proyecto.
- **Barra rápida:** ajusta el brillo en pasos de ±15 % (mínimo 15 %; el valor se persiste en prefs) y el botón de tema cicla los cinco temas (también persistido).
- **Rejilla:** 12 apps en cuatro columnas:
  `Info`, `Storage`, `Logs`, `Wi-Fi`, `Clock`, `Calc`, `Paint`, `Diag`, `Pac-Man`, `Snake`, `2048`, `Security`.
- **Dock:** `Menu`, `Settings`, `Android`, `Power`.
- **Tecla POWER:** en el launcher llama a `gfx_shutdown()` y devuelve `-1` al menú de arranque; el menú gestiona el aviso de apagado.
- **Menú Power:** ofrece `Boot to Android`, `Fastboot Mode`, `Recovery Mode`, `Reboot Device` y `Power Off`.

### 5.2 Temas

Los cinco temas exactos de `nova_gfx.c` son:

1. `NEBULA BLUE`
2. `AURORA GREEN`
3. `SOLAR FLARE`
4. `CRIMSON NEBULA`
5. `QUANTUM VIOLET`

El tema se aplica de forma global a menú de arranque, launcher, apps, lock screen y UI Fastboot, y se guarda en preferencias.

### 5.3 Apps

| App | Título / comportamiento |
|:---|:---|
| **Info** | `SYSTEM INFO`: información del sistema, incluida la hora local/UTC y datos del port |
| **Storage** | `STORAGE`; `INSPECT` muestra tamaño exacto, bloques de 512 B y un volcado hexadecimal de los primeros 128 bytes de la partición seleccionada |
| **Logs** | `BOOT LOGS`: visor de 180 líneas del log de arranque |
| **Wi-Fi** | `WI-FI CONSYS`: prueba de conectividad en 4 etapas (`STAGE 1: PROBE`, `STAGE 2: MCU`, `STAGE 3: BTIF`, `STAGE 4: WIFI ON`) |
| **Clock** | `CLOCK`: reloj analógico/digital basado en RTC y cronómetro |
| **Calc** | `CALCULATOR`: calculadora táctil |
| **Paint** | `PAINT STUDIO`: lienzo táctil con 8 colores, 3 tamaños de pincel (`S`, `M`, `L`) y `CLEAR` |
| **Diag** | `DIAGNOSTICS`: pestañas `TOUCH`, `DISPLAY` y `HARDWARE`; canvas táctil, test de display con 7 modos y pruebas de hardware/teclas/hápticos |
| **Pac-Man** | Juego Pac-Man; persiste el récord `pacman_best` |
| **Snake** | Juego Snake con modos `WRAP` y `WALLS`; persiste `snake_walls` y `snake_best` |
| **2048** | Juego 2048 sobre rejilla 4x4; persiste `game2048_best` |
| **Security** | Gestión de PIN/patrón, verificación y configuración de bloqueo; ver sección 8 |

---

## 6. Settings, preferencias y reloj

### 6.1 Settings

`Settings` (`nova_apps_sys.c`) reúne tema, brillo de pantalla, hápticos, tiempo de autoarranque, formato de reloj de 12/24 h, zona horaria y el toggle `Boot Touch Diag` (por defecto `NOVALK_TOUCH_DIAG=0`, también configurable en `project/borag.mk`). Al salir se llama a `lockstore_save_prefs()`:

- si el almacén es escribible, la UI indica `Settings persist across reboots`;
- si la flash es de solo lectura o no se puede escribir, la UI indica `Session mode (flash read-only)` y los cambios solo valen para la sesión actual.

### 6.2 RTC, hora local y zona horaria

- `rtc_get_time()` interpreta el RTC como **UTC**.
- El offset local (`tz_offset_min`) se aplica **solo al mostrar** la hora; nunca se modifica el RTC.
- `struct novalk_prefs` incluye, entre otros:
  - `clock_12h`: `0` = 24 h por defecto; `1` = 12 h;
  - `tz_offset_min`: `-480` por defecto (UTC-08:00), rango `-720..+840`, paso de 30 min;
  - tema, brillo, hápticos, timeout de autoarranque, diagnósticos y récords de juegos.
- Los helpers `nova_time_local()`, `nova_fmt_clock()` y `nova_fmt_tz()` (`nova_gfx.c/.h`) se usan en la barra de estado, el widget principal, la cabecera de bloqueo, la app Clock, Info y los diagnósticos.
- La persistencia usa `PREFS_MAGIC` `PRF2` y migra automáticamente desde `PRF1`.

### 6.3 Refresco en Fastboot

- `novalk_fastboot_ui_tick()` se ejecuta como mínimo cada ~400 ms, invocado desde las esperas de 500 ms de Fastboot. Solo repinta la barra de estado si cambia el minuto o las prefs.
- La consola de actividad registra comandos y transferencias, con refresco limitado a ~80 ms para no saturar el bus de pantalla.

---

## 7. Bloqueo de arranque y `lock_store`

### 7.1 Modalidades y UI

- Métodos: **PIN** y **PATTERN**.
- La UI (`lock_ui.c`) dibuja teclado PIN 3x4 (`1`..`9`, `DEL`, `0`, `OK`) o patrón de nodos, con cabecera de reloj local y crédito del proyecto.
- Si hay touch, se usa la entrada táctil; si falla o no hay touch, se cae a entrada por teclas (`g_keys_only`).
- Un PIN/patrón demasiado corto muestra `Too short`.
- `novalk_lock_check()` protege el arranque de recovery/factory y `fastboot continue`; `novalk_lock_gate()` protege el menú de arranque.
- El menú `Security` permite configurar/verificar el bloqueo. La verificación usa `VERIFY_TRIES=5`; si se agotan los intentos se muestra `TOO MANY TRIES` / `Nothing was changed`.

### 7.2 Formato persistente

`lock_store.c` guarda el estado en dos slots alternos de 512 bytes al final de `lk_a` y `lk_b` (con fallback a `lk`). Cada `struct lock_rec` contiene:

| Campo | Tamaño / valor |
|:---|:---|
| `magic` | `NVLK` (`0x4b4c564e`) |
| `version` | `1` |
| `seq` | Secuencia de escritura |
| `enabled` | Bloqueo activo/inactivo |
| `type` | PIN o PATTERN |
| `fail_count` | Fallos acumulados |
| `salt` | 16 bytes aleatorios |
| `hash` | 32 bytes derivados del credencial |
| `pad` | 440 bytes, incluye las preferencias |
| `crc` | CRC32 en los últimos 4 bytes del registro |

Validaciones y protección:

- Se valida la cabecera MTK (`0x58881688`) y el tamaño de la imagen antes de usar los slots.
- La partición debe tener al menos 256 KiB (`MIN_PART_SIZE`) y se exige una zona en blanco de 8192 bytes (`BLANK_GUARD`) delante de los slots.
- La escritura alterna slot A/B con lectura de verificación (readback).
- La comparación del hash se hace en tiempo constante.

### 7.3 Derivación del credencial

La derivación (`derive()`) es:

1. `hdr = { 'N', type, strlen(cred) }`.
2. SHA-256 sobre `hdr || cred || salt` (16 bytes).
3. 4096 rondas adicionales (`KDF_ROUNDS=4096`) de SHA-256 sobre `(salida_anterior || salt)`.

No se guarda el PIN/patrón en claro, solo `salt` y `hash`.

### 7.4 Fallos y lockout

- `lockstore_save_prefs()` actualiza siempre `cur_prefs` en RAM y devuelve `-1` si no puede escribir en flash.
- `FREE_TRIES=5`: a partir de 5 fallos acumulados, el siguiente intento debe esperar `wait_seconds(fail_count) = min(30 * (fails - 4), 600)` segundos (`MAX_WAIT_S=600`): 30 s con 5 fallos, 60 s con 6, hasta un máximo de 600 s.
- El contador de fallos se persiste en el registro, por lo que el lockout sobrevive a un reinicio si el almacén es escribible.
- En modo de sesión/flash de solo lectura, las preferencias y el estado de bloqueo no persisten.

---

## 8. Interfaz Fastboot

`platform/common/boot_menu/fastboot_ui.c` sustituye la pantalla Fastboot clásica por una UI táctil:

- **Cabecera:** `FASTBOOT`, subtítulo `USB FASTBOOT` y crédito exacto `Developed by Puszek/elmendezz`.
- **Filas de estado:**
  - `BOOTLOADER` -> `UNLOCKED` / `LOCKED`
  - `SERIAL`
  - `PRELOADER`
  - `MEMORY` -> `N MB LPDDR`
  - `CHIPSET` -> `MT6765  0x… / 0x…`
  - `BATTERY`
  - `MENU LOCK` -> `DISABLED` / `PIN` / `PATTERN`
- **Estado USB:** `USB HOST CONNECTED` / `WAITING FOR USB CABLE`; segunda línea `Ready for fastboot commands` / `Connect phone to PC via USB`.
- **Consola de actividad:** `ACTIVITY CONSOLE`, 3 líneas; placeholders iniciales `> fastboot devices` y `> fastboot oem cosmic-info`. Registra comandos (`fb_log_add`) y eventos de transferencias.
- **Botones táctiles:** `SYSTEM`, `RECOVERY`, `POWER OFF`.
  - `SYSTEM`: limpia bit 13 y recovery y ejecuta `mtk_arch_reset(1)`.
  - `RECOVERY`: marca `Set_RTC_Recovery_Mode(1)` y bit 13, y ejecuta `mtk_arch_reset(1)`.
  - `POWER OFF`: ejecuta `rtc_bbpu_power_down()`, espera y ejecuta `mtk_arch_reset(0)`.
- **Hilo táctil propio:** protegido con `g_busy` y `FB_IDLE_MS=3000`.
- **Transferencias:** la UI muestra `TRANSFERRING`, progreso `Transferring X MB / Y MB (N%)`, velocidad/tiempo `Speed X.X MB/s  Time X.X s`, final `COMPLETE` + `Transfer complete X MB`, o `FAILED` + `Failed X MB / Y MB: msg`.
- **Reloj:** la barra de estado se refresca con `novalk_fastboot_ui_tick()` al cambiar de minuto o de preferencias.
- **Gatito:** `novalk_fastboot_ui_cat()` dibuja un gatito pixel-art en pantalla durante 5 s con el texto `meow` y vuelve a la UI Fastboot. También existe el comando `fastboot oem cat`.

---

## 9. Comandos OEM

Todos los comandos están registrados en `target/borag/fastboot_oem_commands.c` y se invocan con `fastboot oem <comando> [argumentos]`.

| Comando | Descripción |
|:---|:---|
| `fastboot oem cosmic-info` / `oem novalk-info` | Información del port y del sistema; incluye el crédito `Developed by Puszek/elmendezz` |
| `fastboot oem battery` | Estado de la batería |
| `fastboot oem rtc-info` | Información del RTC |
| `fastboot oem backlight [10-100]` | Sin argumento consulta el brillo; con argumento lo fija entre 10 y 100. Fuera de rango responde `range must be 10..100` |
| `fastboot oem reboot-menu` | Solicita reiniciar al menú de arranque |
| `fastboot oem lcm-info` | Muestra el LCM activo, los probes DJ/BOE y el valor de `0xf6` |
| `fastboot oem touch-debug` | Utilidad de depuración táctil |
| `fastboot oem touch-cal` | Utilidad de calibración táctil |
| `fastboot oem dtbo-touch` | Utilidad táctil relacionada con DTBO |
| `fastboot oem touch-wizard` | Wizard con 11 objetivos numerados; `VOL+` permite saltear. Dibuja una cruz roja en el punto reportado y al final imprime por Fastboot un ajuste por mínimos cuadrados `raw -> target` |
| `fastboot oem touch-range` | Muestra el sobre raw observado (`min_x..max_x`, `min_y..max_y`, frames/touch_frames) y un mapeo sintético de `raw_y` cada 100 hasta `TPD_PANEL_HEIGHT` |
| `fastboot oem touch-range-ui` (alias `fastboot oem touch-live:live`) | Versión en pantalla del rango táctil en vivo |
| `fastboot oem touch-dump` | Espera un toque (`WAIT FOR TOUCH`) y vuelca 72 bytes en 3 líneas de 24 bytes; usa la ruta Chipone |
| `fastboot oem touch-tcs` | Consulta/volcado de información TCS |
| `fastboot oem touch-para` | Sin argumentos lee `0x8000..0x8180` en pasos de 64 con 64 bytes; subcomandos `fwload`, `r reg len`, `w reg bytes` y `cmd val` |
| `fastboot oem cat` | Muestra el gatito ASCII; en pantalla usa el gatito pixel-art de 5 s |

Los comandos interactivos toman pantalla/táctil y devuelven el control a Fastboot al finalizar. La salida de texto se entrega mediante `fastboot_info`/`fastboot_okay`/`fastboot_fail`.

---

## 10. Táctil, firmware y diagnóstico

### 10.1 Selección de transporte

`tpd_init()` lee el ID de LCM y decide el transporte:

- si `strstr(lcm, "ft8006s")` coincide, usa **FocalTech**;
- en caso contrario, usa **Chipone** en este port.

No hay reintento con el otro transporte ni fallback si el ID de LCM es incorrecto. Un LCM mal detectado implica que el touch no responderá.

### 10.2 Chipone ICNL9911C

- Usa el firmware adjunto precargado y solo ejecuta la descarga si el chip está silencioso o devuelve todo ceros.
- `CTS_RETRY=3`.
- Verifica integridad con CRC-32/MPEG-2 (polinomio `0x04C11DB7`) y CRC-16 (polinomio `0x8005`).
- El bus es SPI2 a 4 MHz en LK, modo 0, CS0.

### 10.3 FocalTech FT8006S-AN

- Arranca por el boot ROM del chip (`0x55`/`0xAA`) y sube el firmware a RAM en `0xD00000`.
- `FTS_FW_BOOT_TRIES=50` y `FTS_BRINGUP_TRIES=3`.
- Sondea el registro `0x01` para puntos de contacto; IDs de sondeo `0xA3`/`0x9F`.
- Usa CRC Kermit y admite hasta 10 puntos.
- El bus es SPI2 a 4 MHz en LK (9.6 MHz en el kernel para esta variante), modo 0, CS0.

### 10.4 Mapeo y lectura

- `tpd_map_point()` es identidad en este port (`TPD_SWAP_XY=0`, offsets 0, escala 1/1); FocalTech omite los fixups de mapeo.
- `tpd_read()` valida el rango 720x1600 y registra el sobre raw observado.
- `tpd_diag_line()` devuelve 3 líneas con etapa, código de error y contadores; se usa en el overlay del menú de arranque y en diagnósticos.

### 10.5 Diagnóstico

- El overlay táctil en el menú de arranque está controlado por `NOVALK_TOUCH_DIAG` (define por defecto `0` en `project/borag.mk`) y puede activarse en compilación con:

  ```
  DEFINES += NOVALK_TOUCH_DIAG=1
  ```

- En tiempo de ejecución se puede activar desde Settings -> `Boot Touch Diag`.
- La app **Diag** ofrece canvas táctil, test de display con 7 modos y pruebas de hardware/teclas/hápticos.
- Con UART de depuración activa (`DEBUG=2`, `WITH_DEBUG_UART=1`) los eventos táctiles se registran con el prefijo `tpd:`.
- Comandos útiles de campo: `oem lcm-info`, `oem touch-range` (sobre raw), `oem touch-wizard` (alineación), `oem touch-dump` y `oem touch-para`.

---

## 11. Entrada, teclas y hápticos

`platform/common/boot_menu/nova_input.c/.h` unifica touch y teclas:

- Eventos: `NEV_TAP`, `NEV_RELEASE`, `NEV_VOLUP`, `NEV_VOLDN`, `NEV_PWR`, `NEV_SWIPE_*`.
- `SWIPE_THRESHOLD=56` píxeles y `RELEASE_FRAMES=4` para debounce.
- Fallback de navegación por `VOL+`, `VOL-` y `POWER`.
- Hápticos no bloqueantes mediante el PMIC MT6357:
  - `PMIC_RG_VIBR_VOSEL` = `2V8` (`0x9`) y `PMIC_RG_LDO_VIB_EN`;
  - pulso máximo de 120 ms, tick de 16 ms;
  - confirmación de 28 ms;
  - error con doble pulso.
- El estado de hápticos se puede activar/desactivar desde Settings y se guarda en preferencias.

---

## 12. Configuración del objetivo y build

### 12.1 `project/borag.mk`

Definiciones principales del objetivo:

- `CUSTOM_LK_LCM` con los tres LCM: DJ, BOE y FT8006S/JZ.
- `MTK_TPD_SUPPORT=yes`, `MTK_SPI_SUPPORT=yes`, `MTK_TPD_CHIPONE=yes`.
- `BOOT_LOGO=hdplus1600`.
- `NOVALK_BACKLIGHT_DBV_MAX=255`.
- `DEBUG=2` y `WITH_DEBUG_UART=1`.
- Serial tomado del código de barras del equipo.
- `MTK_AB_OTA_UPDATER=yes`, AVB/verified boot, cargador MT6370 y SCP/SSPM.
- `DEFINES += NOVALK_TOUCH_DIAG=0`, `DEFINES += BORAG_VOLDN_FASTBOOT` y `DEFINES += NO_POWER_OFF=y`.

### 12.2 Scripts y toolchain

- `scripts/setup_wsl_env.sh` instala las dependencias de host (incluidas las de 32 bits) y clona el toolchain AOSP en el commit `e9b2ab0932573a0ca90cad11ab75d9619f19c458`.
- `scripts/build_borag.sh`:
  - usa `TOOLCHAIN_DIR=~/gcc-toolchain`, `python=python2` / `PYTHON=python2`;
  - ejecuta `make "$PROJECT"` tolerando advertencias/fallos de firma;
  - exige que exista `build-$PROJECT/lk-bin.img`;
  - verifica la línea `borag: dtb idx = 0` en la salida del build.
- Builds equivalentes:

  ```sh
  ./scripts/setup_wsl_env.sh
  ./scripts/build_borag.sh
  # o:
  make borag TOOLCHAIN_PREFIX=~/gcc-toolchain/bin/arm-linux-androideabi-
  make rmx2180 TOOLCHAIN_PREFIX=~/gcc-toolchain/bin/arm-linux-androideabi-
  ```

### 12.3 Artefactos

El conjunto de artefactos del proyecto y del CI es:

- `lk.img`
- `lk-bin.img`
- `lk-dtb.img`
- `lk-verified.img`
- `lk-sign.img`
- `lk-no-mtk-header.bin`

Las claves de firma están en `certs/` (`IMG_AUTH_KEY.ini` para `SignTool.sh`/`SignTool`, `VERIFIED_BOOT_IMG_AUTH_KEY.ini` para `SignTool_2048`): `SignTool.pl` aplica dos capas — verified boot → `lk-verified.img`, y secure download → `lk-sign.img`. El fallo histórico en `./scripts/sign/SignTool.pl` (línea 138) no era por falta de claves, sino porque `SignTool`/`SignTool_2048` se guardaban en git sin bit ejecutable (100644) y ningún script les hacía `chmod +x`: morían con exit 126 («Permiso denegado»). Ahora están en git como 100755 y `build_borag.sh`, `setup_wsl_env.sh` y el CI hacen `chmod +x` sobre ambos. Nota: que la firma sea criptográficamente válida (la herramienta se autoverifica) no garantiza que el preloader del dispositivo acepte `lk-sign.img`; el artefacto probado para flashear sigue siendo `lk.img`.

### 12.4 Integración continua

`.github/workflows/build.yml` se ejecuta en `ubuntu-22.04` con una matriz `borag` / `rmx2180`:

- ejecuta `make ... || true`;
- comprueba `borag: dtb idx = 0` y, para `rmx2180`, `C21/20701: PCB_ID high`;
- publica/declara los seis artefactos anteriores.

### 12.5 Flasheo y prueba

Para probar el port se utilizó únicamente la ranura `lk_a`:

```sh
fastboot flash lk_a build-borag/lk.img
```

Es normal ver antes del envío un mensaje benigno similar a:

```
Fetching super ... FAILED (remote: 'unknown command')
```

y a continuación la confirmación de escritura de `lk_a` (`Sending/Writing 'lk_a' OKAY`). No se requiere ni se debe tocar `boot`, `recovery`, `vbmeta` o el kernel para este port.

---

## 13. Pruebas realizadas y limitaciones conocidas

### Pruebas realizadas

- Arranque y UI en dos unidades físicas:
  - una unidad con panel/touch Chipone ICNL9911C (LCM BOE);
  - una unidad con panel/touch FocalTech FT8006S.
- Slot `a` (`lk_a`) en ambas.
- Reloj RTC en Fastboot: se observó `Clock prefs: tz=UTC-08:00 12h=1` y el refresco al cambiar de minuto.
- Consola Fastboot: se registraron eventos de transferencia (`Transferring`, `Transfer complete`) y se reflejaron en la UI de actividad.
- Se documentaron los flujos de arranque, menú, apps, bloqueo, Fastboot y touch a partir del código del port.

### Limitaciones y avisos

- **Sin fallback de transporte táctil:** si el ID de LCM no coincide con el panel real, el touch no funciona; no se prueba el otro bus.
- **Variante DJ:** el driver `ontim_icnl9911c_hdplus_dsi_vdo_dj` está incluido, pero las pruebas físicas realizadas corresponden a BOE/ICNL9911C y FT8006S; no hay una unidad DJ documentada en estas pruebas.
- **Solo `lk`:** el port no modifica boot/recovery/vbmeta/kernel ni pretende sustituirlos.
- **Firma:** las claves están en `certs/`; si `SignTool.pl` falla (línea 138), casi seguro faltan los bits ejecutables en `scripts/sign/SignTool*` o las libs i386. Firma válida ≠ arranque probado: flashear solo `lk.img`.
- **Flash de solo lectura:** si no se puede escribir en `lk_a`/`lk_b`, prefs, récords y bloqueo funcionan solo en la sesión actual (`Session mode (flash read-only)`).
- **RTC en UTC:** cambiar la zona horaria no cambia el RTC; el offset solo afecta la visualización.
- **Mensaje de Fastboot:** `Fetching super ... FAILED (remote: 'unknown command')` al flashear `lk_a` es benigno y no indica un fallo de la escritura de `lk_a` si luego aparece `OKAY`.

---

## 14. Historial de cambios del port

| Commit | Resumen |
|:---|:---|
| `e20043f` | Port inicial de CosmicLK a Motorola Moto E22 (`borag`) con pantalla y touch ICNL9911C |
| `ac0b70e` | Añade pantalla/touch FocalTech FT8006S, Fastboot de arranque y correcciones de lock/Fastboot |
| `9a7bf5e` | Correcciones de selección de panel/firmware BOE y mapeo táctil |
| `6d455cf` | Correcciones de manejo de RTC y UI/consola de transferencias Fastboot |
| `3797208` | Formato de reloj de 12 h y ajustes de zona horaria |
| `5684745` | Registro de actividad de transferencias en la consola Fastboot |

---

## 15. Créditos

- **CosmicLK:** desarrollado por **Puszek/elmendezz** (`Developed by Puszek/elmendezz`).
- **Base original:** NovaLK, con agradecimiento a su desarrollador original.
- El port mantiene el crédito visible en la UI del bootloader, en el README y en la salida de los comandos OEM de información.
