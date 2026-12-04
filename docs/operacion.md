# Operar LiveForge

## Primer corte

Abrí LiveForge desde el menú de aplicaciones, o iniciá el ejecutable compilado.

1. Elegí **Color bars** en **Preview** y pulsá **Cut** para verlo en **Program**.
2. Abrí **Open clip…** en el menú de la tarjeta **Clip**, preparalo en Preview y hacé el pase con **Fade**. El audio del clip acompaña la mezcla. El tono de prueba está en **Audio…**.
3. **Add input… → Camera…** permite asignar una cámara. El menú de cada tarjeta y **Tools → Camera assignments…** llevan a su configuración. Las asignaciones con identificador persistente se guardan en el proyecto y se reintentan si el mismo dispositivo vuelve. **T-bar** despliega el control manual. **Fade to black** funde Program y permite restaurarlo. En **Tools → Transition settings…** podés ajustar la duración de **Fade** y elegir si el audio de Program sigue al aire durante el fundido a negro.
4. **Graphics → Overlay channels…** abre ocho canales independientes entre los monitores y la lista de entradas. Elegí un canal, prepará un título o asigná una fuente y revisalo en **Preview**. **Take** lo envía a Program. Los canales al aire se marcan en rojo.
5. **Record → Record Program…** y **Record backup…** graban Program con audio en archivos MKV separados. Elegí un nombre distinto para cada uno. Podés empezar y detener cada grabación por separado en el mismo menú. Para grabar una mezcla distinta en el respaldo, elegí **Aux 1** y activá el envío en los canales de **Audio…** que quieras incluir. La ganancia y el silencio del canal afectan a ambas mezclas. **Follow video**, el fader master y Fade to black de Program actúan sobre Program.
6. **Stream… → Start RTMP…** inicia RTMP/RTMPS. **Reconnect automatically** reintenta hasta cinco veces con esperas crecientes. **Cancel RTMP retry** cancela esos intentos. **Start SRT…** abre una salida independiente en modo caller con H.264/AAC en MPEG-TS. Usá una dirección `srt://host:puerto` y un receptor configurado como listener. Podés iniciar y detener cada salida por separado mientras Program graba.
7. **Tools → Playlist…** permite armar, ordenar y repetir una lista de videos. **Play on Program** toma el control de Program. Si un archivo falla, la lista avanza. El fondo es negro mientras abre cada clip, cuando la lista termina o al usar **Stop to black**.
8. **Record → Isolated recordings…** permite grabar hasta cuatro fuentes a la vez. Elegí el clip, una cámara o un video cargado de la biblioteca y asignale su propio archivo. **Include source audio when available** agrega el audio directo, incluida la entrada de audio asignada a la cámara. El panel muestra el archivo y estado de cada ISO y permite detenerla por separado mientras las demás y Program siguen grabando.
9. **Audio…** abre el mezclador. Los videos cargados, **Clip** y el micrófono tienen fader, silencio y medidor previo al fader. Usá **Connect microphone** para habilitar el micrófono predeterminado. **Follow video** ajusta el nivel de una fuente al pasar a Program. **Output…** elige el dispositivo de monitoreo. **PFL** escucha el audio antes del fader y del silencio. **AFL** escucha el nivel que resulta del fader, el silencio y **Follow video** en Program. **Monitor** regula únicamente esa escucha. Pulsá de nuevo el botón activo para detenerla.
10. Elegí una escena en **Inputs** para llevarla a Preview. **Add input… → Scene** crea una escena. Desde los ajustes de su tarjeta podés renombrarla, duplicarla, moverla o quitarla. **Edit scene** abre el inspector para el fondo, el PiP y las capas adicionales. El proyecto admite hasta seis escenas y conserva sus fuentes al reordenarlas.
11. **Tools → Program display…** abre una salida de Program de pantalla completa en el monitor elegido. Cerrala con **Esc** o desde la ventana principal.
12. **Project → Check media files…** muestra qué archivos referenciados faltan o no se pueden leer. **Relink from folder…** busca esos nombres en la carpeta elegida y conserva las referencias de escena y playlist. Si dos rutas originales faltantes comparten el mismo nombre, podés relocalizarlas individualmente. Los códecs se comprueban al cargar el medio.

Elegí 1080p30 o 720p30 al preparar Recorder A, Recorder B o una ISO. Podés combinar perfiles. Las salidas de Program que usan el mismo perfil comparten la codificación de video. Cada destino puede iniciarse o cerrarse por separado. Las ISO codifican su propia fuente. **Record → Check storage…** estima cuánto tiempo permite la carpeta para el perfil y la cantidad de grabadores que elijas. Calculá por separado los grabadores que usan perfiles diferentes.

