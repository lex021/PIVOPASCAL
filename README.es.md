# VODKA para GTX 10 (Pascal)

[English](README.md) · [Português](README.pt-BR.md) · **Español** · [Русский](README.ru.md) · [简体中文](README.zh-CN.md)

VODKA es un fork para Windows x64 de `larp`, una capa de compatibilidad de Xbox Series. **Este fork permite que funcione en tarjetas NVIDIA GeForce GTX 10 (Pascal)**, a las que les faltan tres funciones que la capa necesita: mesh shaders, coordenadas baricéntricas en shaders (shader barycentrics) y ray tracing inline (DXR 1.1). Es VODKA v0.5.5 más las rutas alternativas para GTX 10 que se describen más abajo.

**Este repositorio no contiene archivos del juego, código del juego, recursos del juego, partidas guardadas, cachés ni binarios de SDK propietarios.** Tú aportas tu propia copia del título de Xbox Series. El proyecto no está afiliado ni respaldado por el desarrollador ni por la editora del juego.

**Estado: probado en una sola PC** (GTX 1080 8 GB, driver 582.78, Core i5-12400F, 32 GB de RAM, Windows 11, perfil Series S). Ahí se jugó durante horas. Otras tarjetas GTX 10 deberían tomar la misma ruta, pero nadie las ha probado todavía. Los reportes son bienvenidos en Issues.

---

## Qué esperar en una GTX 1080

| | Medido en la PC de prueba |
|---|---|
| Tasa de cuadros, escenas ligeras | unos 24–30 FPS |
| Tasa de cuadros, escenas cargadas | unos 16–25 FPS |
| Primer inicio (caché de shaders vacía) | unos 20 minutos, una sola vez |
| Inicios posteriores | de 12 segundos a cerca de un minuto |

Son cuadros renderizados reales: perfil Series S, salida a 1920×1080, escalado FSR en modo rendimiento. La generación de cuadros FSR 2× duplica los cuadros mostrados y cuesta unos 4 ms por cuadro real.

- **Los efectos de ray tracing están desactivados.** Todos los rayos fallan, así que no hay sombras ni oclusión con ray tracing. Las pasadas igual se ejecutan y escriben un resultado definido.
- **Memoria de video:** Series S usó unos 6.5–6.7 GB de los 8 GB de la tarjeta. La ruta alternativa en sí ocupa unos 900 MB de eso.
- **RAM:** el proceso usó unos 20 GB. Un archivo de paginación grande ayuda (el PC Setup de VODKA pide un límite de confirmación (commit limit) de al menos 36 GB).

## Jugar, paso a paso

No hace falta saber programar, y no hay nada que ejecutar como administrador. No se instala nada: el programa, lo que descarga, tus partidas guardadas y la caché de shaders se quedan todos en una sola carpeta.

### Lo que necesitas

