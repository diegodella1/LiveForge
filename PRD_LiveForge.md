# LiveForge — PRD y especificación de ejecución para Codex

Versión 1.2 · 3 de diciembre de 2026

Nombre provisional. Documento en español; código, identificadores y documentación técnica del repositorio en inglés. No se ha implementado software como parte de este entregable.

## 1. Decisión de producto

Construir una aplicación de producción audiovisual en vivo para Windows y Linux. Debe permitir operar manualmente un vivo multicámara y automatizar un canal lineal. Las entrevistas remotas se realizarán mediante Zoom, Teams o Google Meet, con niveles de integración diferentes.

Cada flujo del alcance debe contar con pruebas funcionales reproducibles. Preview, Program y el mezclador conservan su significado operativo. LiveForge tendrá identidad visual, jerarquía y distribución de controles propias, según §9.

Windows y Linux son objetivos de primera clase para el núcleo. No se exige que todas las tarjetas, plugins o servicios externos tengan idéntico soporte en ambos. Cada capacidad debe declarar su disponibilidad y sus limitaciones. Ninguna limitación de plataforma puede presentarse como función terminada.

### Resultado final de producto

Una versión general instalable y operable en Windows 11 y Ubuntu 24.04, para cuatro flujos definidos en este documento: producción multicámara, entrevistas remotas, eventos con grabación ISO y canal lineal automatizado. El alcance completo incluye P0, P1 y P2. Las exclusiones expresas de §4.2 y las condiciones documentadas de §4.3 delimitan el alcance. Las etapas M0–M6 son entregas internas hasta superar la aceptación de release.

Cada requisito aplicable debe tener evidencia reproducible por plataforma. Si una dependencia impide una función comprometida, el release necesita recuperar esa capacidad mediante un backend o flujo que supere la misma aceptación, o una decisión explícita de producto que actualice la alcance aprobado. Registrar el bloqueo en la matriz sirve para seguimiento. La aprobación final requiere una instalación limpia por plataforma, operación con hardware real, un ensayo con los cuatro flujos de producción y conformidad del responsable de producto.

## 2. Viabilidad y límites

El proyecto es técnicamente viable, pero constituye un producto de broadcast, no una aplicación CRUD. El reto principal es mantener reloj audiovisual, composición, codificación y recuperación de fallos simultáneamente. Codex puede desarrollar y verificar iteraciones; la validación de capturadoras, drivers, GPU, Zoom y sesiones largas requiere entornos reales.

Fijar plazos a partir de las pruebas de arquitectura. No interpretar esta especificación como garantía de rendimiento en cualquier computadora. La capacidad de guardar 1.000 entradas no significa decodificar 1.000 cámaras 4K simultáneas. Toda cifra de rendimiento de este documento es objetivo propuesto y debe convertirse en medición reproducible.

El motor mezcla medios locales en la propia máquina. El proyecto puede usar tecnologías con licencias compatibles.

## 3. Usuarios y tareas

| Usuario | Necesidad | Resultado observable |
|---|---|---|
| Operador en vivo | Cortar cámaras, videos y gráficas sin perder control de audio | Program continuo y acciones predecibles |
| Productor | Preparar escenas, invitados y rundown | Producción lista antes de salir al aire |
| Operador de canal | Ejecutar playlists y contingencias | Continuidad cuando falta contenido o una fuente |
| Técnico | Configurar interfaces, buses y destinos | Diagnóstico de toda la cadena |
| Desarrollador de overlays | Cargar HTML y datos | Gráfica transparente actualizable |

Casos prioritarios: programa de entrevistas con cámaras e invitados; canal lineal con videos y bloques; evento con salida local y streaming; producción con ISO para edición; gráficas HTML de datos para operaciones de TV.

## 4. Alcance y reglas de cobertura

### 4.1 Incluido en el producto completo

Entradas audiovisuales; preview/program; transiciones; overlays; escenas por capas; mezclas auxiliares; corrección de color y chroma; audio por buses; grabación doble; ISO; streaming múltiple; salidas físicas, NDI, SRT y fullscreen; virtual camera; PTZ; tally; MIDI; atajos; activadores; automatización; programación; API; proyectos portables; multiview; medición; telestrator; adaptadores de reuniones; herramientas equivalentes de datos y comentarios públicos donde sus proveedores permitan acceso.

### 4.2 Excluido por decisión explícita

- Sistema propio de llamadas.
- Instant Replay: ingesta circular deportiva, cámara lenta, eventos y operación de repeticiones.
- Editor de animaciones e importación de archivos de diseño editables.

No confundir replay con reproducción normal de videos ni con retardo de una fuente: estos últimos siguen en alcance. El editor de composición de escenas sigue incluido aunque no exista diseñador de títulos.

### 4.3 Dependiente de proveedor o investigación

SDK de Zoom, Teams vía NDI, tarjetas SDI, key/fill, OMT, formatos legacy, interlazado, plugins de audio, PowerPoint editable y hardware de control específico. Estas funciones permanecen en la matriz con estado de investigación o integración condicionada. Registrar su estado en la matriz de capacidades.

### 4.4 Estados permitidos por requisito

`planned`, `spike`, `in_progress`, `implemented_unverified`, `verified`, `blocked_external`, `unsupported`, `excluded`.

Una demostración simulada solo prueba UI y contratos; jamás cambia una integración real a `verified`. La cobertura final debe listar por plataforma: requisito, versión, backend, prueba, evidencia, restricciones y estado.

## 5. Plataformas y matriz de capacidades

Baseline propuesto: Windows 11 x86-64; Ubuntu 24.04 LTS x86-64. Validar dependencias actuales en el inicio del repositorio. Linux debe probarse en Wayland y X11. ARM, otras distribuciones, macOS y contenedores de producción no son baseline.

| Capacidad | Windows | Linux | Política |
|---|---|---|---|
| Mezcla, escenas, archivos, audio, grabación | Nativa | Nativa | Requerido en ambas plataformas |
| GPU | D3D11 primero | Vulkan/OpenGL según prueba | Contrato compartido, backends distintos |
| Webcam | Media Foundation o backend verificado | V4L2 | Enumerar formatos reales |
| Audio | WASAPI; ASIO opcional | PipeWire; ALSA donde corresponda | Validar reloj y canales |
| Captura de pantalla | API nativa Windows | Portal PipeWire en Wayland; X11 | Respetar selección del usuario |
| HTML | CEF offscreen | CEF offscreen | Validar alpha y coste de copias |
| NDI entrada/salida | SDK NDI | SDK NDI | Distribución condicionada a licencia |
| SRT/RTMP | Sí | Sí | Misma API de producto |
| Zoom | Worker SDK a validar | Worker SDK a validar | Alcance sujeto a la prueba técnica |
| Teams | Cliente externo → NDI | Receptor NDI local; emisor Teams externo | No prometer cliente Linux con salida NDI |
| Meet | Captura de ventana/audio | Captura con portal/audio | No integración de medios por participante |
| Cámara virtual | Driver o componente específico | v4l2loopback u opción verificada | Instalación separada y explícita |
| SDI | SDK del fabricante | SDK del fabricante donde exista | Certificar modelo, driver y firmware |
| Plugins de audio | Según formato/licencia | Según formato/licencia | No equivalencia de binarios |