En **Audio… → Aux 1 excludes**, seleccioná la entrada que querés retirar de esa mezcla. El selector prevalece sobre el envío Aux 1 de la entrada elegida. **Listen to Aux 1** lleva la mezcla al dispositivo de monitoreo. La exclusión se guarda en el proyecto. Recorder B puede grabar Aux 1 para comprobar el retorno.

### Alinear Program e ISO después del vivo

Cada grabador guarda un archivo `nombre.timeline.json` junto a los MKV. Compará grabaciones con el mismo `clock_id`. La posición de cada cuadro en ese reloj es `offset_ns` más su marca de tiempo original en el MKV. Si tu editor reinicia cada segmento en cero al importarlo, ubicá el comienzo usando `offset_ns + start_ns`. Los valores son nanosegundos. El archivo también identifica la fuente, el bus de audio y los segmentos cerrados. Desde 0.25, `video` indica el perfil, los cuadros codificados y los estimados como faltantes entre marcas de tiempo del codificador.

En el desarrollo posterior a 0.26, `requested_stop_ns` registra la orden de cierre en el reloj local del archivo. `video_tail_gap_ns` mide el intervalo desde el final del video guardado hasta esa orden cuando el archivo cerró correctamente. El ensayo de seis salidas expresa ese intervalo en milisegundos.

### Fuentes y biblioteca

1. **Add input…** reúne cámaras, archivos de video, imágenes, páginas HTTPS públicas y HTML local. Los archivos y las páginas se guardan en la biblioteca del proyecto. Podés almacenar hasta 64 entradas y mantener cuatro cargadas.
2. **Inputs** muestra las fuentes cargadas. Una pulsación las lleva a Preview. El borde y el estado de cada tarjeta distinguen Preview y Program. Abrí sus ajustes con clic derecho, doble clic o **Input settings…**. Usá **Cut** o **Fade** para llevarlas a Program.
3. **Input settings → Change source…** permite cambiar una entrada entre video, imagen, página web y HTML local. También está en **Library → Manage…**. Conserva el nombre, la posición de la entrada y las referencias de sus capas. Si una entrada cargada está al aire, sacala de Program antes de cambiarla. LiveForge prepara el reemplazo mientras conserva la fuente anterior.
4. **Media library** permite buscar por nombre, renombrar, duplicar, reordenar y retirar una fuente del mezclador. Quitar una entrada del proyecto conserva el archivo en disco. Primero reemplazá la fuente en las escenas y los canales de overlay que la usan.
5. Las imágenes se pueden usar como fuentes directas o capas. Los PNG conservan transparencia al superponerse a un fondo de escena. La reproducción de video y los formatos de imagen disponibles dependen de los decodificadores instalados.
6. Las páginas web y el HTML local también se pueden usar como fuentes de Preview y como capas. En Linux requieren Chromium y Python 3. Las páginas remotas usan HTTPS en el puerto estándar y se abren con un perfil temporal. La entrada de navegador aporta video, incluido el canal alfa.
7. **Add input… → Network stream…** abre una fuente con video y audio por RTSP sobre TCP o SRT en modo caller. El endpoint debe admitir una conexión sin credenciales. Esperá a que la entrada muestre **Receiving**, llevala a Preview y comprobá el audio antes de tomarla. Si se pierde el emisor, el video pasa a negro y el estado cambia a **Reconnecting** mientras LiveForge intenta recuperarla.

**Project** guarda la biblioteca, las fuentes cargadas, las escenas en su orden, las referencias al clip y a la gráfica, las configuraciones de los ocho canales de overlay, la selección de Preview y la playlist. **Ctrl+S** guarda en el proyecto que figura en la barra superior. **Open previous revision** abre el guardado anterior cuando hubo cambios. Para conservar esa revisión como otro proyecto, usá **Save as…**. Al abrir un proyecto, Program arranca en negro, los overlays quedan preparados fuera del aire y las salidas se controlan manualmente.

En **Tools → Playlist…**, seleccioná un clip y usá **Dry run…** para revisar qué clips se podrían abrir, cuáles saltaría la lista y si terminaría en negro o volvería al comienzo. Los códecs se comprueban al reproducir. Durante la reproducción podés agregar, reordenar o quitar clips posteriores al que está activo. **Up next** marca la próxima fila y **Next clip** permite avanzar antes de que termine el clip actual. Si el siguiente medio falta, la lista busca el próximo disponible.

