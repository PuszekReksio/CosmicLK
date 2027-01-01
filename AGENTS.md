# CosmicLK — guía para agentes

Bootloader LK (fork de NovaLK) para MediaTek. Objetivo principal: `borag`
(Moto E22 XT2239, MT6765). Segundo objetivo mantenido: `rmx2180` (Realme C21).
Detalle del port: `docs/BORAG.md`. Resumen: `README.md`.

## Flujo obligado: editar en Windows, compilar en el servidor Ubuntu

Este repo **no compila en Windows** (make/bash/toolchain ARM 4.9/python2). Nunca
des por bueno un cambio sin compilarlo en el servidor.

- Servidor SSH: alias `ubuntu-server-casa`, copia canónica `~/CosmicLK-rel`
  (rama `main`). **No** usar `~/CosmicLK` del servidor: es la rama experimental
  `display-test`, salvo que el usuario pida explícitamente esa rama.
- Toolchain ya instalado en el servidor: `~/gcc-toolchain/bin/arm-linux-androideabi-`.

Sync por git (push aquí + pull allí), nunca copiar el árbol a mano:

```sh
# en D:\CosmicLK: editar, revisar con git status/diff y commitear
git push origin main
# en el servidor:
cd ~/CosmicLK-rel && git fetch origin && git status --short --branch
git pull --ff-only origin main        # solo si está limpio y solo detrás
./scripts/build_borag.sh              # borag; o: make borag TOOLCHAIN_PREFIX=~/gcc-toolchain/bin/arm-linux-androideabi-
```

- Si el servidor tiene cambios locales o divergencia: **parar y avisar**.
  Nada de `reset --hard`, force-push ni pisar la copia del servidor.
- No subir artefactos: `build-*/` ya está en `.gitignore`.

## Verificación (no hay tests/lint/typecheck host para estos targets)

La verificación es compilar en el servidor + comprobar el artefacto. No existe
suite ejecutable en host; `app/tests/` es legacy de LK on-device, no se usa aquí.

- Éxito borag: existe `build-borag/lk-bin.img` y contiene el marcador
  `borag: dtb idx = 0` (`scripts/build_borag.sh` ya lo exige).
- Éxito rmx2180: existe `build-rmx2180/lk-bin.img` con `C21/20701: PCB_ID high`.
- Firma MediaTek: las claves **sí** están en `certs/` (`IMG_AUTH_KEY.ini`,
  `VERIFIED_BOOT_IMG_AUTH_KEY.ini`); `SignTool.pl` genera `lk-verified.img`
  (capa 1, `SignTool_2048`) y `lk-sign.img` (capa 2, `SignTool.sh`/`SignTool`).
  El fallo histórico en `SignTool.pl:138` era el **bit ejecutable**, no las
  claves: ambos binarios están en git como 100755 y los scripts/CI además
  hacen `chmod +x`. Si `make` vuelve a morir ahí, revisar exec bits y libs
  i386 (`/lib/ld-linux.so.2`) en ese host. Ojo: firma criptográficamente
  válida ≠ aceptada por el preloader del dispositivo; el artefacto de
  flasheo probado sigue siendo `lk.img` (ver gotchas).
- Artefactos: `lk.img`, `lk-bin.img`, `lk-dtb.img`, `lk-no-mtk-header.bin`,
  `lk-verified.img`, `lk-sign.img`. Salen en `build-<proyecto>/`.
- CI (`.github/workflows/build.yml`, ubuntu-22.04): matriz `borag`/`rmx2180`,
  mismos marcadores. Si compila en el servidor, debe compilar en CI.

```sh
./scripts/setup_wsl_env.sh   # solo en Ubuntu/WSL nuevo: deps + python2 + toolchain AOSP fijado
make rmx2180 TOOLCHAIN_PREFIX=~/gcc-toolchain/bin/arm-linux-androideabi-
make spotless                # borra todos los build-*/
```

Notas de entorno:

- En `ubuntu-server-casa` **no hay `python2`** (`python` es python3) y aun así
  `borag` compila: `platform/mt6765/rules.mk` pone `USE_DTB_NO_DWS=yes` y se
  salta drvgen (el único consumidor de `python` en el build de estos targets).
  Si tocas drvgen/ptgen o un target sin DTB, hace falta el entorno python2 de
  `scripts/setup_wsl_env.sh`/CI antes de compilar.
- `scripts/build_borag.sh` ya hace `chmod +x scripts/mkimage scripts/*.sh`;
  en un checkout nuevo de Windows esos permisos se pierden (error 126).

## Cómo está cableado el build

- `make borag` lo despacha el `makefile` raíz: incluye `project/borag.mk`
  (define `TARGET`, `PLATFORM`, `MODULES`, `DEFINES`), luego
  `target/<TARGET>/rules.mk`, `platform/<PLATFORM>/rules.mk` y los módulos.
  Cada `project/<nombre>.mk` es un target distinto; la mayoría son legacy MTK
  sin mantener. Solo `borag` y `rmx2180` están en CI.
- `project/borag.mk`: flags clave `NOVALK_TOUCH_DIAG=0` (diagnóstico táctil en
  pantalla; `=1` solo para bring-up), `NOVALK_DEBUG ?= 0` (producción oculta
  Logs/Wi-Fi/INSPECT y comandos OEM debug; se activa con
  `NOVALK_DEBUG=1 ./scripts/build_borag.sh`), `DEBUG=2` + UART.
- El brillo no es uniforme: borag usa DBV máx 255 (`NOVALK_BACKLIGHT_DBV_MAX=255`),
  rmx2180 usa 4095. No unificar sin leer el driver LCM de cada panel.

## Dónde va cada cosa

| Área | Ruta |
|---|---|
| UI CosmicOS (launcher, menú, apps, juegos) | `platform/common/boot_menu/` (`novaos.c`, `boot_menu.c`, `nova_apps_*.c`, `snake.c`, `pacman.c`) |
| Compositor/temas e input/hápticos | `platform/common/boot_menu/nova_gfx.c`, `nova_input.c` |
| Bloqueo y prefs persistentes | `platform/common/boot_menu/lock_store.c`, `lock_ui.c` |
| UI Fastboot | `platform/common/boot_menu/fastboot_ui.c` |
| Comandos OEM borag | `target/borag/fastboot_oem_commands.c` |
| Touch SPI2 | `platform/common/touch/tpd.c`, `tpd_chipone_spi.c`, `tpd_focaltech_spi.c` |
| Config de target | `project/borag.mk`, `project/rmx2180.mk` |

Gotchas de código:

- El código conserva prefijos históricos `nova_*`/`NOVALK_*` aunque la UI se
  llame CosmicLK/CosmicOS. No renombrar en masa.
- Touch borag **sin fallback**: `tpd_init()` elige transporte solo por
  `strstr(lcm, "ft8006s")`; un LCM mal detectado = touch muerto, sin reintento.
- Lo específico de Realme C21 va gateado tras `C21_OPLUS_FIXUPS`; no filtrarlo
  a borag ni al revés.
- Solo se toca la partición `lk` (probado en `lk_a`). Nunca flashear ni pedir
  flashear `boot`/`recovery`/`vbmeta`/kernel para probar este port.
  El `Fetching super ... FAILED (remote: 'unknown command')` previo a un
  `fastboot flash lk_a` es benigno si después aparece `OKAY`.