La UI consultará `CapabilityRegistry`. Para cada función: `supported`, `available`, `configured`, `reason`, `backendVersion`. La ausencia de un SDK no debe impedir compilar el núcleo. Feature flags y carga dinámica para componentes opcionales.

## 6. Metas de escala y perfiles

Techos funcionales propuestos a contrastar con el inventario de referencia: 1.000 entradas configuradas; 8 canales de overlays; 2 grabadores de programa; 5 destinos de streaming; 4 rutas externas; 4 rutas virtuales de medios; 4 SRT; 2 fullscreen. Una ruta externa no equivale automáticamente a un encoder ni a una cámara virtual del sistema operativo.

Los adaptadores deben anunciar límites reales. Un recurso compartido no puede multiplicarse cambiando nombres en la interfaz. Separar resolución del proyecto, de cada entrada, de cada salida y del encoder.

| Perfil de aceptación | Carga propuesta | Evidencia requerida |
|---|---|---|
| Corte M1 | 1080p30, cámara, clip, imagen/color de respaldo, audio, 1 HTML, 1 grabador, 1 stream a receptor local | 2 h continuas y ensayo de fallos |
| Base | 1080p30, 4 entradas activas, 2 HTML, 1 grabador, 1 stream | 2 h continuas en M2 |
| Producción | 1080p60, 8 entradas activas, 4 HTML, 2 grabadores, 3 streams | 8 h continuas |
| Canal | 1080p30, playlist, overlays, 1 grabador y stream con reconexiones | 72 h continuas |
| UHD | 3840×2160p30, 4 entradas activas, 2 overlays, 1 grabador y stream | 2 h en hardware documentado |
| DCI | 4096×2160 | Prueba de formato y rutas compatibles |
| Catálogo | 1.000 entradas configuradas, mayoría suspendida | Apertura, búsqueda y edición sin bloquear UI |

Definir hardware de referencia antes de declarar perfiles aprobados: CPU, GPU, VRAM, RAM, SSD, NIC, SO, driver y versiones. Punto de partida de laboratorio, no mínimo garantizado: CPU moderna de 8 núcleos, 32 GB RAM, GPU con 8 GB VRAM y encoder compatible, NVMe y red cableada. Medir antes de recomendar compras.

## 7. Arquitectura propuesta y puertas de decisión

### 7.1 Stack inicial

- C++20 y CMake para núcleo, adaptadores y desktop.
- Qt 6/QML para UI; revisar modalidad de licencia y obligaciones de distribución.
- GStreamer para ingesta, decodificación, conversión, codificación y transporte donde resulte adecuado.
- Compositor GPU propio detrás de interfaz pequeña. Validar Qt RHI u otra abstracción antes de comprometer el renderer completo.
- CEF offscreen en proceso separado para HTML. No mezclar control web privilegiado con páginas externas.
- SQLite para preferencias e índice local; proyecto JSON versionado y assets en carpeta o paquete ZIP.
- Protocolo de comandos JSON con JSON Schema; HTTP local y WebSocket para control y eventos.
- TypeScript solo para panel remoto, herramientas HTML y esquemas generados cuando resulte útil.

No implementar simultáneamente dos motores completos. Primero probar flujo real cámara → textura → composición → encoder en ambos sistemas. El uso de GStreamer no garantiza por sí solo compartir texturas entre D3D11, Vulkan y CEF; se requiere medir cada cruce y documentar copias CPU/GPU.

### 7.2 Procesos

1. `liveforge-engine`: estado autoritativo, reloj, grafo audiovisual, composición, buses y rutas.
2. `liveforge-desktop`: controles, monitorización y presentación. Una caída de UI no debe parar el engine.
3. `liveforge-browser-worker`: páginas HTML aisladas, con watchdog y cuotas.
4. `liveforge-meeting-worker`: integración Zoom; credenciales y fallos aislados.
5. `liveforge-plugin-host`: audio de terceros y scripting no confiable según fase.

Salidas/grabadores pueden tener workers propios cuando las pruebas justifiquen el coste. No afirmar aislamiento si un error en un worker aún detiene el reloj principal.

### 7.3 Contratos de medios

`VideoFrame`: identificador de fuente, PTS, duración racional, dominio de reloj, tamaño, pixel format, primarias, transferencia, matriz, rango, alpha, tipo de memoria, handle, stride, ownership y señal de sincronización.

`AudioBlock`: fuente, PTS, sample rate, canales y layout explícito, número de muestras, formato float32 interno, buffers, dominio de reloj y discontinuidad.

`Source`: enumerate, probe, open, start, pause, seek si aplica, stop, close; capacidades; eventos; estadísticas; estado. `Output`: configure, validate, start, drain, stop, recover. `GpuBackend`: upload, import, composite, convert, export, fence y capabilities.

Buffers acotados, ownership explícito y backpressure por rama. No colas infinitas. Una salida lenta nunca bloquea todas las demás. Reutilizar memoria; evitar asignaciones, acceso a disco y logging sincrónico en callbacks de audio/video.

### 7.4 Reloj y sincronización

Usar reloj monotónico. Audio marca continuidad de muestras; el scheduler de video alinea PTS al reloj de producción. Reloj de pared solo para programación y metadatos. Conservar frame rates racionales, incluyendo 30000/1001 y 60000/1001.

Resamplear fuentes con deriva; limitar corrección y emitir métricas. Definir política de frame atrasado, ausente y discontinuo. No resolver deriva reiniciando periódicamente todo el pipeline. Ajustes de delay deben declarar rango, consumo y efecto al cambiar en vivo.

### 7.5 Puertas de arquitectura

G0: compilar y reproducir test pattern con audio en ambos SO.

G1: cámara real + archivo + composición + grabación de 30 minutos, A/V medido.

G2: transferencia de texturas, encoder hardware, HTML alpha y medición de copias.

G3: entrada NDI y SRT con pérdida/reconexión sin bloquear program.

G4: integración Zoom autorizada y retorno verificado por separado en Windows/Linux.

Cada puerta produce ADR, código mínimo ejecutable, resultados, limitaciones y decisión. Si falla un backend, resolver o adaptar la arquitectura antes de construir UI extensa encima.

## 8. Requisitos funcionales detallados

Prioridades: P0 = fundamentos de operación; P1 = producción avanzada; P2 = cobertura completa del alcance. Las prioridades ordenan el trabajo y todas forman parte del alcance. La asignación de cada requisito a un hito se registra en la matriz de ejecución según sus dependencias.

### 8.1 Proyectos y recursos — PRJ

- PRJ-001 [P0]: crear, abrir, guardar y guardar como; formato versionado con UUID estables. Guardado atómico, backup anterior y recuperación de autosave.
- PRJ-002 [P0]: resolución, FPS racional, frecuencia de audio, nombres de buses y rutas por proyecto. Validar cambios que requieren reiniciar una salida.
- PRJ-003 [P0]: catálogo de assets con ruta relativa, ruta original, hash opcional y estado. Relink individual y por carpeta, sin perder in/out ni capas.
- PRJ-004 [P1]: paquete portable con manifest y assets seleccionados; no incluir claves ni tokens.
- PRJ-005 [P1]: importar/exportar configuraciones de dispositivos y atajos separadas del proyecto; migraciones y detección de dispositivo faltante.
- PRJ-006 [P1]: undo/redo de edición; no revertir transmisiones o grabaciones mediante un undo silencioso. Historial de acciones en vivo separado.
- PRJ-007 [P1]: recuperación tras cierre abrupto; no reanudar emisiones públicas automáticamente por defecto. Modo unattended requiere política configurada previamente.