En la 0.28, **Trim…** permite elegir el punto de entrada y la salida de un clip en segundos con hasta tres decimales. Dejá la salida vacía para usar el final del archivo. **Dry run…** muestra el intervalo configurado. Los proyectos sin recortes mantienen el formato anterior. Guardar un recorte usa el formato 2 y requiere una compilación que lo admita para volver a abrirlo.

Mientras corre la playlist, el próximo clip indica **Preparing**, **Ready** o **Unavailable**. Cuando esté listo, el cambio de clip aprovecha la precarga. Podés mover, borrar o recortar clips próximos. Si cambia el próximo clip o su recorte, la mesa vuelve a prepararlo.

Desde la 0.29, la lista y **Dry run…** muestran la duración detectada. Si hay recorte, muestran cuánto dura el tramo dentro del archivo. Con **Return to Program**, la última fila devuelve Program a la fuente que estaba al aire al iniciar la lista. Si esa fuente dejó de estar disponible o contiene el clip de la playlist, Program pasa a negro. **Stop to black** conserva la salida manual a negro.

Para programar un inicio, abrí **Schedule…** en la playlist. Elegí el primer clip, la fecha y hora local, y la zona IANA. Si la hora se repite, indicá la primera o segunda ocurrencia. Si el reloj salta esa hora, elegí otra. LiveForge conserva el instante UTC al cambiar la zona del equipo.

**Soft** espera que termine la playlist actual. **Hard** puede interrumpirla. Ambos respetan las transiciones en curso, la grabación ISO del clip y **Hold starts**. Pasada la ventana de retraso, el inicio queda como **Missed**. Si dos inicios coinciden en el mismo instante, **Hard** tiene prioridad y el orden de la lista desempata.

Desde la 0.30, cuando la playlist está detenida, la agenda puede preparar el primer clip hasta cuatro segundos antes de la hora. La fila indica **Preparing**, **Ready** o **Unavailable**. Un inicio duro durante una lista aprovecha el clip precargado si coincide con el que ya está listo. La preparación mantiene el video y el audio fuera de Program hasta la toma.

**Fallback still** permite elegir una imagen de la biblioteca. Mantenela cargada y comprobá que reciba imagen antes de armar la agenda. LiveForge sigue saltando clips ilegibles. Si la lista se agota tras un fallo, la imagen queda en Program hasta la próxima toma. El final normal aplica **End on black** o **Return to Program**, según lo elegido. La configuración del respaldo usa el formato 4 de proyecto.

Activá **Arm schedule** y guardá el proyecto para autorizar la ejecución. Al abrir ese proyecto armado, LiveForge puede disparar los horarios vigentes y continuar desde el siguiente clip guardado. El comando `liveforge --project /ruta/al/show.lfproject` abre un proyecto al arrancar. Las copias creadas con **Save as…** y las revisiones anteriores se abren con la agenda desarmada.

Desde la 0.31, **Tools → Keyboard shortcuts…** permite asignar Cut, Fade, Fade to black, Next playlist clip y Hold / Resume scheduled starts. Pulsá **Assign…** y presioná la combinación. La mesa señala los conflictos y guarda los cambios en la configuración local. Los atajos actúan con la ventana de producción enfocada. El estado de la agenda queda a la vista en la franja inferior.

El proyecto con una agenda usa el formato 3. El archivo `.rundown` al lado del proyecto registra los inicios consumidos y el próximo clip. LiveForge guarda el avance antes de la toma. Si hay un corte entre la escritura y la salida al aire, la recuperación sigue desde el próximo clip. Conservá juntos el proyecto y su registro para mantener esa continuidad.

LiveForge guarda una copia local de los cambios sin guardar cada cinco segundos. Si encuentra una copia al arrancar, podés restaurarla como proyecto separado, descartarla o dejarla pendiente desde **Project → Recover unsaved project…**. Al restaurar, Program arranca en negro y las salidas quedan detenidas. Usá **Save as…** para guardar la copia recuperada. La primera ventana que abre LiveForge se reserva el autoguardado hasta que se cierra.

### Gráficas en vivo

- Usá **Title** para un zócalo, un marcador o una etiqueta, con una segunda línea opcional. Corregí el texto y pulsá **Preview** para revisarlo. **Apply on air** reemplaza el texto una vez que la versión corregida está lista. **Remove from air** retira el canal seleccionado.
- Usá **Input** para superponer una entrada ya cargada a pantalla completa o en la esquina derecha. Los PNG y contenidos web con transparencia conservan el alfa. Los canales de número mayor quedan por encima y usan solo el video de la entrada. **Fade to black** cubre también las gráficas al aire.
- **Graphics → Open graphic…** abre el canal directo para un PNG o un HTML local. El HTML usa Chromium y Python 3 en un proceso separado y puede leer recursos del mismo directorio. Probá con [la gráfica de ejemplo](../assets/lower-third.html).

