<div align="center">

[🇬🇧 English](README.en.md) · [🇫🇷 Français](README.fr.md) · [🇨🇳 简体中文](README.zh.md) · [🇩🇪 Deutsch](README.de.md) · [🇪🇸 Español](README.es.md) · [🇮🇹 Italiano](README.it.md)

# GoldenBridge

**Desarrollado y mantenido por Gabriel VIENNE y Arcadia Contributors**

Proyecto experimental de parches de macOS para Mac Intel no compatibles, incluidos los modelos T1 y T2.

</div>

## Estado de Golden Gate

La compatibilidad híbrida con Golden Gate 27 es experimental e incompleta. Actualmente, el proyecto no genera un instalador de Golden Gate arrancable ni listo para flashear, y los parches posteriores a la instalación todavía no están preparados. No utilices la carga experimental como instalador ni borres un disco para este modo. Consulta [HANDOFF_GOLDENGATE.md](HANDOFF_GOLDENGATE.md) para conocer el estado técnico y el trabajo pendiente.

Estado actual de macOS 27 Golden Gate:
- Núcleo híbrido Darwin 27.2.0 + T2 (`j214kap`) + APFS (`is_arv_enabled=0`) + cachés dyld (`x86_64h`/`arm64e`): funcionales en el arranque.
- Emulación en espacio de usuario `hao-runtime` (`arm64e` -> `x86_64`): **3/9 demonios críticos validados hasta `main()`** (`launchd`, `xpcproxy`, `syslogd`), 6 demonios en resolución (`opendirectoryd`, `securityd`, `cfprefsd`, `distnoted`, `WindowServer`, `loginwindow` — ciclo de recorrido de clases de `libobjc`).
- Estado: **Experimental** (no usar en un volumen de producción).

Las funciones existentes de parches y generación EFI de GoldenBridge para versiones compatibles de macOS son independientes de este trabajo inacabado de Golden Gate. La compatibilidad depende del modelo de Mac. Haz una copia de seguridad antes de modificar el sistema o el arranque.

## Instalar GoldenBridge

Utiliza un paquete de lanzamiento solo cuando lo publiquen los responsables del proyecto. Verifica su suma de comprobación con [CHECKSUMS.md](CHECKSUMS.md). Esta copia del código fuente no incluye un instalador de Golden Gate validado.

## Idiomas

La interfaz de la aplicación está disponible en inglés, francés, chino simplificado, alemán, español e italiano. Ve a **Ajustes → App → Idioma** y reinicia GoldenBridge para aplicar el cambio. Este README está disponible en los seis idiomas mediante los enlaces anteriores.

## Compilar desde el código fuente

Consulta [SOURCE.md](SOURCE.md) y [BUILD-FROM-SOURCE-STEP-BY-STEP.md](BUILD-FROM-SOURCE-STEP-BY-STEP.md).

## Licencia

Consulta [LICENSE.txt](LICENSE.txt) y [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).