Aceptación: proyecto creado en Windows abre en Linux con rutas relativas; recursos no disponibles quedan identificados, conservan configuración y no impiden cargar el resto.

### 8.2 Entradas — IN

- IN-001 [P0]: cámara USB y capturadora soportada; listar resolución, FPS, pixel formats y audio asociado. Mensajes claros ante dispositivo ocupado o desconectado.
- IN-002 [P0]: archivos de video/audio mediante lista de codecs realmente disponibles. MP4/MOV/MKV como contenedores objetivo; H.264 y PCM/AAC según build. No prometer todos los perfiles por extensión.
- IN-003 [P0]: play/pause/stop, seek, loop, in/out, velocidad de reproducción donde backend lo soporte, tiempo transcurrido/restante y acción al final.
- IN-004 [P0]: imagen PNG/JPEG, color, negro, barras y audio de prueba. PNG conserva alpha.
- IN-005 [P0]: captura de pantalla/ventana con cursor configurable y manejo de cambios de tamaño; permisos Wayland visibles.
- IN-006 [P1]: NDI discovery, selección de fuente, audio, metadata/tally y pérdida/reconexión. Distinguir recepción HX de capacidad de emitir HX.
- IN-007 [P1]: SRT caller/listener/rendezvous según biblioteca, latencia, stream ID, passphrase guardada como secreto, métricas de red.
- IN-008 [P1]: recepción RTSP y HTTP/HLS; RTMP mediante listener/servicio de ingesta explícito. No presentar una URL RTMP de salida como receptor funcional.
- IN-009 [P0]: HTML local/remoto con alpha, viewport, FPS, refresh, reload, mute, zoom y entrada interactiva en modo edición.
- IN-010 [P1]: secuencias de imágenes y stinger con alpha; slideshow con duración y transición.
- IN-011 [P1]: entrada de audio de dispositivo, archivo, red y extracción de fuente audiovisual; remapeo de canales.
- IN-012 [P1]: entrada derivada de preview, program y salida interna; prevenir ciclos de grafo.
- IN-013 [P2]: documentos y presentaciones: PDF/imágenes nativos; PPTX mediante conversión o captura. La reproducción editable de animaciones PowerPoint no se garantiza en Linux.
- IN-014 [P2]: video delay configurable, memoria/disco acotados; discontinuidad y pérdida de historial visibles. No es Instant Replay.
- IN-015 [P2]: DVD y formatos legacy en matriz, con viabilidad y limitaciones explícitas; no saltar protecciones ni depender de librerías no distribuibles.
- IN-016 [P2]: OMT: investigar SDK, plataformas y licencia; implementar adaptador si viable, o mantener bloqueo documentado.
- IN-017 [P0]: lifecycle `offline → opening → ready → playing/paused → reconnecting/error`; placeholder configurable por fuente.
- IN-018 [P1]: suspensión de fuentes no utilizadas, prewarm y miniaturas limitadas. Program, grabación ISO y fuentes referenciadas mantienen recursos según dependencia.

Aceptación: desconectar una cámara durante un stream conserva el resto de la mezcla; reconectar permite recuperar su identidad sin duplicar la entrada. HTML fallido no congela el engine.

### 8.3 Mezclador y transiciones — MIX

- MIX-001 [P0]: preview independiente de program; seleccionar preview no cambia la emisión.
- MIX-002 [P0]: cut y auto fade con duración configurable en frames y milisegundos; T-bar manual con progreso continuo.
- MIX-003 [P1]: wipe, slide, zoom, fly y transiciones de movimiento equivalentes definidas individualmente en el catálogo; easing y dirección.
- MIX-004 [P1]: stinger con punto de corte y audio; prewarm antes de permitir TAKE.
- MIX-005 [P1]: merge entre escenas con correspondencia por UUID de capa; especificar interpolación de posición, escala y alpha.
- MIX-006 [P0]: fade to black con política independiente para audio; indicador inequívoco y reversión controlada.
- MIX-007 [P0]: definir si una transición en curso puede cancelarse o completarse; segundo TAKE no debe producir estado indefinido.
- MIX-008 [P1]: Quick Play configurable: transición + reproducción + política de reinicio sin saltos inesperados.
- MIX-009 [P1]: mezclas auxiliares preview/program con transiciones propias y ruteo independiente.

Aceptación: cut ejecutado sobre grafo prewarm toma efecto dentro de dos frames de producción p95 en equipo de referencia. Esto no mide la latencia de red ni la del monitor externo.

### 8.4 Capas, composición y efectos — COMP

- COMP-001 [P0]: escenas con capas referenciando entradas; z-order, posición, escala, crop, rotación 2D, alpha, anchor y aspect fit/fill/stretch.
- COMP-002 [P0]: editor visual con selección, guías, safe areas, alineación y valores numéricos; edición de preview segura.
- COMP-003 [P1]: 8 overlays independientes con orden, entrada, duración y transiciones; activar overlay no altera la selección de program.
- COMP-004 [P1]: escenas anidadas y flatten layers con contrato explícito de audio y transformación; validar DAG y profundidad máxima documentada.
- COMP-005 [P1]: chroma/luma key, tolerancia, suavizado, despill, máscara y preview de matte.
- COMP-006 [P1]: exposición/ganancia, contraste, saturación, balance, lift/gamma/gain y LUT 3D en formato soportado; bypass por efecto.
- COMP-007 [P1]: scopes: waveform, vectorscope e histograma; coste de análisis limitado.
- COMP-008 [P2]: máscaras, bordes, sombra y layouts virtuales 2.5D; movimientos de cámara virtual. Importar sets propietarios no está implícito.
- COMP-009 [P1]: textos básicos, reloj, countdown, ticker y scoreboard por HTML o componente propio; actualización por API/datos.
- COMP-010 [P2]: telestrator con trazo, color, grosor, borrar y limpiar; salida como capa independiente; control remoto autenticado opcional.
- COMP-011 [P0]: SDI/HD/SDR Rec.709 como pipeline inicial; rango y matriz explícitos. Soportar Rec.601 cuando corresponda. HDR y gestión avanzada requieren ADR y pruebas; no conversión silenciosa incorrecta.
- COMP-012 [P2]: interlazado y desentrelazado por adaptador; declarar dominancia de campo. Aceptación por patrones de prueba, no solo lectura de metadata.

Aceptación: bordes con alpha sin halos en imagen de prueba, chroma sin contaminar capas inferiores y escena anidada sin feedback recursivo.

### 8.5 Audio — AUD