### Edición de escenas en Preview

- Abrí **Edit scene** desde el monitor Preview o desde los ajustes de la escena. Elegí **Base**, **PiP**, **Layer 3** o **Layer 4** en el inspector, o hacé clic en una capa visible de Preview. Arrastrá el contorno sobre la imagen para mover la capa o su esquina inferior derecha para ajustar el tamaño. **Horizontal align** y **Vertical align** permiten centrarla o ajustarla a un borde.
- **Crop and rotate** cambia los controles a recorte y giros de 90°. Arrastrá los tiradores de los bordes en Preview o ajustá el porcentaje de cada lado. La imagen conserva su proporción dentro del recuadro. **Reset transform** restablece el recorte y la rotación de esa capa.
- Desde la 0.31, **Color** cambia al ajuste de brillo, contraste, saturación y tono de la capa seleccionada. **Bypass color** muestra la imagen original y conserva los ajustes. **Reset color** vuelve a los valores iniciales. Los cambios se ven en Preview y se incorporan al aire con la próxima toma. Guardar una corrección usa el formato 5 de proyecto.
- Desde la 0.32, **Chroma** permite quitar un fondo verde o azul de una capa de video y ajustar la tolerancia en Preview. **Off** vuelve a mostrar el fondo original. El complemento `alpha` de GStreamer aparece en **Tools → System check…**. Guardar un chroma usa el formato 6 de proyecto.
- Con foco en el contorno, las flechas mueven la capa y **+** y **−** ajustan el tamaño. **Shift** aumenta el paso. El inspector se bloquea si la escena pasa a Program. En la franja inferior podés ver qué grabadores están activos y si la transmisión está enviando, reconectando o en error.
- **Undo** y **Redo** recuperan los cambios de capas de la escena seleccionada. Cada arrastre cuenta como un cambio. También podés usar los atajos de deshacer y rehacer con el contorno enfocado. El historial vive en la sesión y la composición final se guarda en el proyecto.
- En el selector de fuente de cualquier capa, las entradas **Scene · …** insertan otra escena con su composición completa. Se pueden encadenar hasta las seis escenas del proyecto. LiveForge bloquea las referencias circulares y protege la edición de las escenas que aportan imagen a Program. Una fuente compartida entre varias capas con **Follow video** tiene un solo aporte de audio a Program.

### Captura en la compilación de desarrollo

- En Linux, **Add input… → Screen or window…** abre el selector de tu escritorio. Podés mostrar u ocultar el puntero. Llevá la entrada a Preview y hacé **Cut** cuando esté lista. **Stop sharing** corta la captura sin detener la grabación. Al abrir el proyecto, volvé a elegir la pantalla o ventana para iniciar una nueva sesión.
- En el candidato para Windows, elegí el monitor o la ventana en el selector de LiveForge y confirmá para comenzar la captura. El proyecto guarda la entrada y la preferencia del puntero. Al volver a abrirlo, confirmá una nueva selección.
- En **Camera settings…**, asigná una cámara y elegí su dispositivo de audio. Canal y medidor aparecen en **Audio…**, con fader, mute y **Follow video**. Al reabrir un proyecto se recuperan los ajustes del mezclador. Volvé a elegir el dispositivo antes de incorporar su audio.

### Retornos de audio para invitados

1. En **Audio…**, activá **Aux 1** en cada fuente que deba oírse en los retornos, como el micrófono del operador y las voces de otros invitados. Para una reunión que entrega una mezcla, usá una sola entrada para esa mezcla.
2. Abrí **Guest returns…** desde el mezclador o **Tools**. En cada fila, elegí la fuente que recibe a ese invitado y un dispositivo de salida dedicado. Con un dispositivo virtual, elegí en la aplicación remota la entrada enlazada a esa salida.
3. Pulsá **Start** y verificá el audio con el invitado antes de emitir. Cada retorno respeta los niveles y silencios de las fuentes. La exclusión de **Aux 1** para el grabador B se configura por separado.

Podés operar hasta cuatro retornos a la vez. Una desconexión temporal mantiene la exclusión de la misma fuente. Si borrás esa entrada, su retorno se detiene. Al abrir un proyecto, volvé a verificar los ruteos y activar las salidas que necesites.

