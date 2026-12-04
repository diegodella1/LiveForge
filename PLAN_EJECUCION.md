# LiveForge — Plan de ejecución

El proyecto termina con una versión general instalable y aprobada en Windows 11 y Ubuntu 24.04. La cobertura se mide contra el [PRD](PRD_LiveForge.md), la matriz de capacidades y los cuatro flujos de aprobación. M0–M6 entregan incrementos ejecutables y evidencia acumulada. Las validaciones con hardware y cuentas autorizadas forman parte de la ejecución.

## Plan de cierre desde la 0.32

La 0.32 es una versión de desarrollo con instaladores verificados en CI e inventarios SPDX. El editor incorpora chroma verde y azul por capa de video. La aceptación sigue abierta hasta validar los perfiles prolongados del PRD en los equipos de referencia. [Release 0.32](https://github.com/diegodella1/LiveForge/releases/tag/v0.32.0) · [CI](https://github.com/diegodella1/LiveForge/actions/runs/47279132131)

### Estado de implementación en la rama actual

| Área | Disponible para probar | Implementación pendiente |
|---|---|---|
| Preparación del vivo | Panel de archivos faltantes, entorno de medios y estimación de espacio. | Medir velocidad de escritura y capacidad de encodificación por destino. |
| Composición y datos | Clave de luminancia por capa y títulos vinculados a una fila JSON o CSV. | LUT, supresión de derrame de chroma, transiciones por gráfica, ticker, stingers y procesamiento de audio restante. |
| Transporte | Modos caller, listener y rendezvous de SRT. | NDI, más destinos independientes, métricas por ruta y salidas especializadas. |
| Invitados | Cuatro retornos de audio con exclusión por invitado. | Integraciones de Zoom, Teams y Meet, identidad persistente de invitado y retorno de video. |
| Control y automatización | Panel autenticado, API HTTP v1 y aprendizaje de entradas MIDI desde un navegador compatible. | Eventos por WebSocket, MIDI de salida y feedback, atajos globales, PTZ, tally y ampliar la agenda a transiciones, gráficas y audio. |
| Distribución | Versión 0.34.0 instalada en Omarchy y paquete DEB generado para Ubuntu 24.04 amd64. | Instalador para Windows, aceptación de los paquetes, cobertura de hardware y publicación. |

Los ensayos funcionales y de producción de esta revisión quedan para la ronda de aceptación posterior. [Guía de operación](docs/operacion.md) · [Matriz completa](docs/requirements.csv)

| Hito | Próximo trabajo verificable | Cierre |
|---|---|---|
| M0 | Registrar capacidades de los equipos de referencia. Medir por separado reloj, compositor, navegador y codificación por software o GPU. | G0–G2 con 30 min de cámara y archivo, hardware identificado y evidencia en Windows 11 y Ubuntu 24.04. |
| M1 | Completar captura nativa y recuperación por dispositivo. Validar dos cámaras, pantalla y gráficas durante una transmisión y una grabación. | AT-001/002/006/008/011 y 2 h del perfil Corte. Repetir el recorrido operativo a 1366×768 y 1920×1080. |
| M2 | Completar matriz de audio y retornos, medición de nivel y sincronización. Añadir efectos, key, color y transiciones pendientes en la matriz. | AT-003/004 y perfil Base de 2 h. Verificar señales únicas por bus, capas compartidas y exclusión de la voz propia en el retorno. |
| M3 | Medir pérdidas hasta el cierre de cada grabador. Repetir el ensayo de seis salidas bajo carga sostenida y con perfiles diferentes. Completar NDI y los modos de transporte, destinos y preflight restantes. | AT-005/006/009 y perfil Producción de 8 h. Validar archivos, continuidad, desfase, pérdidas y recuperación con fallos de red y disco. |
| M4 | Probar los cuatro retornos independientes con dispositivos y verificar las rutas autorizadas de Zoom, Teams y Meet. Resolver el ruteo cuando la plataforma entrega audio mixto y feeds individuales. | G4 y AT-007 con cuatro invitados reales, pantalla compartida, mute, pérdida y reconexión. |
| M5 | Extender los inicios programados y el cursor persistente a eventos de transición, gráfica, audio y espera. Completar el respaldo de video, los reintentos, datos, control remoto y hardware de control. | AT-012/013/014 y perfil Canal de 72 h. Validar medios faltantes, eventos tardíos, reinicio y reconexión sin repetir acciones confirmadas. |
| M6 | Cerrar los requisitos avanzados de la matriz, generar instaladores, guías, migraciones, licencias y SBOM. Revalidar los cuatro escenarios con los mismos binarios que se van a distribuir. | AT-010/015, UX del §9.4, instalación/actualización/desinstalación por SO y aprobación de producto. |

Primero se ejecuta el perfil combinado con los archivos de prueba y se comparan los mismos destinos con cada configuración de grabación. Las sesiones con GPU, dos cámaras y escritorios nativos, los servicios de invitados y los controladores físicos requieren acceso a los equipos y cuentas de referencia. Mientras se habilitan, pueden avanzar el motor de composición, la automatización, los instaladores y las pruebas reproducibles de sus contratos.

### Alcance de las entregas

| Entrega | Implementación en orden | Condición de cierre |
|---|---|---|
| 1. Edición de escenas y mesa del operador | Transformación sobre la imagen de Preview, teclado y estados persistentes de salida. Después, escenas y capas con identidad estable, crear/duplicar/renombrar/reordenar, inspector con recorte, rotación, escala y alineación, y undo/redo de edición. Incorporar layouts guardables y atajos para tomas y respaldo. | Abrir un proyecto de la 0.18 y conservar escenas y asignaciones. Duplicar una escena y editar la copia mientras la original sigue al aire. Completar la toma por teclado y comprobar el resultado en el archivo grabado. Validar foco, escalado y alertas a 1366×768 y 1920×1080. |
| 2. Captura y recuperación del vivo | Completar pantalla/ventana con selector y cursor por plataforma. Hacer visible el estado de cámara, pantalla y destino. Agregar autoguardado con recuperación, chequeo previo de fuentes y destino y relink por carpeta. Avanzar en paralelo con la entrega 1. | Elegir, redimensionar, cerrar y volver a compartir una ventana mientras Program graba. Recuperar un proyecto tras cierre abrupto con las salidas detenidas. Completar el vivo de dos cámaras, una pantalla y tres gráficas en Windows 11 y Ubuntu 24.04. |
| 3. Composición y audio de producción | Escenas anidadas y detección de ciclos, transiciones y stingers, key, color y scopes. Overlays con orden, duración, transiciones, reloj y ticker, y datos JSON/CSV. Implementar buses, matriz por fuente, escucha previa (PFL), delay A/V y procesamiento. | Grabar dos escenas que comparten cámara y audio sin duplicar la señal. Verificar capas y transiciones en cuadros grabados, rutas con tonos identificables y sincronía sostenida en el perfil Base. |
| 4. Salidas profesionales e ISO | Separar sesiones de salida y añadir destinos independientes, SRT y NDI de entrada/salida, RTSP de entrada, multiview, fullscreen y salidas auxiliares. Añadir ISO simultáneo con audio, timeline común y chequeo previo de disco/encoder. Investigación de GPU desde la entrega 2. | Grabar Program A/B e ISO con audio alineado. Interrumpir un destino y agotar una ruta de escritura mientras las demás siguen operativas. Verificar las grabaciones y el perfil Producción. |
| 5. Entrevistas remotas | Después de la matriz de audio, implementar retorno mix-minus, identidad y reconexión del invitado. Investigar permisos de Zoom en ambos SO desde la entrega 2. Integrar Teams vía NDI y Meet vía captura con audio, según las rutas aprobadas en el PRD. | Completar una entrevista con cuatro invitados, pantalla compartida, mute, pérdida y reconexión. Confirmar el retorno con señales individuales y comprobar que cada invitado queda excluido de su propio retorno. |
| 6. Canal y control | Evolucionar playlist a rundown editable con precarga e in/out, horarios, prioridades, respaldo y registro persistente de ejecución. Agregar ensayo en seco, macros, API autenticada, panel remoto, MIDI, PTZ y tally. El modelo del rundown puede avanzar mientras se valida el transporte. | Ejecutar 72 h de canal e inyectar medio faltante, evento tardío, pérdida de fuente y reinicio. El canal reanuda el cursor y ejecuta cada acción confirmada una vez. Verificar recuperación de estado en controladores. |
| 7. Cobertura avanzada y entrega general | Cerrar los requisitos P0/P1/P2 restantes de la matriz, incluidos formatos y hardware condicionados, cámara virtual, plugins, telestrator y portabilidad. Resolver los condicionados por implementación o decisión explícita de producto. Preparar migraciones, guías, ejemplos, licencias y SBOM. | Repetir los cuatro escenarios con los mismos instaladores que se van a distribuir. Verificar actualización conservando proyectos, desinstalación, perfiles prolongados y aceptación de UX por plataforma. |

Cada entrega se cierra con resultados enlazados a los IDs de [la matriz](docs/requirements.csv) y registrados en [validación](docs/validation.md). Un instalador de desarrollo puede publicarse tras los smoke tests de ambos paquetes. La aceptación de producción requiere además los recorridos del PRD con hardware real. Para la entrega 2 se necesitan dos cámaras, una sesión gráfica de Windows 11 y otra de Ubuntu 24.04. Para las entregas 4–6 se necesitan destinos de laboratorio, dispositivos de referencia y cuentas autorizadas.

### Referencias de operación

| Recorrido | Referencia | Criterio para LiveForge |
|---|---|---|
| Preparar el primer vivo | SMIX documenta el recorrido desde preparar las fuentes hasta salir al aire. [Guía de primera producción](https://smix.live/ajuda-primeira-producao) | En M1 y M6, ensayar con un proyecto de ejemplo, chequeo de fuentes y una mesa compacta. |
| Preparar y supervisar grabaciones | SMIX documenta grabaciones por cámara y destinos simultáneos. MultiCorder de vMix 29 permite elegir varias fuentes, audio de entrada o bus y carpeta por fuente. [SMIX](https://smix.live/en/help) · [vMix MultiCorder](https://www.vmix.com/help29/MultiCorder.html) | En M3, mostrar fuente, bus, carpeta y estado de cada grabador. Ensayar varias ISO con Program y verificar la continuidad cuando falla una rama. |
| Escucha, retornos y control | vMix 29 ofrece escucha AFL/PFL y hasta ocho buses. SMIX documenta el retorno de invitados y tally en teléfonos. [Mezclador de vMix](https://www.vmix.com/help29/Mixer.html) · [SMIX](https://smix.live/en/help) | En M2–M5, verificar escucha previa independiente, exclusión del invitado en su propio retorno y estado de tally en el control remoto. |
| Salidas | vMix 29 documenta asignaciones independientes de video y overlays para pantalla, multiview, NDI y SRT según la edición. [Salidas de vMix](https://www.vmix.com/help29/SettingsOutputs.html) | En M3, verificar asignación y recuperación de cada destino del PRD con Program activo. |

## Secuencia y condiciones de cierre

| Hito | Depende de | Entrega | Evidencia para cerrar |
|---|---|---|---|
| M0 · Viabilidad | Acceso a ambos SO, cámara, GPU y toolchain | Repo, builds, CI, inventario, ADRs y banco de prueba | G0/G1 en ambos SO. Medir la ruta GPU/HTML de G2 durante M0 y resolver su diseño antes de integrar M1 |
| M1 · Vivo básico | M0 y diseño G2 validado | Preview/program, cut/fade, cámara, clip, respaldo, audio, escena, HTML transparente, proyecto guardado, grabación y RTMP | AT-001/002 y 2 h del perfil Corte M1 por SO. Medir A/V e inyectar fallos de cámara y red durante grabación y stream |
| M2 · Composición y audio | M1 | Overlays, escenas anidadas, efectos, transiciones, buses, DSP y mix-minus | Perfil Base de 2 h, AT-003/004, audio sin duplicación y exclusión selectiva de señales en el retorno |
| M3 · Transporte y grabación | M2 y G3 | NDI/SRT/RTSP, múltiples destinos, salidas auxiliares, fullscreen, segundo grabador e ISO | AT-005/006/009, verificar aislamiento de cada rama y ensayar el perfil Producción |
| M4 · Invitados | M2, recepción NDI de M3 y G4 para Zoom | Entrada y retorno de invitados por las rutas previstas para Zoom, Teams y Meet | AT-007 con cuatro invitados reales, reconexión, permisos, mute, pantalla compartida y mix-minus |
| M5 · Canal y control | M1–M3. Puede avanzar mientras se valida M4 | Rundown, horarios, fallback, macros, datos, API, control remoto, MIDI, PTZ y tally | AT-013/014 y 72 h del perfil Canal, con reinicio, clips faltantes, llegada tardía y recuperación |
| M6 · Producto instalable | M1–M5 y resolución de dependencias de release | Funciones avanzadas, instaladores, documentación operativa y certificación | Auditoría de todos los AT y perfiles aplicables, instalación limpia AT-015, ensayo de producción y aprobación de producto |

G3 (transporte bajo fallos), G4 (Zoom), licencias y disponibilidad de hardware pueden investigarse desde M0. Las decisiones de backend se registran como ADR. Al cerrar M0, estimar M1 y los hitos restantes por bloques según resultados, capacidad y acceso a equipos. Revisar la estimación al cerrar cada hito.

## Cortes de desarrollo y próximos ensayos

**Corte 0.22.** El editor incorpora deshacer y rehacer por escena, Aux 1 acepta envíos de todas las fuentes de audio y se pueden operar varias ISO desde el mismo panel. Una prueba local grabó dos ISO de archivos con audio distinto mientras Program seguía grabando. Otra recibió RTMP y SRT a la vez y comprobó que Program finalizaba su archivo tras perder RTMP. Los ensayos de sincronía con pulsos sintéticos, el equipo físico y las pruebas por plataforma se registran en [validación](docs/validation.md).

**Corte 0.23.** La escucha previa PFL toma el audio antes del fader y del silencio, con volumen y dispositivo separados. Cada MKV pertenece a un grabador que registra un manifiesto de tiempo con el mismo reloj de motor para Program, respaldo e ISO.

**Corte 0.24.** Las escenas pueden incluir otras escenas como capas, con protección contra ciclos y un solo aporte de audio por fuente. El mezclador incorpora escucha AFL. El banco de medios incorpora recepción SRT caller y RTSP sobre TCP con reconexión. El ensayo de sincronía compara los mismos pulsos en Program e ISO usando sus manifiestos.

**Corte 0.25.** Los grabadores tienen perfiles independientes de 1080p30 y 720p30. El manifiesto y el ensayo combinado miden los cuadros de cada grabación. Aux 1 permite excluir una fuente y escuchar la mezcla en un dispositivo elegido. La playlist permite ensayar y editar los clips posteriores al actual.

**Corte 0.26.** Las salidas de Program del mismo perfil comparten codificación. El diagnóstico de instalación detecta dependencias multimedia obligatorias y opcionales. En Ubuntu se probó la actualización desde 0.25, el arranque y la desinstalación con un proyecto conservado.

**Corte 0.27.** La mesa permite operar cuatro retornos de audio con exclusiones independientes, adelantar el clip al aire desde la playlist y medir la diferencia entre el último cuadro y el pedido de detener la grabación. Los retornos requieren una salida de audio por destino.

**Corte 0.28.** La playlist conserva los recortes al recuperar una revisión y prepara el siguiente clip en una ruta de audio y video aparte. El ensayo verifica el corte directo en la grabación de Program y la regeneración de la precarga al editar el próximo recorte. [Prueba de playlist](tools/verify_playlist.py)

**Corte 0.29.** La lista calcula la duración de cada tramo y puede devolver Program a su fuente anterior al terminar. El rundown permite programar inicios por zona horaria, registrar su ejecución y reanudar desde el próximo clip de un proyecto armado. [Prueba de playlist](tools/verify_playlist.py) · [Prueba de programación y recuperación](tools/verify_rundown.py)

**Corte 0.30.** La mesa precarga el primer clip de un inicio próximo cuando la playlist está detenida. Un inicio duro puede tomar el siguiente clip ya preparado sin insertar negro entre las tomas. La prueba comprueba ambos casos con clips reales. [Prueba de programación y recuperación](tools/verify_rundown.py)

La lista admite una imagen de reemplazo cargada de antemano. Si se agota tras un fallo, la imagen pasa a Program y se conserva hasta la próxima toma. Quedan los respaldos de video y los reintentos del perfil Canal. [Prueba de programación y recuperación](tools/verify_rundown.py)

**Corte 0.31.** Los atajos de la mesa se pueden asignar y guardar desde **Tools**. La prueba local acciona Program desde el teclado, detecta conflictos, recupera las asignaciones y comprueba que abrir el editor suspenda las acciones al aire. Quedan los atajos globales, las asignaciones a fuentes y el ensayo con MIDI.

El editor de capas incorpora brillo, contraste, saturación y tono en Preview, con bypass y deshacer por capa. El ensayo comprueba la transparencia en Program y la recuperación de los ajustes al reabrir el proyecto. Quedan chroma/luma key, scopes y LUT. [Prueba de composición](tools/verify_scene.py)

**Corte 0.32.** El editor incorpora clave verde y azul para video con tolerancia y bloqueo al aire. El ensayo captura ambos modos y su desactivación en Program. Cuando una capa usa el clip con chroma, la recepción corrige marcas de tiempo atrasadas de esa ruta. Quedan luma key, ajuste de derrame y suavizado, scopes y LUT. [Prueba de composición](tools/verify_scene.py)

**Corte 0.33.** El editor de agenda puede cambiar un inicio pendiente conservando su ID, su zona horaria y la política de guardado. La prueba comprueba que se conserva el registro al ejecutar la regla y que un inicio registrado ya no se puede editar. [Prueba de programación y recuperación](tools/verify_rundown.py)

La salida SRT de Program puede esperar conexiones como listener. El ensayo mantiene Program grabando mientras dos receptores se conectan en secuencia y decodifica ambos archivos de H.264 y AAC desde su inicio. [Prueba de transporte](tools/verify_rtmp.py)

El banco de entradas tiene filtros por pestaña. Multiview guarda con el proyecto la fuente de cada cuadro y el editor guarda layouts reutilizables en el equipo. El histograma de luminancia toma Preview o Program. El mezclador permite calibrar el retardo de audio en las salidas de Program y los ISOs conservan el reloj de su fuente. [Guía de operación](docs/operacion.md)

En Omarchy, las seis salidas sintéticas coexistieron durante 60 segundos y los cuatro grabadores midieron 30,01 fps. Con 48 ms de retardo aplicado a Program, el ensayo sintético de 130 segundos emparejó los 13 pulsos y midió de +6,8 a +9,5 ms. La calibración con hardware y los perfiles prolongados siguen abiertos. [Validación](docs/validation.md)

**Ensayos pendientes.** Repetir el ensayo combinado bajo carga sostenida, medir sincronía y probar la ruta multicámara con pantalla en ambos escritorios. Verificar los dispositivos dedicados para los retornos y completar las rutas de transporte del perfil Producción.

La prueba sintética local de la 0.30 se interrumpió después de cerrar catorce segmentos de un minuto en Program y en ISO. Las 28 muestras de Program dieron de −85,7 a −18,3 ms entre audio y video. En el peor pulso, el audio y la imagen de ISO quedaron a 1,5 ms y la imagen de Program llegó 87 ms después de la de ISO. Sigue abierto el criterio de ±40 ms. [Ensayo de 30 minutos en GitHub Actions](https://github.com/diegodella1/LiveForge/actions/runs/47274326066)

La 0.31 completó el ensayo sintético de 30 minutos en un runner Ubuntu 24.04. Program e ISO cubrieron los 60 pulsos. El desfase de Program quedó entre −40 y −30 ms. Queda repetir la medición bajo carga de producción y con las fuentes físicas de referencia. [Informe y manifiestos](https://github.com/diegodella1/LiveForge/actions/runs/47274326066/artifacts/15813289607)

La 0.32 pasó el ensayo sintético de 30 minutos en el runner Ubuntu 24.04. El informe, el registro y los manifiestos están en el artefacto de CI. [Ensayo de la 0.32](https://github.com/diegodella1/LiveForge/actions/runs/47279132197) · [Evidencia](https://github.com/diegodella1/LiveForge/actions/runs/47279132197/artifacts/15816471118)

En Ubuntu 24.04 aislado, el candidato 0.33 abrió la mesa con los plugins esenciales ausentes y mostró cuáles faltaban. El binario anterior se caía al construir el pipeline con ese registro vacío. Con solo `alpha` ausente, la mesa abrió y el diagnóstico marcó el chroma como no disponible. El ensayo corto de sincronía midió −30,9 ms en los tres pulsos. El ensayo combinado confirmó que las cuatro grabaciones finalizaron al cortar RTMP y que dos receptores SRT sucesivos pudieron decodificar la salida. Con otras pruebas en paralelo, Program A y B quedaron por debajo de los 30 fps. Al repetir el ensayo por separado, los cuatro grabadores midieron entre 30,05 y 30,07 fps, sin huecos estimados entre cuadros. Queda abierto el ensayo sostenido del perfil Producción.

**Dependencias de validación.** Para certificar ambos sistemas hacen falta equipos o runners con GPU, cámara y acceso a una sesión de escritorio. Invitados, NDI y salidas especializadas requieren cuentas o dispositivos autorizados. Mientras tanto se pueden implementar y medir contratos de medios, automatización determinista, recuperación local y UI. Registrar evidencia por separado y estimar cada frente después de verificar sus dependencias.

### Integraciones que habilitan el recorrido de invitados

- **NDI y Teams.** La primera prueba conecta el receptor de GStreamer con un emisor NDI autorizado, interrumpe la fuente y verifica que recupera video y audio durante una grabación. Para distribuir un runtime hay que comprobar los términos de la versión del SDK elegida. En Teams, habilitar Production tools con un administrador y usar las entradas de usuario para video. Microsoft documenta que el audio de reunión se repite en las fuentes individuales, así que LiveForge debe asignar una sola entrada para esa mezcla. [Plugin NDI de GStreamer](https://gstreamer.freedesktop.org/documentation/ndi/) · [Distribución del SDK](https://docs.ndi.video/all/developing-with-ndi/sdk/software-distribution) · [NDI en Teams](https://support.microsoft.com/en-us/teams/calls-devices/broadcasting-audio-and-video-from-microsoft-teams-with-ndi-and-sdi-technology)
- **Zoom.** Hacer G4 por plataforma con una app del Meeting SDK y un anfitrión de prueba. Medir video, pantalla compartida y audio por participante con permiso y consentimiento activos. El SDK de Linux requiere PulseAudio para la ruta de audio crudo. Cuando la ruta use audio de toda la reunión, configurarla como una sola entrada. [Meeting SDK para Windows](https://developers.zoom.us/docs/meeting-sdk/windows/default-ui/advanced-features/raw-data/) · [Meeting SDK para Linux](https://developers.zoom.us/docs/meeting-sdk/linux/default-ui/advanced-features/raw-data/)
- **Meet.** Validar la ruta de captura prevista en el PRD desde un escritorio con audio de aplicación disponible. Repetir el ensayo con una ventana compartida, pérdida de captura y restauración mientras el retorno y Program siguen activos.

## Arranque de M0 en orden de dependencia

1. Inventariar repo, toolchains, máquinas y dispositivos disponibles. Documentar CPU, GPU, memoria, drivers, capturadoras, audio, almacenamiento y red. Registrar faltantes por plataforma.
2. Crear presets CMake y CI para ambos sistemas. Implementar patrón de video con contador y pulso sincronizado de audio. Guardar el artefacto reproducible y registrar versiones y comandos.
3. Ejecutar G0 y G1 con la misma metodología en ambos SO. Ingerir cámara y archivo, componer y grabar 30 minutos, y medir desfase A/V, deriva, cuadros tardíos y duplicados.
4. Probar G2 con una gráfica HTML representativa, transparencia y codificación hardware. Medir las copias CPU/GPU, los tiempos por frame y la estabilidad. Fijar backend por plataforma antes de ampliar el compositor y la UI.
5. En paralelo con las pruebas, revisar las capacidades comprometidas, asignar cada requisito a un hito y priorizar las compras, cuentas y sesiones de laboratorio según qué pruebas habilitan. Obtener del responsable de producto los proyectos y equipos representativos para la aceptación final.

## Diseño de interfaz durante la ejecución

- **M0.** Definir el lenguaje visual y prototipar tres recorridos: preparar un vivo, operar al aire y recuperar una salida. Revisar el prototipo con operadores mientras avanzan las pruebas del motor.
- **M1.** Aplicar los componentes QML al vivo básico conectado al motor real. Validar visibilidad de estados, teclado, escalado y comprensión de los fallos de cámara y red.
- **M2–M5.** Incorporar ruteo, invitados y rundown en sus hitos. Repetir los recorridos críticos al introducir controles o paneles nuevos.
- **M6.** Ensayar instalación, primera apertura y operación en ambos SO según §9.4 del PRD. Corregir y volver a probar los bloqueos antes de aprobar el instalador.

## Banco de inputs y composición por capas

1. **Banco de archivos reutilizables.** Darle a cada input una identidad persistente, nombre, estado, orden visual y una ruta portable. Agregar, duplicar, renombrar, reordenar, relocalizar, reproducir, pausar y quitar archivos. Comprobar en un MKV que dos archivos independientes siguen en las capas correctas después de reordenar y reabrir el proyecto.
2. **Dispositivos y ciclo de vida.** Extender el banco a cámara, audio, captura de pantalla y fuentes de red, con estados propios, reconexión y reemplazo de medios conservando las referencias. Separar el catálogo guardado de los decodificadores activos. Probar desconexión, cambio de dispositivo, pausa y reapertura mientras las ramas sanas siguen.
3. **Varias escenas y capas ordenables.** Migrar la escena PiP conservando los proyectos existentes. Separar identidad de escena, identidad de capa y referencia al input. Incorporar posición, tamaño, recorte, opacidad, visibilidad y orden. Los cambios se preparan en Preview y se aplican a Program en una toma explícita. Validar composición y audio de dos escenas que comparten una fuente.
4. **Edición visual y anidación.** Incorporar manipulación en el lienzo, teclado, alineación y guías de áreas seguras. Admitir escenas anidadas con detección de ciclos. Medir el uso de CPU/GPU, validar degradación con cargas grandes y repetir la prueba de usabilidad en Windows y Ubuntu.

La matriz de capacidades conserva las pruebas de COMP-001/002/004, PRJ-003 y de cada tipo de input. La prueba inicial del banco de archivos cubre referencias y grabación en Omarchy. El ciclo de vida de dispositivos y el editor general se cierran con sus propias pruebas.

## Seguimiento y cierre por requisito

Usar la matriz de capacidades del PRD y agregar campos de hito y escenario de producción. Vincular cada fila al requisito, prueba, versión, backend, estado y evidencia por SO. Los requisitos transversales se verifican en el primer hito que los habilita y se vuelven a verificar en el candidato final. Registrar en el progreso qué pruebas se ejecutaron, dónde, con qué versión y qué falta. Si una integración queda bloqueada, identificar el proveedor o hardware, el impacto en la operación y la decisión necesaria para cerrar la fila.

## Aprobación del producto instalable

Probar el mismo candidato que se va a distribuir, en máquinas limpias y con los dispositivos certificados. Cada escenario usa medios, gráficas, atajos y dispositivos representativos. Ejecutar la lista de acciones acordada para cada flujo y verificar sus resultados. Registrar y resolver los fallos que impidan el resultado esperado.

| Escenario | Resultado que debe demostrar LiveForge |
|---|---|
| Vivo multicámara | Preparar un proyecto, hacer cortes y fundidos, operar audio y gráficas, emitir y grabar. Ante pérdida de cámara o de un destino, se preservan las ramas sanas |
| Entrevista remota | Asignar fuentes, operar el retorno sin eco, mostrar pantalla compartida y recuperar un invitado que se reconecta mediante las rutas documentadas por plataforma |
| Evento con grabación ISO | Obtener program e ISO reproducibles y sincronizados, operar salidas requeridas y aislar un fallo de grabador o destino |
| Canal lineal | Completar el perfil de 72 h con programación, overlays, reemplazo de clips faltantes y reanudación sin ejecutar acciones confirmadas dos veces |

Para aprobar la versión general se requiere:

- Instaladores versionados por SO. Verificar instalación, primer arranque, actualización conservando proyectos y desinstalación. Documentar dispositivos, drivers y dependencias opcionales.
- Matriz auditada con evidencia de P0/P1/P2 por plataforma. Resolver toda brecha que afecte el alcance comprometido mediante validación técnica o decisión expresa de producto según el PRD. Ejecutar los ensayos aplicables de rendimiento y recuperación en los equipos de referencia.
- Guías de instalación, operación y diagnóstico, proyectos de ejemplo propios y notas de migración de los flujos validados. Entregar changelog, manifest, SBOM, licencias y límites por plataforma.
- Aprobación del responsable de producto tras operar los escenarios acordados. Un fallo que impida salir al aire, recuperar continuidad, mantener sincronía o reproducir una grabación comprometida requiere corrección y nuevo ensayo antes de distribuir.