- AUD-001 [P0]: float32 interno, 48 kHz baseline; resampleo de entradas con sample rates diferentes.
- AUD-002 [P0]: gain, fader, mute, solo de monitorización, pan/balance, phase invert, medidores peak/RMS y clipping.
- AUD-003 [P0]: master, monitor y buses auxiliares nombrables. Objetivo inicial de producto: al menos siete auxiliares; validar contra auditoría de referencia.
- AUD-004 [P1]: matriz por fuente y canal; buses mono, estéreo y multicanal según salida; pre/post fader explícito.
- AUD-005 [P0]: audio-follow-video opcional por fuente, fade y reglas para escenas que comparten una misma entrada.
- AUD-006 [P1]: delay positivo para sincronización; compensación negativa solo mediante buffering del video o de otras rutas, nunca como valor ficticio.
- AUD-007 [P1]: EQ paramétrico, compresor, limiter y gate con bypass, parámetros persistentes y medición de reducción.
- AUD-008 [P1]: loudness integrado/short-term y true peak mediante implementación validada; objetivos configurables.
- AUD-009 [P0, M2/M4]: mix-minus por destino remoto. Verificar el ruteo con señales identificables en M2 y el retorno con participantes reales en M4. Ruteo que impida devolver audio de una reunión al mismo enlace; no sumar audio mixto y por participante duplicando voces.
- AUD-010 [P1]: PFL/AFL, selección de dispositivo monitor y alertas de pérdida. Solo no debe silenciar program salvo modo explícito.
- AUD-011 [P2]: plugins de terceros en host aislado, formatos soportados por plataforma y lista de compatibilidad; bypass automático ante crash.
- AUD-012 [P1]: audio multitrack en grabaciones e ISO; manifest que relacione pistas, buses y fuentes.

Aceptación: ensayo de 2 h con patrón flash/beep mantiene A/V dentro de ±40 ms en perfil certificado; mix-minus se verifica con tonos exclusivos por participante, no solo escuchando un programa casual.

### 8.6 Grabación y MultiCorder — REC

- REC-001 [P0]: grabar program en ruta elegida, con preset de codec, bitrate/calidad, FPS, resolución y bus de audio.
- REC-002 [P1]: dos grabadores independientes de programa; detener uno no detiene el otro.
- REC-003 [P1]: ISO por fuentes seleccionadas, pre/post procesamiento configurable y coste estimado.
- REC-004 [P0]: contenedor tolerante a fallos, segmentación y cierre seguro. MKV o fragmented MP4 según validación; remux posterior opcional sin recodificar.
- REC-005 [P0]: disco lleno, ruta inválida o encoder fallido generan error por grabador; preservan stream y medios ya escritos.
- REC-006 [P1]: límites por tamaño/duración, continuidad entre segmentos y nombres con UTC más offset local en manifest.
- REC-007 [P1]: preflight de espacio, throughput y encoder; mostrar GB/h calculados por bitrate y margen.
- REC-008 [P1]: PCM/WAV separado, multitrack, timecode o timeline común en metadata/manifest.
- REC-009 [P2]: presets mezzanine compatibles con las licencias de los códecs disponibles.

Aceptación: interrupción forzada del proceso deja segmentos anteriores reproducibles y pérdida acotada al segmento activo según contenedor; evidencia mediante reproducción y análisis de timestamps.

### 8.7 Streaming y salidas — OUT

- OUT-001 [P0]: RTMP/RTMPS genérico con URL/key; secretos redactados en UI, logs y exports.
- OUT-002 [P1]: hasta cinco destinos independientes con start/stop, estado, bitrate, frames y reintentos por destino.
- OUT-003 [P1]: cuatro rutas SRT con configuración independiente y métricas. Relación entre ruta, encoder y destino visible.
- OUT-004 [P1]: cuatro rutas externas de video ruteables desde program, preview, mix, entrada o multiview; elegir bus de audio.
- OUT-005 [P1]: dos fullscreen en monitores seleccionados; hotplug y cambio de resolución manejados sin parar program.
- OUT-006 [P1]: salidas NDI con nombre y tally; alpha/multicanal cuando backend lo permita.
- OUT-007 [P1]: cuatro rutas virtuales internas publicables a adaptadores; distinguirlas de dispositivos webcam virtuales del SO.
- OUT-008 [P2]: cámara virtual y audio virtual para apps de reuniones. Instalador explica requisitos de driver y permisos; no prometer soporte sin instalación real.
- OUT-009 [P2]: SDI/HDMI vía tarjetas certificadas; selección de modo, audio embebido, key/fill y referencia externa cuando hardware/SDK lo soporte.
- OUT-010 [P1]: salida LAN monitorizable con endpoint documentado y clientes probados; latencia declarada. No usar término de producto ajeno como garantía de compatibilidad.
- OUT-011 [P1]: múltiples bitrates mediante encoders explícitos y preflight de sesiones hardware; compartir bitstream solo si parámetros son iguales.
- OUT-012 [P0]: reconexión con backoff acotado, jitter, cancelación y conteo; fallo de destino no bloquea compositor ni grabador.

Aceptación: cortar red de un destino 60 s y recuperarla; otros destinos continúan. Error de autenticación no entra en reintento infinito sin feedback. Redundancia entre dos máquinas no se afirma por contar con dos destinos.

### 8.8 Invitados y reuniones — MTG

Modelo común: `MeetingSession`, `Participant`, `MediaTrack`, `ReturnRoute`, `PermissionState`. Identidad estable separada del nombre visible; reasignar entrada cuando el participante reconecta. La resolución recibida depende del proveedor, cuenta, red y sesión; no garantizar 1080p individual.

- MTG-001 [P1]: Zoom como integración prioritaria. Spike separado Windows/Linux de unión operada por una persona, permisos de medios, selección de participantes, pantalla compartida y lifecycle.
- MTG-002 [P1]: no confundir Meeting SDK con Video SDK; este último no implica acceso a reuniones Zoom existentes.
- MTG-003 [P1]: evaluar SDK/RTMS según uso permitido y coste. Meeting SDK para aplicación operada; RTMS para ingesta autorizada donde corresponda. No suponer que RTMS permite enviar retorno audiovisual.
- MTG-004 [P1]: retorno de video mediante capacidad SDK probada o dispositivo virtual. Retorno de audio por ruta mix-minus validada; la recepción de raw media por sí sola no completa este requisito.
- MTG-005 [P1]: permisos denegados o revocados conservan placeholders y explican solución; el producto no evita avisos de captura ni controles del anfitrión.
- MTG-006 [P1]: Teams vía NDI generado por cliente/configuración compatible; selección de feeds, etiquetas e ingestión de audio real disponible. No afirmar audio aislado si el emisor solo entrega mezcla.
- MTG-007 [P1]: Linux recibe NDI de una máquina Teams compatible en la red; documentar la dependencia de ese emisor externo.
- MTG-008 [P1]: Meet mediante captura de ventana y audio; seleccionar ventana, crop y retorno. Esta ruta recibe la composición visible, no feeds individuales garantizados.
- MTG-009 [P0]: captura genérica sirve también de fallback explícito para Zoom/Teams; debe mostrarse como captura, no integración nativa.
- MTG-010 [P1]: checklist de permisos, audio de retorno, eco, pantalla compartida, nombres, conectividad y consentimiento antes de emitir.
- MTG-011 [P1]: credenciales fuera del proyecto; tokens de corta duración, OAuth donde corresponda y firma de credenciales en servicio seguro cuando proveedor lo requiera. No incluir client secrets en binario distribuido.

Aceptación específica: cuatro invitados reales, reconexión de uno, mute, cámara apagada y pantalla compartida; rutas sin duplicación ni eco. Validar ruta de audio y retorno independientemente del video. Zoom ocho invitados se convierte en perfil ampliado sujeto a límites medidos.

Meet Media API no se usará como dependencia: Google anunció apagado el 15 de enero de 2027. La API REST de reuniones no es sustituto del acceso a medios en tiempo real.