## Instalar la versión de desarrollo en Arch u Omarchy

Generá e instalá el paquete desde la raíz del proyecto.

```sh
(cd packaging/linux && makepkg)
sudo pacman -U ./packaging/linux/liveforge-0.32.0-1-x86_64.pkg.tar.zst
```

Después, abrí **LiveForge** desde el menú de aplicaciones o ejecutá `liveforge`. La dependencia de plugins de GStreamer se resuelve con los repositorios configurados en la máquina. El paquete no está firmado y se distribuye aquí para pruebas locales.

## Instalar la versión de desarrollo en Ubuntu 24.04

Descargá el paquete x86-64 o compilalo con CMake y generalo con CPack desde la raíz del proyecto.

```sh
cpack --config build/CPackConfig.cmake -B dist
sudo apt install ./dist/liveforge_0.29.0_amd64.deb
```

Desde la 0.27, las descargas incluyen un inventario SPDX por instalador. El de Ubuntu registra las versiones de los paquetes obligatorios en el entorno de verificación. El de Windows registra los paquetes MSYS2 usados para armar el contenido y el instalador. Los avisos de terceros disponibles se incluyen en `third-party` de Windows y en la documentación de cada paquete de Ubuntu.

Si ya tenés el paquete, usá el segundo comando desde su carpeta y ajustá la ruta. APT instala las dependencias de Qt y GStreamer. Para abrir páginas como entradas, instalá Chromium y Python 3.

## Compilar y verificar

**Tools → System check…** muestra los componentes detectados y los faltantes para el mezclador, grabación, red, navegador y captura de pantalla. Para guardar el mismo diagnóstico como JSON, ejecutá `liveforge --system-check`. El código de salida 31 indica que falta un componente obligatorio. Los dispositivos y destinos del evento se comprueban en Preview y con una grabación de prueba.

Con CMake, Ninja, C++20, Qt 6 Core/Gui/Quick/QuickControls2 y los headers de GStreamer:

```sh
cmake --preset release
cmake --build --preset release
python3 tools/verify_av.py build/liveforge
python3 tools/verify_clip.py build/liveforge build/test-clip
python3 tools/verify_sync.py build/liveforge build/test-sync
python3 tools/verify_dual_record.py build/liveforge build/test-dual-record
python3 tools/verify_scene.py build/liveforge build/test-scene
python3 tools/verify_input_bank.py build/liveforge build/test-input-bank --layers --dual-scene
python3 tools/verify_media_library.py build/liveforge build/test-media-library
python3 tools/verify_source_change.py build/liveforge build/test-source-change
python3 tools/verify_browser_input.py build/liveforge build/test-browser-input
python3 tools/verify_playlist.py build/liveforge build/test-playlist
python3 tools/verify_iso.py build/liveforge build/test-iso
python3 tools/verify_switcher.py build/liveforge build/test-switcher
python3 tools/verify_html.py build/liveforge build/test-html
python3 tools/verify_html_failure.py build/liveforge build/test-html-failure
python3 tools/verify_rtmp.py build/liveforge build/test-rtmp
python3 tools/verify_rtmp.py build/liveforge build/test-rtmp-srt --with-srt
python3 tools/verify_rtmp.py build/liveforge build/test-production-full --production
python3 tools/verify_rtmp.py build/liveforge build/test-production-hd --production --secondary-hd
python3 tools/verify_network_input.py build/liveforge build/test-srt-input
python3 tools/verify_rtmp_reconnect.py build/liveforge build/test-rtmp-reconnect
python3 tools/verify_rtmp_reconnect.py build/liveforge build/test-rtmp-cancel --cancel
python3 tools/verify_input_audio.py build/liveforge build/test-input-audio
python3 tools/verify_guest_returns.py build/liveforge build/test-guest-returns
python3 tools/verify_overlays.py build/liveforge build/test-overlays
```

Las verificaciones requieren FFmpeg. Para medir sincronía con pulsos repetidos, pasá a `verify_sync.py` las opciones `--seconds 1800 --period 30`. `--first-pulse` permite ubicar pulsos cerca del cambio de segmento. `--compare-iso` graba una ISO de referencia en la misma sesión. El informe `sync-report.json` muestra desfases y eventos sin pareja. Las pruebas de red requieren sockets locales. Para probar RTSP, pasá `--rtsp` a `verify_network_input.py` con los paquetes `python3-gi` y `gir1.2-gst-rtsp-server-1.0` instalados en Ubuntu. El estado de hardware, plataformas y funciones está en [validation.md](validation.md).