- Una tarjeta GTX 10 y un driver de NVIDIA reciente. Se probó con 8 GB; las tarjetas con menos memoria no se han probado.
- Windows 10 u 11, de 64 bits (solo se probó Windows 11). Se probó con 32 GB de RAM, y el juego usó unos 20 GB de ellos. Con 16 GB, deja el archivo de paginación de Windows con su valor predeterminado (*Tamaño administrado por el sistema*) y mantén al menos 20 GB libres en la unidad C:, o el juego puede cerrarse cuando se acabe la memoria.
- El [runtime de Microsoft Visual C++ 2015–2022 x64](https://aka.ms/vs/17/release/vc_redist.x64.exe). La mayoría de las PC ya lo tienen; el script de inicio te avisa si la tuya no lo tiene.
- Tu propia copia de la versión **Xbox Series** del juego, como archivos en una carpeta de esta PC: la carpeta que contiene `MicrosoftGame.config`. La versión de PC del juego no funciona con esto.
- Unos 6 GB libres en la unidad de la carpeta que elijas más abajo (la caché de shaders ocupa unos 5 GB), y conexión a internet la primera vez.

### Pasos

1. Abre [Releases](https://github.com/CrazzyScorpion/vodka-gtx10/releases) y, en **Assets** de la versión más reciente, haz clic en **`vodka-gtx10-win64.zip`**. No en **Source code (zip)**: ese no trae `vodka.exe`.
2. Haz clic derecho en el zip, elige **Propiedades**, marca **Desbloquear** en la parte de abajo y haz clic en **Aceptar**. Así Windows no bloquea los archivos que contiene. Si no aparece **Desbloquear**, sáltate este paso.
3. Haz clic derecho en el zip, elige **Extraer todo…**, escoge una carpeta propia, como `C:\Games\vodka-gtx10`, y haz clic en **Extraer**. No dentro de la carpeta del juego, ni en `C:\Program Files` (el programa escribe en su propia carpeta), ni en las carpetas Escritorio o Documentos si OneDrive hace copia de seguridad de ellas.
4. Abre esa carpeta y haz doble clic en **`start-gtx10.cmd`**. Si Windows muestra **Windows protegió su PC** (*Windows protected your PC*), haz clic en **Más información** y luego en **Ejecutar de todas formas** (eso pasa si te saltaste el paso 2). Se abre una ventana negra. La primera vez, el script:
   - descarga el runtime de Direct3D 12, FSR y SDL3 de sus creadores y los verifica;
   - pide el juego (`Choose the game: in the window that opens, go to the game's folder and open MicrosoftGame.config.`). En la ventana que se abre, ve a la carpeta del juego y abre **`MicrosoftGame.config`** (Windows puede mostrarlo como *MicrosoftGame*). A partir de él, el script encuentra el `.exe` del juego y lo guarda en `game-path.txt` para recordarlo;
   - escribe la configuración que se probó en una GTX 1080 (ver la siguiente sección).
5. Espera. **El primer inicio compila shaders durante unos 20 minutos** con la CPU de 6 núcleos de la PC de prueba, y más con menos núcleos, mientras se ve la pantalla de inicio. No está congelado: el Administrador de tareas (**Ctrl+Shift+Esc**) muestra `vodka.exe` ocupado. Los inicios posteriores tardan de unos 12 segundos a cerca de un minuto.
6. Juega. **F10** abre la configuración y **F9** muestra la tasa de cuadros. Deja la ventana negra abierta mientras juegas: cerrarla cierra el juego. Puedes minimizarla. Cuando salgas del juego, pulsa una tecla para cerrarla.

### La configuración con la que empieza

| Opción | Dónde cambiarla | Valor | Por qué |
|---|---|---|---|
| Perfil de consola | lo fija el script | Series S | Series X agotó la memoria de la tarjeta de 8 GB en las pruebas |
| Resolución de salida | `start-gtx10.cmd` | 1920×1080 | |
| **Upscaler** (escalador), **Upscaler mode** (modo del escalador), **Upscaler sharpening** (nitidez del escalador) | F10, **Picture** (imagen) | FSR, performance (rendimiento), 0.3 | |
| **Frame generation** (generación de cuadros), **Frame generator** (generador de cuadros) | F10, **Picture** | 2x, FSR | Duplica los cuadros mostrados y cuesta unos 4 ms por cuadro real. Desactívala si sientes lentos los controles |
| **Frame-rate cap** (límite de cuadros por segundo) | F10, **Picture** | 60 | |
| **Texture detail** (detalle de texturas) | F10, **Picture** | 1 nivel más abajo | Deja espacio libre en la memoria de la tarjeta |
| **HDR10** | F10, **Picture** | off (desactivado) | |
| **Global illumination quality** (calidad de la iluminación global) | F10, **Untested** (sin probar) | medium (medio) | Con *low* (bajo) aparecían manchas oscuras parpadeantes |
| **Object detail distance** (distancia de detalle de los objetos), **Grass detail distance** (distancia de detalle de la hierba) | F10, **Untested** | 0.75, 0.5 | |
| **Sun shadow quality** (calidad de las sombras del sol), **Soft shadows** (sombras suaves), **Reflection quality** (calidad de los reflejos), **Volumetrics quality** (calidad de los efectos volumétricos), **Subsurface scattering** (dispersión subsuperficial) | F10, **Untested** | low (bajo) | |
| **Ray-traced sun shadows** (sombras del sol con ray tracing) y **local shadows** (sombras locales); **moving shadows** (sombras en movimiento) y **distant lights** (luces lejanas) | F10, **Untested** | low (bajo); off (desactivado) | En estas tarjetas los rayos siempre fallan |

En F10, **Left** y **Right** (izquierda y derecha) cambian entre sus páginas. F10 guarda lo que cambies en `data\<title id>\settings.ini` (`<title id>` es una carpeta con un nombre de 8 caracteres). El script escribe ese archivo solo cuando no existe: bórralo, y el siguiente inicio vuelve a escribir esta configuración.

La resolución de salida y otra opción de inicio están en `start-gtx10.cmd`. Para cambiar una, haz clic derecho en `start-gtx10.cmd` y elige **Editar** (en Windows 11, primero **Mostrar más opciones**). Borra `rem ` al principio de su línea y guarda con **Ctrl+S** (en algunos Windows en español, Ctrl+G):

- `set LARP_RESOLUTION=2560x1440`: otra resolución de salida. Debe ser una de 3840x2400, 3840x2160, 2560x1600, 2560x1440, 1920x1200, 1920x1080, 1680x1050, 1664x936, 1280x800 o 1280x720; las demás se ignoran.
- `set LARP_MESH_WINDOWS=12`: para una tarjeta de menos de 8 GB; libera unos 400 MB de la memoria de la tarjeta.

Tus partidas guardadas están en `data\`, la caché de shaders en `cache\` y el log en `logs\play.log`. Si mueves la carpeta entera, se conservan. Fuera de la carpeta, el driver de NVIDIA guarda su propia caché de shaders, como con cualquier juego. En una PC con dos tarjetas gráficas, el script también configura la preferencia de gráficos de Windows para que `vodka.exe` use la tarjeta NVIDIA (**Configuración > Sistema > Pantalla > Gráficos**). Si se ejecuta como administrador, `vodka.exe` además agrega a la configuración del driver de NVIDIA un perfil que da a sus shaders un área de memoria (heap) más grande. La GTX 1080 de prueba funcionó durante horas sin él, así que el script no pide permisos de administrador (consulta "¿Algo sale mal?").

## Compílalo tú mismo

Para desarrolladores, y para quien quiera revisar el código antes de ejecutarlo.

### 1. Lo que necesitas

- Lo que se enumera en "Jugar, paso a paso".
- [Rust](https://rustup.rs/) y Visual Studio Build Tools con la carga de trabajo **C++ x64** y el **Windows SDK**. El SDK trae `dxc.exe`, que compila los shaders de reemplazo. La versión de Rust está fijada en `rust-toolchain.toml`, y rustup la instala por sí solo.
- [Git](https://git-scm.com/).

### 2. Compilar

```powershell
git clone -b gtx10 https://github.com/CrazzyScorpion/vodka-gtx10
cd vodka-gtx10
cargo build --release --locked -p larp
```

Esto genera `target\release\vodka.exe` y los shaders de reemplazo en `target\shader-replace\`. Entre ellos está `target\shader-replace\no-rt\`, las pasadas de sombras sin ray tracing que necesita una tarjeta GTX 10.

### 3. Crea una carpeta desde la cual jugar

Elige una carpeta con permisos de escritura **fuera** de la carpeta del juego y fuera de la copia local del código fuente:

```powershell
$play = 'F:\vodka-gtx10'
New-Item -ItemType Directory -Force "$play\scripts" | Out-Null
Copy-Item target\release\vodka.exe, start-gtx10.cmd $play
Copy-Item scripts\get-runtimes.ps1, scripts\start-gtx10.ps1 "$play\scripts"
Copy-Item -Recurse target\shader-replace $play
```

Luego haz doble clic en `start-gtx10.cmd` en esa carpeta, como en el paso 4 de "Jugar, paso a paso".

### 4. Iniciarlo sin el script

Lo que hace `start-gtx10.cmd`, pero a mano:

```powershell
cd F:\vodka-gtx10
Set-ExecutionPolicy -Scope Process Bypass -Force
.\scripts\get-runtimes.ps1 -Components D3D12,FSR,SDL3
$env:LARP_FSR_PATH   = Join-Path $PWD.Path 'fsr'
$env:LARP_RESOLUTION = '1920x1080'
Start-Process .\vodka.exe -NoNewWindow -Wait `
  -ArgumentList 'run', '"F:\Games\Xbox Series Title\game_scarlett_master.exe"', '--execute', '--console', 'series-s', '--', '-skipToIIS' `
  -RedirectStandardOutput play.log -RedirectStandardError play-errors.log
```

- Reemplaza la ruta del juego por la tuya.
- `Set-ExecutionPolicy -Scope Process` permite que esta ventana de PowerShell, y solo esta, ejecute el script.
- `get-runtimes.ps1` descarga el runtime del Direct3D 12 Agility SDK (obligatorio), FidelityFX FSR (escalado y generación de cuadros) y SDL3 (controles DualShock y DualSense), y verifica sus hashes SHA-256. DLSS, Streamline y MFG-Unlocker necesitan una tarjeta RTX, así que no los incluyas.
- `--console series-s` es obligatorio en estas tarjetas, porque el valor predeterminado es Series X, que agotó la memoria de la tarjeta de 8 GB en las pruebas.
- Omite `-skipToIIS` para conservar el video de introducción.
- `play-errors.log` recibe los mensajes, advertencias y errores de la capa; `play.log`, solo sus primeras líneas.
- Las partidas guardadas y la caché de shaders van a `%LOCALAPPDATA%\larp\`, y la configuración empieza con los valores predeterminados de VODKA. Define `LARP_DATA_DIR` y `LARP_CACHE_DIR` para usar otras carpetas.

### El launcher gráfico

El launcher de VODKA (`vodka-launcher.exe`, compilado por `scripts\build-release.ps1`, que además necesita Node.js y pnpm) **no se probó** en una tarjeta GTX 10. Al leer su código, no se ve nada que bloquee estas tarjetas. Dos advertencias si lo usas:

- **No aceptes su oferta de actualización.** Instala el VODKA upstream, que no tiene soporte para GTX 10.
- Usa una sola forma de iniciar el juego por cada carpeta de caché. El launcher define otras variables, y alternar entre las dos hace que el siguiente inicio vuelva a describir sus pipelines, lo que tarda un buen rato esa vez.

## ¿Algo sale mal?

| Lo que ves | Qué hacer |
|---|---|
| "Windows protegió su PC" (*Windows protected your PC*) | Haz clic en **Más información** y luego en **Ejecutar de todas formas**. O desbloquea el zip antes de extraerlo (paso 2 de "Jugar, paso a paso"). |
| La ventana negra dice `The zip is not extracted` | Ciérrala, haz clic derecho en el zip, elige **Extraer todo…** e inicia `start-gtx10.cmd` desde la carpeta que se crea. |
| La ventana negra dice que falta el runtime de Visual C++ | Instálalo desde [este enlace](https://aka.ms/vs/17/release/vc_redist.x64.exe) y vuelve a iniciar. |
| La ventana negra dice que no se puede escribir en la carpeta, o que su ruta tiene `[` o `]` | Extrae el zip en una carpeta propia, como `C:\Games\vodka-gtx10`: no en `C:\Program Files`, y sin `[` ni `]` en su ruta. |
| La descarga falla | Revisa la conexión a internet y vuelve a iniciar `start-gtx10.cmd`. |
| No encuentra el juego, o dice que no hay `MicrosoftGame.config` | Elige la carpeta de la versión Xbox Series del juego, la que contiene `MicrosoftGame.config`. La versión de PC no funciona. Para volver a elegir el juego más adelante, borra `game-path.txt`. |
| La ventana negra dice `Windows did not let vodka.exe start` | Lo bloqueó un antivirus o el Control inteligente de aplicaciones (Smart App Control, Windows 11). A un antivirus se le puede indicar que permita `vodka.exe`. El Control inteligente de aplicaciones bloquea los programas que no están firmados, y este no lo está; mientras esté activado, esta compilación no puede ejecutarse. |
| Una laptop, o dos tarjetas gráficas, y el juego va muy lento | En **Configuración > Sistema > Pantalla > Gráficos**, `vodka.exe` debe estar en **Alto rendimiento** (la tarjeta NVIDIA). El script lo configura, pero compruébalo. |
| Se cierra de inmediato, o `logs\play.log` dice que no hay dispositivo D3D12 | `D3D12\D3D12Core.dll` debe estar junto a `vodka.exe`. Borra la carpeta `D3D12` y vuelve a iniciar: el script la descarga de nuevo. |
| El juego se cierra mientras juegas, y `logs\play.log` dice `device removed` | Dale a `vodka.exe` el perfil de NVIDIA, una sola vez: abre **Inicio**, escribe `cmd`, haz clic derecho en **Símbolo del sistema**, elige **Ejecutar como administrador**, escribe la ruta del `vodka.exe` de la carpeta seguida de `nvprofile`, por ejemplo `"C:\Games\vodka-gtx10\vodka.exe" nvprofile`, y pulsa Enter. Responde con una línea que dice que el ajuste ya está puesto o que se escribió. El launcher del VODKA original hace esto antes de cada inicio; la GTX 1080 de prueba no lo necesitó. |
| Se detiene al inicio y `logs\play.log` menciona `shader-replace` | La carpeta `shader-replace`, con su carpeta `no-rt`, debe estar junto a `vodka.exe`. Vuelve a extraer el zip. |
| Faltan las sombras de las luces | Falta `shader-replace\no-rt\`. Vuelve a extraer el zip. |
| El primer inicio tarda muchísimo | Es normal: unos 20 minutos una vez con una CPU de 6 núcleos, y más con menos núcleos. También vuelve a pasar después de actualizar el driver. |
| No aparece FSR en la configuración | La carpeta `fsr` debe estar junto a `vodka.exe`. Bórrala y vuelve a iniciar: el script la descarga de nuevo. Sin el script, define además `LARP_FSR_PATH` con esa carpeta, como en "Iniciarlo sin el script". |
| PowerShell dice que la ejecución de scripts está deshabilitada | Solo sin `start-gtx10.cmd`: ejecuta `Set-ExecutionPolicy -Scope Process Bypass -Force` en la misma ventana y luego el script otra vez. |
| Un control DualShock o DualSense no hace nada | `SDL3.dll` debe estar junto a `vodka.exe`. Los controles de Xbox funcionan sin él. |
| Triángulos puntiagudos o que faltan | No pongas `LARP_MESH_WINDOW_MIB` por debajo de 32 (ver más abajo). Si no es eso, abre un issue con `logs\play.log`. |
| Tirones o falta de memoria de video en una tarjeta de menos de 8 GB | Sin probar. Usa `LARP_MESH_WINDOWS=12` (ver "La configuración con la que empieza"), que libera unos 400 MB, y cierra overlays y navegadores. |

Cuando reportes un problema, indica qué tarjeta, driver, versión de Windows y perfil de consola usaste, y adjunta `logs\play.log`, o `logs\play-previous.log` si volviste a iniciar el juego después del problema: guarda el log de la partida anterior. Sin el script, adjunta `play.log` y `play-errors.log`.

## Cómo funciona

En una tarjeta sin estas funciones, VODKA elige las rutas alternativas por sí solo. Cada una se elige según lo que informa la tarjeta, no según su nombre.

- **Los mesh shaders se ejecutan como cómputo.** Un programa mesh se traduce como un compute shader que escribe sus vértices y triángulos en un búfer. Luego un vertex shader de paso directo (pass-through) de la capa los dibuja. Las ejecuciones se graban por lotes: todos los dispatches de un lote, una barrera y luego todas sus llamadas de dibujo. Las ejecuciones indirectas, cuyo tamaño solo conoce la tarjeta, reciben cada una una ventana de un búfer reservado (tiled).
- **La ruta híbrida.** Un programa mesh cuyos lanes trabajan de forma independiente se traduce, en cambio, dos veces: una pequeña pasada de cómputo que solo escribe un búfer de índices, y el programa en sí como vertex shader, dibujado de forma indexada. Los programas que no pueden usarla mantienen la ruta de cómputo completa.
- **Baricéntricas mediante una etapa de geometría.** Los pixel shaders que leen `SV_Barycentrics` o llaman a `attributeAtVertex` leen en su lugar entradas sustitutas. Las escribe un geometry shader de la capa, o el vertex shader de paso directo que está detrás de un programa mesh.
- **Ray tracing por debajo de DXR 1.1.** Ningún programa se traduce con ray queries. Cada prueba de nodo en el recorrido de un rayo falla, y los shaders de sombras de reemplazo usan sus compilaciones `no-rt`.
- **Mejoras de velocidad para estas tarjetas:**
  - Las tablas que los shaders leen en cada acceso viven en la memoria de la tarjeta cuando la CPU no puede mapearla (sin Resizable BAR ni GPU upload heaps).
  - Un solo dispatch escribe los encabezados de dibujo de un lote.
  - Las salidas mesh se guardan en columnas, de modo que las escrituras de una wave quedan una al lado de la otra.
  - Los programas de cómputo leen la tabla de desplazamientos de vista a través de una vista del heap.
  - En estas tarjetas, los programas de píxeles y de vértices leen las constantes como filas de 16 bytes.

Este fork está pensado para tarjetas GTX 10. **En una tarjeta RTX, usa [el VODKA upstream](https://github.com/skuza-oss/vodka).** Algunos de los cambios también se aplican a otras tarjetas: los programas de cómputo leen los desplazamientos de vista a través de una tabla, y las tablas en la tarjeta se usan dondequiera que falten los GPU upload heaps. Solo se probaron en la GTX 1080.

### Interruptores

No necesitas ninguno de estos para jugar. Cada uno se lee cuando se inicia el juego.

| Variable | Valor predeterminado | Qué hace |
|---|---|---|
| `LARP_MESH_VS_MODE` | activado | `0` desactiva la ruta híbrida: entonces todos los programas mesh se ejecutan como cómputo completo. |
| `LARP_MESH_WINDOWS` | 24 | Ventanas para ejecuciones mesh indirectas, de 0 a 256. Cada ventana ocupa `LARP_MESH_WINDOW_MIB` de memoria de video. |
| `LARP_MESH_WINDOW_MIB` | 32 | Memoria detrás de cada ventana: 1, 2, 4, 8, 16 o 32 MiB. Una ejecución que escriba más pierde el resto de sus triángulos. La ejecución más grande vista al jugar escribió 30 MiB. |
| `LARP_MESH_BATCH` | activado | `0` graba cada ejecución mesh por separado. Úsalo para confirmar o descartar el agrupamiento en lotes cuando busques un bug. |
| `LARP_CARD_TABLES` | activado* | `0` mantiene las tablas de shaders en memoria de upload, como hace upstream. *Activado solo donde la CPU no puede mapear la memoria de la tarjeta. |
| `LARP_MESH_COMPUTE` | desactivado | `1` fuerza los mesh shaders como cómputo en cualquier tarjeta. Para desarrolladores. |
| `LARP_BARY_FALLBACK` | desactivado | `1` fuerza las entradas sustitutas de baricéntricas (y, por lo tanto, los mesh shaders como cómputo) en cualquier tarjeta. Para desarrolladores. |
| `LARP_RT` | — | `0`, `false` o `no` desactiva las ray queries inline en cualquier tarjeta, como en GTX 10. No es el `off` de upstream, que mantiene las queries y les da una escena vacía. |
| `LARP_BARY_WHY` | desactivado | `1` muestra por qué se rechazó un pixel shader con demasiadas entradas para las sustitutas. |

`LARP_BARY` y `LARP_VTX` también aparecen en el código. Son los nombres semánticos de las entradas sustitutas de los shaders, no interruptores.

## Compilar un paquete de lanzamiento

`.\scripts\build-release.ps1` compila `vodka.exe` (con `-C target-cpu=x86-64-v3`, así que la CPU necesita AVX2) y el launcher, y luego empaqueta `dist\vodka-win64.zip` con los shaders `no-rt`. Necesita Node.js, pnpm y WebView2 para el launcher. Consulta el [README de VODKA](https://github.com/skuza-oss/vodka/blob/v0.5.5/README.md#build-from-source) para ver los detalles. Esa compilación y el launcher no se probaron en una tarjeta GTX 10.

El zip de Releases se hace de otra forma, sin el launcher. Su `vodka.exe` sale del comando de "Compílalo tú mismo", paso 2, igual que la compilación probada. Junto a él están `start-gtx10.cmd`, `scripts\` (`get-runtimes.ps1` y `start-gtx10.ps1`), `shader-replace\` con `no-rt\`, los README, `CHANGELOG.md`, `LICENSE` y `licenses\`.

Según la GPL-3.0, si publicas un binario, publica junto con él el código fuente exacto con el que se compiló.

## Créditos

Este trabajo se apoya en el trabajo de otras personas. Aquí está quién hizo qué, y qué usa este fork de ello.

**Código usado**

- **qhukz13**, pull request 2581: las dos rutas alternativas de las que nace todo el port. Los programas mesh se traducen como cómputo y se dibujan a través de un vertex shader de paso directo (`mesh_vs`). Las baricéntricas vienen de una etapa de geometría (`bary_gs`, `rect_bary_gs`). El PR también trajo sus pruebas y su esquema de claves para la caché de shaders. Aquí se portó a mano, se renombró y se amplió.
- **timbot103**: una auditoría de los pull requests 2580 y 2581. Sus hallazgos se convirtieron en correcciones que forman parte del código portado: el slot sumidero que no dibuja nada, la topología restaurada después de un dibujado por la ruta alternativa, la interpolación tomada del vertex shader, la etapa de baricéntricas limitada a triángulos y las entradas movidas colocadas en el registro libre más bajo.
- **kazmc99**, pull request 1918 de [larpcity/larp](https://github.com/larpcity/larp): ray tracing por debajo de DXR 1.1 con todos los rayos fallando, y reemplazos de shaders compilados sin ray queries (`no-rt`). Se adaptó a este árbol. No se portó la reducción automática de la configuración de ray tracing del juego que hacía el PR.

**Las bases sobre las que se construye este fork**

- **[VODKA](https://github.com/skuza-oss/vodka) de skuza**, v0.5.5: el árbol en el que se basa este fork, con todas las personas a las que VODKA da crédito en [su README](https://github.com/skuza-oss/vodka/blob/v0.5.5/README.md#license-and-credits).
- **[larpcity/larp](https://github.com/larpcity/larp)** y sus colaboradores: la capa en sí. El port se fusionó sobre larp v1.3.0 antes de pasar a VODKA.
- **[larp-amd](https://github.com/iceboerg00/larp-amd) de iceboerg00**: el árbol donde las rutas alternativas se escribieron por primera vez como código de larp.
- **[VIctory-LITE](https://github.com/vix0e0e/VIctory-LITE) de vix0e0e**: el árbol al que se portó a mano por primera vez el pull request 2581.
- **[VIctory](https://github.com/Marvisak/VIctory) de Marvisak** y colaboradores: la capa de compatibilidad original que está debajo de todos estos.
- **[gamingwithhomie/larp](https://github.com/gamingwithhomie/larp)** (Community Enhanced larp) y sus colaboradores, parte de la base de larp.

**Ideas usadas**

- Unas notas sobre emulación de mesh en GTX 10 ("meshemu") aportaron dos ideas: ejecutar los programas mesh con lanes independientes como vertex shaders (la ruta híbrida) y saltarse las ejecuciones indirectas vacías mediante el búfer de conteo de ExecuteIndirect. Aquí no consta quién escribió esas notas. Si son tuyas, abre un issue y este crédito te nombrará.

**Estudiados, no usados**

- [gleb4456/LARP-no-rtx-fix](https://github.com/gleb4456/LARP-no-rtx-fix): su opción que omite las cascadas lejanas de sombras del sol se midió en unos +0.7 FPS. Además, en las pruebas dejaba pasar la luz del sol a través de las paredes, así que no está en esta compilación.
- cgz12345/larp-nomesh-patch, Mikulovefirefly/VIctory-GTX1080Ti y DanShag/deVIant se leyeron para comparar. El agrupamiento en lotes de mesh de este fork se escribió de forma independiente.

**Personas y herramientas**

- **CrazzyScorpion** (este repositorio) dirigió el trabajo y realizó todas las pruebas dentro del juego en la GTX 1080.
- La mayor parte del código se escribió con **Claude** (Anthropic), a través de Claude Code. Eso incluye el port a mano del pull request 2581, las migraciones a larp y a VODKA, los lotes y las ventanas, las tablas en la tarjeta, los encabezados mesh, las columnas, los desplazamientos de vista, la corrección que mantiene exactas las posiciones mesh (sin ella aparecían manchas negras parpadeantes en las mallas) y la parte del traductor de las constantes como filas.
- **Codex** (OpenAI) escribió la parte de la capa de las constantes como filas.
- Partes del código de las ventanas y de la ruta híbrida vinieron de sesiones anteriores de agentes en OpenCode y otras herramientas, cuyo modelo no siempre quedó registrado.
- **Microsoft**: el Direct3D 12 Agility SDK, el DirectX Shader Compiler y el crate `windows` (usado para las comprobaciones de dispositivo de `vodka translate --pipelines`).

## Licencia

GPL-3.0-or-later, como VODKA y larp. Consulta [LICENSE](LICENSE). El código de terceros conserva sus propios avisos.

---

## Para quien quiera continuar

### Primera tarea: ponerse al día con upstream

Este fork se basa en VODKA **v0.5.5**, y upstream ha avanzado desde entonces. Las rutas alternativas viven sobre todo en archivos nuevos, más hooks en la ruta de dibujado, el constructor de pipelines y el traductor. Llevarlas a la versión actual es mecánico pero extenso. Espera conflictos en `draw.rs`, `pipeline/host.rs` y `lower.rs`. Después del port, vuelve a probar en el juego.

### Dónde está el código

| Parte | Archivos | Empieza por |
|---|---|---|
| Qué rutas alternativas están activas | `crates/larp-gpu/src/host.rs` (creación del dispositivo), `crates/larp-gpu/src/rt.rs` | `set_host_barycentrics`, `set_host_mesh_shaders`, `rt::inline_rt` |
| Mesh como cómputo (traductor) | `crates/larp-shader/src/emit/lower.rs`, `shader.rs` (`MeshOut`), `mesh_vs.rs` | `mesh_as_compute`, `MeshOut` |
| Ruta híbrida | `crates/larp-shader/src/emit/mod.rs` (`hybrid_mesh`), `lower.rs` (`MeshPass`, `hybrid_blocked`), `crates/larp-gpu/src/pipeline.rs` | `Shader::indexed_mesh`, `HostPipeline::mesh_compute` |
| Lotes y ventanas | `crates/larp-gpu/src/mesh_fallback.rs` (empieza por su comentario de módulo), `draw.rs` | `mesh_batch_slot`, `flush_mesh_batch_for` |
| Encabezados mesh | `crates/larp-gpu/src/mesh_headers.rs` | `write` |
| Baricéntricas | `crates/larp-shader/src/emit/bary_gs.rs`, `rect.rs`, `lower.rs` | `bary_gs`, `place_fallback_inputs` |
| Sin ray tracing inline | `crates/larp-gpu/src/rt.rs`, `crates/larp-shader/src/emit/intersect.rs`, `apps/larp/build.rs`, `shader_replace.rs` | `inline_rt`, el fallo (miss) en `intersect.rs` |
| Tablas en la tarjeta | `crates/larp-gpu/src/cardtables.rs`, `host.rs` | `cardtables::on`, `Host::tables_send` |
| Desplazamientos de vista, constantes como filas | `crates/larp-gpu/src/pipeline/host.rs`, `descriptor/host.rs`, `draw.rs`, `crates/larp-shader/src/emit/lower.rs` | `by_table`, `constants_as_rows` |
| Script de inicio y configuración probada | `start-gtx10.cmd`, `scripts/start-gtx10.ps1` | la configuración que escribe una sola vez en `settings.ini` |
| Comprobación offline | `apps/larp/src/translate.rs` | `vodka translate --pipelines <path>` construye los pipelines de las rutas alternativas en tu tarjeta |
| Pruebas | `crates/larp-shader/src/emit/fallback_tests.rs`, más las pruebas junto al código | `cargo test --release -p larp-shader -p larp-gpu -p larp` |

### Pistas abiertas, aproximadamente en orden de potencial

1. **Distribución de las ventanas.** Con 24 ventanas de 32 MiB, los lotes terminaban por falta de una ventana libre 56–220 veces por cuadro. Más ventanas y más pequeñas (por ejemplo, 48 × 16 MiB) fueron un poco más rápidas en una comparación, pero las ejecuciones más grandes que una ventana pierden triángulos. Mide las distribuciones unas contra otras dentro de una misma sesión. Las sesiones difieren en alrededor de 1 FPS, así que una comparación entre sesiones no puede resolverlo.
2. **Mallas empaquetadas.** La propia tarjeta podría colocar cada ejecución en un solo búfer: un pequeño dispatch lee el número de grupos de cada ejecución y escribe los argumentos de dispatch y de dibujo. Eso eliminaría las ventanas y liberaría unos 700 MB. Quedó a medio construir y no está en esta rama. Ganancia estimada: 1–8 % del cuadro.
3. **Dibujado indexado para las mallas de la ruta de cómputo completa.** Ahí cada esquina es su propio vértice: 3 ejecuciones del vertex shader por triángulo frente a unas 0.9 con un búfer de índices. La ruta híbrida ya dibuja de forma indexada. Estimación: 0.3–1.2 ms por cuadro en escenas cargadas.
4. **Cargas anchas donde la alineación está demostrada.** En Pascal, una carga raw de N dwords requiere N lecturas, mientras que las cargas estructuradas leen dos dwords a la vez. Estimación: 0.6–0.9 ms por cuadro.
5. **Memoria que Windows saca de la tarjeta.** DXGI cuenta la memoria que Windows movió a la RAM del sistema como si siguiera en la tarjeta. Compara los contadores *GPU Process Memory* de Windows con `LARP_MEM_LOG=1` en un punto lento. Lo que hay que probar: heaps más pequeños y mayor prioridad de residencia para los búferes que se leen en cada cuadro.
6. **Más lento en sesiones largas.** En una sesión de 93 minutos, la misma carga se volvió 10–25 % más lenta cerca del final. Recarga la partida guardada en un punto lento: si vuelve a ir rápido, algo se acumula.
7. **Dos hilos que se quedan sin espacio de heap al mismo tiempo** crean cada uno un heap nuevo de 128 MiB, y el sobrante permanece hasta la salida. Esto se vio una vez.

### Probado y refutado

- El código de shader frío como costo principal: como mucho 2.5 ms por cuadro.
- Superponer el trabajo en una segunda cola: cada combinación probada fue más lenta (3–33 %).
- Root views frente a tablas de descriptores para la ruta mesh: sin diferencia. El costo era la distribución de las salidas, que ahora está corregida con las columnas.
- Reordenar los dispatches dentro de un lote: unos 0.3 ms en el mejor de los casos.
- Desplazamientos de vista mediante una tabla en los programas de vértices: sin ganancia, así que solo en los programas de cómputo.
- Ventanas pequeñas junto a las grandes: reducían los lotes, pero se perdían FPS.
- Omitir las cascadas lejanas de sombras del sol: +0.7 FPS, pero la luz del sol atravesaba las paredes.
- Desactivar fast math contra las manchas negras: eso solo las ocultaba. La causa era una aritmética de posiciones inexacta, ahora corregida con el flag `exact`.

### Cómo medir

- La línea de cuadros del log aparece cada 5 segundos, con fps, ms por cuadro, llamadas de dibujo por cuadro y los conteos de mesh (lotes, por qué terminaron, ejecuciones híbridas, tamaños de ejecución muestreados). Compara medianas en franjas de llamadas de dibujo por cuadro: las llamadas de dibujo explican la mayor parte de la variación.
- `LARP_CARD_TIMES=1` mide el tiempo del trabajo de la tarjeta por tipo. Por sí mismo cuesta 6–9 ms por cuadro, así que compara ejecuciones medidas solo con ejecuciones medidas.
- Para sesiones repetibles, empieza desde la misma copia de la partida guardada (`LARP_DATA_DIR`), con su propia caché (`LARP_CACHE_DIR`), y fija la cámara con un script de entrada (`LARP_INPUT_SCRIPT`). Prueba cada configuración dos veces, en orden invertido.

### Trampas

- Cualquier cambio dentro de `crates/larp-shader` cambia la identidad del traductor, así que todos los shaders se vuelven a traducir en el siguiente inicio (unos 20 minutos). Agrupa los cambios del traductor. Registra cualquier módulo nuevo de `larp-shader` en `larp_shader::sources()`, o se reutilizarán traducciones obsoletas.
- Conserva el flag `exact` para los programas mesh que se ejecutan como cómputo (`lower.rs`) y su prueba. Sin él, las pasadas de profundidad y de color difieren en el último bit, y la prueba de profundidad EQUAL descarta píxeles.
- Mantén cada búfer de ventana reservado dentro de 4 GiB de direcciones. Más allá de eso, la GTX 1080 dibujaba geometría rota.
- Las pruebas de dispositivo de `cardtables` (`#[ignore]`) comprueban que la tarjeta no tenga GPU upload heaps, así que fallan en tarjetas que sí los tienen. Ejecuta las pruebas de dispositivo con `--test-threads=1`.
- Juzga las imágenes por muchos cuadros a tamaño completo, nunca por una sola captura de pantalla pequeña.
- Nunca compiles ni ejecutes pruebas mientras el juego esté corriendo en la misma PC.