### 8.9 Playlists, rundown y canal — AUTO

- AUTO-001 [P0]: lista ordenada de clips, duración, in/out, loop, siguiente y acciones al terminar. Fuente faltante no bloquea toda la lista.
- AUTO-002 [P1]: rundown con eventos de transición, overlay, clip, audio y espera; estado por elemento y edición del futuro sin alterar el actual.
- AUTO-003 [P1]: programación por hora local y zona IANA; almacenar instante UTC y regla original. Política explícita ante horario inexistente/repetido, cambio de zona y salto de reloj.
- AUTO-004 [P1]: hard start, soft start, manual hold y fallback; prioridades y conflictos visibles antes de activar.
- AUTO-005 [P1]: triggers por fin de clip, transición, cambio de estado y hora. Debounce, límite de recursión y protección frente a loops.
- AUTO-006 [P1]: macros compuestas por comandos validados, pausa, condición, timeout y error; cancelación segura.
- AUTO-007 [P2]: scripting con API restringida en proceso aislado y presupuesto CPU/memoria. No ejecutar scripts arbitrarios en callback realtime.
- AUTO-008 [P1]: modo canal unattended con slate/video de respaldo precargado, watchdog de fuentes, reintentos y política de arranque autorizada por configuración.
- AUTO-009 [P1]: ensayo en seco que liste acciones sin emitir ni modificar destinos reales.
- AUTO-010 [P1]: persistir cursor y ejecución; después de restart no disparar nuevamente acciones ya confirmadas. Idempotencia para evitar doble grabación o doble TAKE.

Aceptación: programación de 24 h con archivos faltantes, fuente caída y evento tardío; emitir respaldo y registrar decisiones. Un watcher de proceso no constituye failover broadcast entre máquinas.

### 8.10 Datos, HTML y contenido social — DATA

- DATA-001 [P1]: fuentes JSON/CSV locales o HTTP con refresh, timeout, esquema y último valor válido; mapeo a textos y propiedades.
- DATA-002 [P1]: datos externos nunca pueden ejecutar comandos del engine por contener texto especial.
- DATA-003 [P1]: gráficos HTML reciben datos por canal seguro con namespace por fuente; hot reload de página en preview y promoción a program.
- DATA-004 [P2]: ingestión de comentarios públicos donde exista API autorizada, cola de moderación, aprobar/quitar y mostrar en overlay. No prometer acceso universal a redes.
- DATA-005 [P1]: template HTML original de lower third, ticker, reloj y scoreboard básico; documentación para incorporar widgets existentes.

### 8.11 Control, PTZ y tally — CTRL

- CTRL-001 [P0]: atajos locales y globales donde SO lo permita, conflictos, asignación por UUID y modo aprendizaje.
- CTRL-002 [P1]: MIDI input/output, feedback y debounce; perfiles importables.
- CTRL-003 [P1]: HTTP/WebSocket con comandos estables, auth y eventos versionados; panel remoto responsive.
- CTRL-004 [P1]: PTZ mediante VISCA over IP y ONVIF según equipo certificado; pan/tilt/zoom, velocidad, presets y estado. Validar variantes del protocolo.
- CTRL-005 [P1]: inhibit de movimiento de cámara al aire configurable; advertencia antes de recall.
- CTRL-006 [P1]: tally program/preview consistente para fuentes compartidas y escenas; NDI y adaptador de hardware configurable.
- CTRL-007 [P2]: integración de Stream Deck/controladores mediante protocolo público, MIDI o plugin específico; no depender de DLL Windows para Linux.
- CTRL-008 [P1]: activadores: actualizar luces/faders/controladores al cambiar estado; reconexión recupera estado actual, no solo futuros eventos.

## 9. Experiencia de operación

Apple y Dieter Rams son referencias de claridad, precisión y sobriedad. LiveForge debe sentirse como un producto cuidado desde la instalación hasta la operación al aire. El diseño visual, los iconos y la organización de la interfaz serán originales.

- **Jerarquía.** Program y el estado de emisión tienen prioridad visual. Preview, audio y controles de transición se encuentran siempre en posiciones previsibles. Los acentos de color se reservan para estados y acciones que requieren atención. Cada estado crítico tiene también texto o icono distinguible.
- **Claridad.** Cada control tiene un nombre reconocible y muestra su efecto o estado. Las pantallas de configuración anticipan qué ajustes requieren reiniciar una fuente o interrumpir una salida. Las alertas identifican el problema, su alcance y la acción disponible.
- **Densidad gradual.** La vista inicial ofrece lo necesario para preparar y operar un vivo. Ruteo, efectos, automatización y diagnósticos se abren en paneles contextuales que pueden fijarse. Teclado, atajos configurables y layouts guardables permiten operar con rapidez sin cambiar la ubicación de los controles al aire.
- **Sistema visual propio.** Definir tipografía, espaciado, iconografía, contraste, foco, estados y movimiento con componentes Qt/QML reutilizables. Aplicarlos también al instalador, la primera apertura, estados vacíos, errores y recuperación. Usar movimiento breve para orientar al operador. La interfaz debe seguir siendo legible con pantallas pequeñas y escalado del sistema.

### 9.1 Ventana principal

El espacio principal se organiza alrededor de Program, Preview y el banco de fuentes. CUT, AUTO, duración, T-bar y FTB están disponibles durante el vivo. Audio master, grabación, transmisión y estado general permanecen visibles. El inspector, la mezcla avanzada, el rundown, las salidas y los invitados se abren según la tarea. Las métricas detalladas se consultan desde el estado general y una alerta crítica sigue visible con el panel cerrado.

### 9.2 Reglas de interacción

- Acciones de preview y edición no cambian program sin TAKE o control explícito.
- Indicadores de emisión/grabación siempre visibles; fallo y actividad nunca comparten el mismo aspecto.
- Confirmar operaciones que cortan una emisión activa o reemplazan un proyecto, salvo modo operador configurado.
- Acción de emergencia: cortar a respaldo/negro y silenciar según perfil, accesible por atajo.
- Sin diálogos modales que capturen teclado durante operación normal.
- Escala UI, navegación por teclado, foco visible y estados distinguibles además del color.
- Layouts guardables y restaurables; mínimo de pantalla objetivo 1920×1080, UI utilizable a 1366×768 mediante paneles.
- UI en inglés inicialmente con estructura de traducción a español; no bloquear arquitectura por localización.

### 9.3 Configuración de entrada

Pestañas: General, Playback, Transform, Layers, Color/Key, Audio, Triggers, PTZ, Diagnostics. Separar propiedades editables en vivo de las que reinician la fuente. Mostrar costo estimado y formatos negociados, no solo valores solicitados.

### 9.4 Aceptación de UX

En cada SO, probar el candidato con al menos una persona familiarizada con producción en vivo y otra nueva en LiveForge. Darles objetivos de trabajo y material de prueba. Registrar éxito, pedidos de ayuda, errores, tiempo y bloqueos. Verificar estos recorridos:

1. Instalar, abrir un proyecto de ejemplo y ubicar Program, Preview, grabación y transmisión.
2. Agregar cámara, clip y gráfica. Preparar una toma, hacer un corte, ajustar audio y grabar. La preparación no puede alterar Program.
3. Detectar una cámara desconectada y un stream caído. Identificar qué sigue al aire y recuperar la operación.
4. Abrir ruteo o rundown y volver a la vista de operación. Repetir las acciones críticas por teclado y con escalado del SO.

