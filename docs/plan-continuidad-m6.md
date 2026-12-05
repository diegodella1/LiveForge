# Plan de continuidad de Live Forge hasta M6

Punto de partida verificado: `main` local y GitHub quedaron en `f74b71b`. Antes de retomar, comprobar la rama, el último commit y los cambios locales. Los equipos físicos y las cuentas para pruebas con invitados no están disponibles por ahora. El objetivo es completar el desarrollo y la validación reproducible hasta un candidato instalable de M6, dejando registradas las pruebas de aceptación que requieran acceso externo.

## Punto de reanudación

En la base `f74b71b`, la prueba aislada de escenas anidadas dio resultados intermitentes en Omarchy. Aparecieron ambos recuadros tras reabrir el proyecto, pero algunas tomas perdieron varios segundos de video al cierre y el audio entró tarde. El chequeo ahora mide el tono en el mismo instante de la grabación que los píxeles. El comando sigue siendo `python tools/verify_scene.py <binario> <directorio-nuevo> --nested-only`.

GitHub Actions compiló `f74b71b` en Ubuntu y Windows. Ubuntu falló al mostrar la miniatura compartida de Multiview, con un error de negociación de video. Windows pasó los chequeos de DSP, LUT y overlays, y falló al comparar el pico de una muestra AAC del stinger. La prueba de stinger ahora mide la amplitud de la señal sostenida y conserva la comprobación de silencio antes y después. [Ejecución de CI de la revisión base](https://github.com/diegodella1/LiveForge/actions/runs/47572094168)

Los chequeos de instalación ahora usan la versión publicada `v0.34.0` como origen de la actualización. En Omarchy se abrió un proyecto generado por el binario extraído de su `.deb` en la compilación actual y se verificó su SHA-256. El flujo con un proyecto inexistente devolvió un error. La apertura verifica aceptación del archivo y render del escritorio. [Versión de referencia](https://github.com/diegodella1/LiveForge/releases/tag/v0.34.0)

El `.deb` generado con `624d544` pasó instalación, arranque, grabación y desinstalación en un contenedor Ubuntu 24.04. También pasó la actualización real desde 0.34.0 con apertura y conservación del proyecto. Ese entorno pasó escritorio, Multiview y controles del switcher. La escena anidada siguió fallando en Preview y la prueba de stinger agotó su tiempo durante la salida del proceso. Los logs y el inventario SPDX están en `build/ubuntu-24.04/`. [CI de la rama de validación](https://github.com/diegodella1/LiveForge/actions/runs/47575245351)

El `.deb` de `9f408b0` con el cierre del motor corregido pasó instalación, grabación corta, actualización y desinstalación en la repetición en serie. Está en `build/ubuntu-24.04/revision-9f408b0/` con su inventario SPDX y checksums. [CI de `9f408b0`](https://github.com/diegodella1/LiveForge/actions/runs/47575706020)

El siguiente paso técnico es comparar los PTS del mixer de escena y del `program_audio_tap` al reabrir el proyecto y hacer Take. En el banco sintético de 70 segundos se observaron pérdidas bajo carga concurrente, y la repetición en serie midió de −1,5 a −1,1 ms de desfase en los nueve pulsos. RTSP pasó la recuperación de audio y video en la repetición en serie. El banco sintético Program/ISO de dos horas usa el binario fijo de `9f408b0` y deja sus resultados en `build/ubuntu-24.04/revision-9f408b0/sustained/`.

El rundown corto pasó agenda, fallback y reinicio sin duplicar tomas. El instalador Windows de `624d544` pasó el ensayo de instalación, grabación, actualización y desinstalación en CI. Todavía se requieren los perfiles largos de producción y Canal, la validación en Windows 11 y las pruebas con equipos e invitados del plan. [Verificación del instalador Windows](https://github.com/diegodella1/LiveForge/actions/runs/47575245351/job/145848875157)

## Secuencia de trabajo

| Hito | Trabajo sin equipos | Aceptación pendiente de acceso |
| --- | --- | --- |
| M0–M1 | Compilar en CI para Windows 11 y Ubuntu 24.04. Automatizar dos horas de operación con clips, fuentes sintéticas y gráficos. Medir sincronía A/V, grabación y emisión durante pérdida simulada de fuente y red. Verificar restauración y relink de proyectos. | Cámara, captura nativa, GPU, audio físico y fallos de dispositivos en ambos sistemas. |
| M2 | Completar keying, color, scopes y ruteo por canal y bus. Probar capas, transiciones, audio compartido sin duplicación y exclusiones mix-minus con patrones y tonos. Correr el perfil Base de 2 horas. | Ruteo y sincronía con dispositivos físicos y fuentes reales. |
| M3 | Completar NDI, destinos independientes, salidas auxiliares, ISO y multipista. Reutilizar las pruebas de buses RTMP/SRT y agregar fallos de red y almacenamiento. Medir pérdida de cuadros, sincronía y recuperación durante las 8 horas del perfil Production. Probar NDI en software donde esté disponible su runtime. | Interoperabilidad NDI entre equipos y rendimiento con la carga real. |
| M4 | Completar las integraciones y guías según SDK y permisos disponibles. Simular cuatro participantes con identidades, video y tonos distintos. Probar mute, pantalla compartida, reconexión y mix-minus individual. | Sesión con cuatro invitados reales y cuentas autorizadas de Zoom, Teams y Meet. |
| M5 | Completar rundown, horarios, fallback, macros, API, MIDI, PTZ y tally. Usar simuladores y reloj acelerado para casos de agenda. Correr también el perfil Channel de 72 horas reales con reinicios, medios faltantes y comprobación de que no se repitan eventos confirmados. Puede avanzar mientras se valida M4, una vez cerradas las dependencias de M1–M3. | Superficies MIDI, cámaras PTZ y tally físicos. |
| M6 | Completar el alcance restante del PRD. Generar instaladores versionados en CI y verificar instalación, actualización, migración y desinstalación en sistemas limpios. Preparar manuales, licencias, inventario de dependencias y evidencia por plataforma. | Completar las pruebas físicas y con invitados, y obtener la aprobación final de la versión. |

Registrar por requisito el commit, plataforma, comando, resultado, artefactos y validación externa pendiente. Al cerrar cada bloque, actualizar el punto de reanudación con el siguiente paso concreto. Usar el [plan de ejecución](../EXECUTION_PLAN.md), la [matriz de requisitos](requirements.csv) y el [registro de validación](validation.md) para los criterios de aceptación.