Para aprobar la versión instalable, ambos perfiles deben completar las tareas críticas sin asistencia durante el ensayo final. Corregir y repetir cualquier paso con un cambio accidental al aire, un estado crítico ambiguo o un bloqueo de teclado. Revisar legibilidad a 1366×768 y la vista completa a 1920×1080.

## 10. Modelo de datos y API

Entidades: Project, Asset, Source, Scene, Layer, Mix, OverlayChannel, AudioBus, AudioRoute, OutputRoute, EncoderProfile, Recorder, StreamDestination, MeetingSession, ScheduleEvent, Macro, Shortcut, DeviceBinding y Capability.

Ejemplo mínimo de proyecto, ilustrativo y no esquema final:

```json
{
  "schemaVersion": 1,
  "id": "project-uuid",
  "name": "Interview",
  "video": {"width": 1920, "height": 1080, "fps": {"num": 30000, "den": 1001}, "colorSpace": "rec709"},
  "audio": {"sampleRate": 48000},
  "sources": [{"id": "cam-1", "type": "camera", "deviceBinding": "studio-cam", "fallback": "slate-1"}],
  "scenes": [{"id": "scene-1", "layers": [{"id": "layer-1", "sourceId": "cam-1", "z": 0}]}],
  "mixes": [{"id": "main", "preview": "scene-1", "program": "slate-1"}],
  "secretReferences": []
}
```

UUIDs reales en producción; ejemplos breves solo para legibilidad. Referencias a secretos almacenan identificadores, jamás valores.

Comando:

```json
{"protocolVersion":1,"requestId":"uuid","command":"mix.transition","params":{"mixId":"main","targetId":"scene-1","type":"fade","durationFrames":15},"expectedRevision":42}
```

Respuesta distingue `accepted` de `completed`; incluir requestId, revisión y error estructurado. Eventos contienen sequence, engineInstanceId, monotonic timestamp y revision. Cliente que pierde secuencia solicita snapshot. Comandos repetidos con mismo requestId no se ejecutan dos veces dentro de ventana de idempotencia documentada.

Errores mínimos: DEVICE_UNAVAILABLE, FORMAT_UNSUPPORTED, PERMISSION_DENIED, PROVIDER_PERMISSION_REQUIRED, RESOURCE_EXHAUSTED, OUTPUT_AUTH_FAILED, DISK_FULL, GRAPH_CYCLE, REVISION_CONFLICT, TIMEOUT y CAPABILITY_UNAVAILABLE.

REST propuesto: `/api/v1/state`, `/capabilities`, `/devices`, `/projects`, `/commands`, `/health`; WebSocket `/api/v1/events`. Engine local usa named pipe o Unix domain socket cuando sea posible; API de red desactivada por defecto y limitada a loopback si se habilita sin configuración remota.

## 11. Seguridad y aislamiento

Tokens de control, roles operador/solo lectura y allowlist de orígenes. No exponer servidor en todas las interfaces por defecto. Para control LAN, exigir configuración explícita, autenticación y TLS o proxy documentado.

HTML externo no recibe acceso a sistema de archivos, secretos, comandos ni red privilegiada del engine. URLs y assets se validan. Permitir sitios locales para overlays es una opción explícita con políticas de origen. Limitar tamaño, FPS, memoria y reinicios por página.

Validar paquetes de proyecto contra path traversal, ZIP bombs y assets maliciosos. Secretos en almacén del SO donde exista; alternativa cifrada documentada. Logs redactados. No persistir passwords de reuniones en bundles.

Scripts y plugins aislados, con permisos claros y cancelación. No incorporar telemetría cloud por defecto. Reporte diagnóstico exportable revisable antes de compartir, sin claves ni medios personales.

## 12. Rendimiento, confiabilidad y observabilidad

Objetivos iniciales a confirmar en equipos certificados:

- Frame budget de 16,67 ms para 60 fps; compositor p95 objetivo inferior al 70% del presupuesto en perfil Producción.
- Cut y comandos prewarm aplicados dentro de dos frames p95; UI responde a comandos locales en menos de 100 ms p95 sin incluir carga de assets.
- Medición de late, dropped y duplicated frames por rama y por razón; no ocultar duplicados para reportar cero pérdidas.
- Desfase A/V ±40 ms en prueba continua; discontinuidades reportadas separadamente.
- Colas con límite y métricas de ocupación; ningún destino tiene backpressure no acotado sobre program.
- Memoria estable tras warm-up: evaluar crecimiento neto en ventanas de varias horas y rechazar crecimiento sostenido sin causa; fijar umbral absoluto tras baseline.
- Reinicio de browser/meeting worker sin reiniciar engine. Engine caído implica interrupción; recuperación no equivale a salida sin cortes.
- Guardado de proyecto no bloquea hilo audiovisual.

Logs estructurados con UTC, reloj monotónico, process, source/output y requestId. Métricas: frame time CPU/GPU, encode time, queue depth, underruns, resampling ratio, red, reconexiones, espacio y velocidad de disco. Ring buffer de eventos para diagnóstico, cuotas y rotación. Panel con explicación y acción sugerida.

## 13. Fallos y comportamiento esperado

| Evento | Acción esperada | Qué preservar |
|---|---|---|
| Cámara desconectada | Placeholder y reconexión | Identidad, escena y audio de otras fuentes |
| HTML bloqueado | Reiniciar worker con límite | Program y demás overlays |
| Red de un destino caída | Reconectar rama | Grabación y otros destinos |
| Disco lleno | Parar grabador afectado y alertar | Emisión y archivos cerrados |
| Plugin de audio caído | Bypass o silencio de ruta según política | Engine y otros buses |
| GPU device lost | Intentar recuperar; informar interrupción | Proyecto y logs |
| UI caída | Engine continúa; UI reconecta | Emisión y grabación |
| Zoom revoca permiso | Silenciar/congelar según política y explicar | Producción local |
| Clip faltante | Saltar o fallback configurado | Continuidad del rundown |
| Mismo comando repetido | Deduplicar | Una sola acción real |

No cortar automáticamente a una cámara inesperada por fallar otra. Política de fallback por fuente y por producción, con prioridad explícita.

## 14. Pruebas y criterios de aceptación

### 14.1 Capas de verificación

Unitarias para matemáticas de mezcla, transformaciones, grafo, reloj, ruteo, idempotencia y migraciones. Integración para pipelines reales y recuperación. End-to-end para operación completa con archivos de referencia. Hardware-in-loop para capturadoras, PTZ, tally, GPU y SDI. Pruebas de proveedor con cuentas autorizadas, separadas de CI público.

Fixtures originales: barras con contador de frames, flash/beep sincronizado, alpha premultiplicado/no premultiplicado, clips VFR y CFR, distintas matrices de color, multicanal con tonos identificables, archivo corrupto y redes degradadas. Guardar seeds y configuración para reproducibilidad.

### 14.2 Escenarios obligatorios

AT-001: producción 1080p con cámara, archivo, HTML transparente y audio; cortar, fundir, grabar y emitir a receptor local real.

AT-002: cambiar preview sin afectar program; verificar por hash/contador de captura de salida.

AT-003: overlays simultáneos y escena anidada sin ciclos; frame final comparado con tolerancia definida.

AT-004: 2 h A/V y deriva con fuente de reloj diferente.

AT-005: dos grabadores, múltiples destinos e ISO; detener una rama conserva otras.

AT-006: fallos de red, disco, fuente, browser y UI según tabla de fallos.

AT-007: mix-minus con señal exclusiva por participante y retorno de programa comprobado.

AT-008: apertura del mismo paquete Windows/Linux y migración de esquema anterior.

AT-009: carga de 1.000 entradas configuradas sin activarlas todas; medir tiempo y recursos.

AT-010: 8 h perfil Producción y 72 h perfil Canal; reporte con máximos, percentiles, pérdidas y discontinuidades.

AT-011: Wayland/X11: permiso de captura, cancelación, cambio de ventana y reinicio.

AT-012: secretos ausentes de export, logs y crash report; API no autenticada rechazada.

AT-013: teclado/MIDI generan una sola acción; feedback recuperado al reconectar.

AT-014: schedule con eventos atrasados, reinicio y cambio de zona; sin duplicar acciones.

AT-015: instalación en máquina limpia por SO, sin herramientas de desarrollo ni SDK opcionales; capacidades faltantes explicadas.

### 14.3 Definition of Done

Cada requisito necesita implementación real, manejo de error, persistencia si aplica, prueba pertinente, documentación y estado por SO. Código que solo compila no está validado. CI Linux no certifica Windows ni hardware. No marcar una prueba manual como aprobada si no se ejecutó; registrar `not_run` y motivo.

Cada release adjunta manifest de versiones, SBOM, instaladores, changelog, matriz de capacidades, resultados y límites conocidos. La aceptación del producto completo requiere auditar todo el alcance.

## 15. Inventario de capacidades y trazabilidad

Crear `docs/requirements.csv` con columnas `id,behavior,priority,windows_status,linux_status,test_id,evidence,dependency,notes,milestone`.

Auditar manual oficial v29 y pantallas accesibles de una instalación autorizada. Registrar diferencias entre v29 y tabla comercial actual. Si la compra actual agrega funciones posteriores, no incorporarlas automáticamente a v29. Capturar nombres y comportamiento, no copiar recursos gráficos.

Áreas a auditar: presets, controles de video, clocks, categorías, pause inputs, overlays, opciones de rendimiento y decoders, todas las variantes de entradas, layers, triggers, audio plugins y buses, tolerancia a fallos de grabación, salidas/key-fill, streaming por destino, LAN, shortcuts/activators, PTZ/tally, scripting, datos, multiview, social y telestrator. Exclusiones se marcan, no desaparecen.

La auditoría es primera tarea del proyecto; impide afirmar que una lista resumida de la página de compra es una especificación exhaustiva.

## 16. Plan de implementación con entregas ejecutables

El [plan de ejecución](PLAN_EJECUCION.md) define dependencias, pruebas por hito y la aprobación del producto instalable.

### M0 — Inventario y spikes

Entregables: matriz, ADRs, probe de dependencias, test pattern audiovisual, benchmarks GPU/HTML, plan Zoom y hardware. Aceptación: G0/G1 en ambos SO y riesgos medidos. No invertir esta fase solo en mockups.

### M1 — Corte vertical operativo

Cámara + archivo + imagen/color + audio, preview/program, cut/fade, una escena con capas, un HTML, grabación y RTMP a receptor de prueba. Proyecto persistente, UI y diagnóstico básico. Aceptación: AT-001/002, prueba de 2 h del perfil Corte M1 y ensayos separados de desconexión de cámara y destino RTMP en ambos SO. Verificar continuidad de program y grabación y medir el desfase A/V.

### M2 — Composición y audio de producción

Ocho overlays, escenas anidadas, chroma/color, stinger/merge, buses, DSP, audio-follow-video y mix-minus. Aceptación: perfil Base de 2 h, AT-003/004, ruteo de mix-minus con señales identificables, alpha y ausencia de audio duplicado por escenas.

### M3 — Transporte y salidas múltiples

NDI/SRT/RTSP, rutas externas, fullscreen, encoders/destinos independientes, segundo grabador e ISO. Fallos aislados y preflight de recursos. Validación de perfiles por backend.

### M4 — Reuniones

Zoom validado por SO, Teams NDI y Meet captura, identidad de participantes, pantalla compartida y retorno. Sin prometer controles que el proveedor no expone. AT-007 y casos de permisos/reconexión.

### M5 — Operación de canal y control

Rundown, programación, fallback, macros, datos, control remoto, MIDI, PTZ, tally y monitor LAN. Prueba Canal 72 h.

### M6 — Cobertura avanzada y certificación

Telestrator, virtual sets, cámara virtual, SDI/key-fill, plugins, legacy y adaptadores restantes. Certificación Windows/Linux y hardware acordado, cierre de matriz de requisitos, instalación limpia, guía de operación y ensayo de los cuatro flujos de producción. El responsable de producto aprueba la versión final contra §1 y el plan de ejecución.

El orden puede ajustarse mediante ADR por dependencias; nunca declarar funciones futuras como completadas. No existe una estimación temporal confiable antes de M0. Tras cada milestone, recalcular alcance restante por complejidad y evidencia.

## 17. Organización del repositorio

```text
apps/desktop/
apps/engine/
apps/remote-control/
core/clock/
core/graph/
core/video/
core/audio/
core/state/
core/commands/
adapters/capture/
adapters/network/
adapters/outputs/
adapters/meetings/
workers/browser/
workers/plugins/
schemas/
assets/original/
tests/unit/
tests/integration/
tests/e2e/
tests/fixtures/
tools/diagnostics/
tools/benchmarks/
packaging/windows/
packaging/linux/
docs/adr/
docs/requirements.csv
docs/capabilities.md
docs/validation.md
docs/progress.md
CMakePresets.json
AGENTS.md
README.md
```

Builds de desarrollo y release, presets por SO y compiladores. Dependencias fijadas por versión/hash; no descargar SDK propietarios sin autorización o términos aceptados. Instalar extras por rutas documentadas y detectarlos sin hardcodear carpetas personales.

CI: format/lint, compile y unitarias en Windows/Linux; integración software con fixtures; sanitizers en jobs compatibles. GPU/SDK/hardware en runners dedicados y con artefactos de diagnóstico. Instalar en máquina limpia antes de release. No presentar fallback de software como benchmark del backend GPU.

## 18. Distribución y licencias

Instalador Windows y paquete Linux nativo objetivo; AppImage/Flatpak solo después de comprobar acceso a GPU, dispositivos, SDK y permisos. Motor headless opcional no implica que la captura de escritorio funcione sin sesión gráfica.

Inventario de licencias para Qt, GStreamer/plugins, FFmpeg si se utiliza, CEF, NDI, Zoom, codecs y SDK de fabricantes. Fijar política de linking y redistribución por componente. ASIO, drivers de cámara virtual y plugins no se incluyen por mera disponibilidad técnica. SBOM y avisos de terceros en release.

No firmar binarios con certificados inexistentes; documentar distribución de desarrollo y ruta para firma real. Actualizaciones nunca reinician aplicación durante emisión sin decisión explícita del operador.

## 19. Riesgos y decisiones pendientes

| Riesgo | Impacto | Resolución requerida |
|---|---|---|
| Copias CPU/GPU excesivas | Frames tardíos y calor | Benchmark G2 antes de escalar |
| SDK Zoom y políticas | Integración bloqueada/costosa | Spike y ruta SDK/RTMS validada |
| Drivers distintos | Capacidad variable por entorno | Matriz por equipo y backend |
| HTML pesado | Consumo o crash | Aislamiento, cuotas y fallback |
| Deriva de audio | Programa desincronizado | Reloj, resampling y pruebas largas |
| Sesiones de encoder | Salidas no inician | Preflight y fallback explícito |
| UI extensa sin motor | Producto aparente | Cortes verticales reales |
| Alcance legacy no auditado | Cobertura incompleta | Inventario trazable |
| Licencias | Distribución inviable | ADR por dependencia |
| Automatización inesperada | Cambio erróneo al aire | Dry-run, idempotencia y permisos |

Pendientes que no bloquean M0: nombre definitivo, GPU principal, capturadoras a certificar, cantidad habitual de fuentes activas y resolución prioritaria. Defaults: app de escritorio local, Windows/Linux x86-64, 1080p primero, datos locales, sin cuenta obligatoria ni telemetría.

## 20. Instrucciones obligatorias para Codex

1. Leer este documento completo y cualquier AGENTS.md existente antes de modificar el repositorio.
2. Inspeccionar archivos existentes y conservar cambios del usuario. Si el repo está vacío, crear esqueleto mínimo; no reescribir un proyecto existente sin necesidad.
3. Crear `docs/progress.md`, `docs/requirements.csv` y ADRs. Separar hechos verificados, objetivos e hipótesis.
4. Empezar por M0 y después M1. No intentar implementar todo en una sola respuesta ni resolver el PRD con una maqueta.
5. Entregar funcionalidad audiovisual real en cada corte vertical. Las pruebas de stream usan un receptor local; no emitir públicamente por defecto.
6. No fabricar métricas ni estados de conexión. Usar fixtures solo en modo de prueba identificado.
7. Conservar interfaz compartida y adaptadores por SO; no contaminar núcleo con includes Windows no protegidos.
8. No inventar APIs de proveedores. Consultar documentación oficial actual cuando se implemente cada integración.
9. No incluir credenciales ni SDK restringidos en git. Si falta dependencia externa, producir probe y mensaje accionable; continuar con trabajo independiente.
10. Mantener build y pruebas pertinentes; registrar plataforma no ejecutada. No afirmar prueba Windows por ejecutar cross-compilation Linux.
11. Documentar comportamiento de errores y recuperación al implementar, no como tarea final.
12. Final de cada sesión: qué cambió, cómo ejecutarlo, qué se probó, limitaciones y siguiente tarea concreta. Actualizar progreso sin marcar pendientes como hechos.
13. Cuando el contexto se agote, dejar checkpoint del repo y estado reproducible. Reanudar por el primer requisito incompleto, sin rehacer todo.
14. No rebajar alcance por comodidad. Proponer cambios mediante ADR y dejar la matriz actualizada si aparecen bloqueos técnicos.

### Prompt inicial sugerido

```text
Implementa el proyecto definido en PRD_LiveForge.md.
Primero inspecciona el workspace y lee instrucciones existentes.
Trabaja en M0 y el primer corte vertical de M1; el objetivo es un
motor audiovisual real multiplataforma, no una maqueta.
Documenta arquitectura y matriz de capacidades; prueba test pattern,
audio, compositor y grabación en la plataforma disponible.
Configura build/CI para Windows 11 y Ubuntu 24.04 x86-64.
Declara con precisión qué plataforma y hardware pudiste probar.
Continúa por tareas implementables hasta dejar un corte ejecutable.
No uses emisiones públicas ni credenciales reales como defaults.
Actualiza docs/progress.md con comandos, evidencia y próximo paso.
```

### Prompt de continuación

```text
Lee PRD_LiveForge.md, AGENTS.md, docs/progress.md y los ADRs.
Revisa el estado real del repositorio. Continúa con el primer
requisito incompleto del milestone actual. Mantén el alcance y
los contratos existentes; implementa, ejecuta pruebas pertinentes
y actualiza evidencia. No reemplaces integraciones reales por mocks.
```

## 21. Backlog inicial concreto

| ID | Tarea | Dependencia | Cierre observable |
|---|---|---|---|
| BOOT-01 | Inventario del repo y toolchain | Ninguna | Informe reproducible |
| BOOT-02 | Presets CMake y CI dos SO | BOOT-01 | Build en ambos runners |
| BOOT-03 | Esquemas Project/Command | BOOT-01 | Validación y casos inválidos |
| ENG-01 | Reloj monotónico y FPS racional | BOOT-02 | Pruebas de scheduler |
| ENG-02 | Test pattern y tono PCM | ENG-01 | Archivo real verificable |
| ENG-03 | Source lifecycle y bounded queues | ENG-01 | Fallo aislado de fuente |
| GPU-01 | Renderer baseline ambos SO | ENG-02 | Frame compuesto real |
| IO-01 | Cámara y archivo | ENG-03 | Captura y reproducción reales |
| AUD-01 | Mixer master y resampleo | ENG-02 | Tonos y medición A/V |
| REC-01 | Grabación tolerante a fallos | GPU-01/AUD-01 | Segmentos reproducibles |
| UI-01 | Preview/program y CUT/FADE | GPU-01 | Salida cambia por comando |
| WEB-01 | CEF alpha aislado | GPU-01 | Overlay real y crash aislado |
| NET-01 | RTMP a receptor local | REC-01 | Stream recibido y analizado |
| PROJ-01 | Guardado/load y relink | BOOT-03 | Roundtrip y rutas cruzadas |
| QA-01 | Ensayo Corte M1 y diagnóstico | M1 integrado | Reporte por SO con 2 h, sincronía y aislamiento de fallos |

## 22. Fuentes y control de vigencia

Consultadas el 3 de diciembre de 2026. Los requisitos propuestos de arquitectura, UX, rendimiento y etapas son decisiones de este proyecto; no deben atribuirse a estos proveedores.

- NDI, plataformas y dependencias: https://docs.ndi.video/all/developing-with-ndi/sdk/platform-considerations
- NDI, SDK y diferencia entre formatos recibidos/emitidos: https://ndi.video/for-developers/ndi-sdk/
- GStreamer, plugin Vulkan: https://gstreamer.freedesktop.org/documentation/vulkan/index.html
- Zoom, Meeting SDK: https://developers.zoom.us/docs/meeting-sdk/
- Zoom, raw media Windows: https://developers.zoom.us/docs/meeting-sdk/windows/default-ui/advanced-features/raw-data/
- Zoom, raw media Linux: https://developers.zoom.us/docs/meeting-sdk/linux/default-ui/advanced-features/raw-data/
- Zoom, Linux y políticas de uso: https://developers.zoom.us/docs/meeting-sdk/linux/
- Zoom, RTMS y coste/limitaciones: https://developers.zoom.us/docs/rtms/
- Teams, producción NDI/SDI: https://learn.microsoft.com/en-us/microsoftteams/use-ndi-in-meetings
- Google, anuncio de discontinuación de Meet Media API: https://developers.google.com/workspace/meet/release-notes

Revalidar documentación de SDK y permisos al implementar; no asumir que su comportamiento permanecerá igual. La combinación exacta Qt/GStreamer/CEF/GPU y sus licencias aún requiere los ADRs de M0.
