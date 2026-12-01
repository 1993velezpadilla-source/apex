# Verificación de playlists de APEX — 1 de diciembre de 2026

**Resultado: las regresiones automatizadas están aprobadas; la función todavía tiene inconsistencias de UX y no alcanza paridad completa con Pro Tools.** Esta es una auditoría, sin modificaciones al código de producción.

## Versión y evidencia

- Repositorio: `1993velezpadilla-source/apex`.
- Rama revisada: `feature/mobile-portrait-premium-gui-20261130`.
- Commit: `22321f714e96d1bd210efe8c41f31ebe3de14bf9`, Radiant Wheel V4.35.
- `main` sigue en `1667dac2`; no representa estos cambios recientes.
- [Windows Release y suite completa](https://github.com/1993velezpadilla-source/apex/actions/runs/46582006534): **2,581,696 assertions aprobadas; 0 fallidas**, 1,969 grupos.
- Dentro de esa ejecución, los nueve grupos cuyo nombre empieza por `playlist.` registran **4,121 assertions aprobadas; 0 fallidas**. Incluyen selección por lotes, historial de gestión, compuertas táctiles y persistencia de sesión.
- Se descargó el artefacto `15456768778`; tamaños y SHA-256 de `results.json`, `stdout.txt`, `stderr.txt` y `run-status.json` coinciden con su manifest.
- CI compiló el merge de PR `89f0b9e5d29a19c7f19f8b0b191a3b86abdac4c5`. Su árbol Git y el del commit revisado son idénticos: `e111de0c3bc8f73457a113dbef99346d9645c9e3`. El manifest marca `evidenceGrade: diagnostic` y `outerDirty/applicationDirty: true`; el resultado acredita esa ejecución, no una certificación independiente de un árbol de trabajo limpio.
- [Android ARM64 Release](https://github.com/1993velezpadilla-source/apex/actions/runs/46582006372) y [compilación del shell completo](https://github.com/1993velezpadilla-source/apex/actions/runs/46581999853): success. No son pruebas físicas de playlists.
- [PDC JUCE](https://github.com/1993velezpadilla-source/apex/actions/runs/46582006487), [VST3 externos](https://github.com/1993velezpadilla-source/apex/actions/runs/46582006326) y [EQ](https://github.com/1993velezpadilla-source/apex/actions/runs/46582006271): success.

Se ejecutaron nuevamente en Linux los tests portables existentes de TouchNavigationMath, ArrangementZoom y ApexRadialGeometry. Todos terminaron con código 0. ApexRadialGeometry también pasó con UBSan y recuperación desactivada: 1,709 assertions por ejecución. Estos tests verifican geometría y políticas de entrada; no automatizan el widget completo de playlists.

## Propiedad y flujo comprobados en código

Las rutas siguientes son relativas a `My DAW/DAW_Core/`.

- `Source/TrackCore/Track.h`: cada track posee IDs de playlists, Main y Comp Target; Audition decide temporalmente qué playlist se escucha. No se crean tracks o cadenas de inserts independientes por toma.
- `Source/TrackCore/TrackPlaylistCompCore.h:17`, `publishPlaybackVisibility`: el hilo de mensajes publica la visibilidad por clip; el callback de audio consulta el indicador atómico. Las listas y diálogos no se ejecutan en el callback.
- `Source/UICore/TrackPlaylistPanel.h:924`, `promote`: delega en `onPromoteChecked`; `Source/MainComponent.cpp:2251` lo conecta con `ArrangementViewCore::promotePlaylistRangeChecked`. La clase histórica `PromotePlaylistSelectionCommand` no es la ruta activa del panel.
- `Builds/VisualStudio2026/ArrangementEditor/ArrangementViewCore.cpp:7835`: captura fuentes y destino, calcula fragmentos y conserva adjuntos mediante comandos comprobados antes de publicar la edición y su historial.
- `Source/RecordingCore/RecordingEngine.h:559`: `isRecording()` incluye grabación, detención y finalización. Los permisos de playlists en MainComponent bloquean esas fases y la exportación activa.
- `Source/UICore/ArrangementView.h:367`: monta un panel de tomas bajo un track físico y conserva la proyección del arranger. Solo existe un panel expandido a la vez.

## Hallazgos pendientes

### P1 — El cambio de nombre desde WAV omite el historial

**Confirmado por inspección de la ruta activa.** `Source/UICore/TrackList.h:1513`, `TrackRow::promptRenamePlaylist`, ejecuta `track_.renamePlaylist(id,next)` directamente en las líneas 1534–1536. No crea un comando en CommandManager.

En cambio, `TrackPlaylistPanel::commitRename` (`TrackPlaylistPanel.h:795`) usa `onEditChecked`, y `ArrangementViewCore::editPlaylistChecked` crea `ClipCheckedRenamePlaylist`. Este comando comprueba el nombre previo y rechaza nombres duplicados sin distinguir mayúsculas (`ClipCheckedCopyCore.h:294`). `Track::renamePlaylist` solo rechaza nombres vacíos.

Consecuencias: la misma acción tiene Undo/Redo y validación diferentes según el acceso. Un nombre cambiado fuera del historial también puede invalidar la comparación de manifest que protege el Undo de una creación previa. El test `playlist.management.history.v1` prueba el comando; no prueba el callback del menú WAV.

Cierre: dirigir ambos accesos al mismo comando comprobado, vincular el diálogo a la identidad y nombre originales, y probar el flujo WAV → renombrar → Undo/Redo y rechazo de nombres repetidos.

### P1 — La promoción parcial tiene límites habituales de audio procesado

**Restricciones explícitas, no fallos ocultos de las pruebas.** `ArrangementViewCore.cpp:7835` rechaza clips involucrados con longitud procesada distinta y rangos de crossfade automático. `ClipCheckedCopyCore.h:428`, `planPlaylistReplacementTails`, rechaza fragmentación parcial con FX activos; también restringe stretch, pitch, normalización, fades retenidos y relaciones de tasas no integrales.

Ejemplo: una selección parcial de una fuente de 48 kHz en un proyecto de 44.1 kHz no cumple la relación integral exigida. Copiar un clip completo y promover una frase parcial no tienen las mismas posibilidades. Los rechazos conservan el material original, pero impiden declarar comping universal o paridad 1:1.

Cierre: contratos de render/slicing que conserven fase, estado de FX, automatización y audio; comparación en muestras y Undo/Redo antes de ampliar los casos admitidos. No retirar las protecciones para hacer que el botón aparente funcionar.

### P2 — Acciones disponibles durante playback pueden no hacer nada

**Confirmado por condiciones de código; falta reproducción GUI.** Los permisos del panel (`MainComponent.cpp:2237`) y del selector WAV (`MainComponent.cpp:1560`, `onCanModifyPlaylistsRequested`) bloquean REC/export, pero permiten playback. Los comandos de crear/duplicar y renombrar/eliminar exigen `glueTransportStopped` (`ArrangementViewCore.cpp:7660`, `:7742`; definición en `MainComponent.cpp:2595`).

`TrackPlaylistPanel::createNew` retorna sin mensaje cuando falla el callback. Esto puede presentar New/Duplicate como disponibles y cerrar el menú sin crear la toma mientras se escucha audio. El rechazo de promoción sí tiene un mensaje.

Cierre: permisos y feedback por acción coherentes con el backend; mantener Audition disponible para escuchar tomas durante playback. No aplicar indiscriminadamente el bloqueo de playback a todos los controles.

### P2 — Navegar entre tomas borra el rango de frase

**Confirmado por código.** `TrackPlaylistPanel.h:719`, `navigateTake`, llama a `selectFromTrackHeader`; al cambiar de ID, las líneas 159–163 ponen `selectionStart_` y `selectionEnd_` en -1. No se puede mantener esa selección al pasar con las flechas a otra toma. El ajuste de scroll para revelar la siguiente toma solo existe en el modo no inline (línea 730).

Cierre: definir y probar navegación de la misma frase entre tomas y revelado de la selección en el viewport inline, sin convertirla en selección por lotes ni modificar Main/Target.

### P2 — La waveform de una toma no representa todos sus procesamientos

**Discrepancia de código que requiere reproducción visual/audio.** `TrackPlaylistPanel.h:300` pinta el ancho con `getEndPosition()` y dibuja un AudioThumbnail del WAV original, con tiempo de fuente creciente. Esa ruta no aplica reverse ni usa `getProcessedTimelineLength()` para el ancho.

Un clip invertido o estirado puede escucharse de una forma y presentarse con otra orientación/duración en la lane. Las pruebas de conservar audio invertido al fragmentar no verifican esta presentación.

Cierre: comparar visualmente Main y alternate con impulsos conocidos, reverse y stretch; hacer que la selección corresponda al mismo tiempo de proyecto que se escucha.

### P2 — Alcance de lanes y paridad aún incompletos

- La vista inline limita el dibujo, hit testing y navegación a 128 alternates (`TrackPlaylistPanel.h:253`, `:451`, `:695`; `TrackPlaylistInlineLayoutCore.h:14`). Grabación por loop puede producir más; el selector WAV conserva acceso a los IDs, pero el panel no pagina todas las lanes. No confundir ese límite visual con pérdida de WAV.
- Solo puede expandirse un track a la vez (`ArrangementView.h:367`).
- El panel pinta audio y permite seleccionar/promover; no ofrece en las lanes alternas todos los gestos normales de trim, edición y movimiento entre lanes, reordenación, filtrado/rating ni comandos equivalentes de Move Selection/Copy Selection a nuevo destino en un solo paso.
- La referencia oficial de Avid describe edición de alternate lanes, Copy/Move de selecciones, reordenación, tamaños y filtros. La paridad completa excede la implementación actual.

## Cobertura aprobada y límites de la conclusión

La evidencia automatizada cubre separación de Main/Target/Audition, duplicación reversible, gestión por lotes, identidad de clips, PCM retenido, XML, recuperación de lanes ausentes y protección de exportación. Los tests relacionados también cubren Copy/Move y sustitución parcial en casos admitidos.

No se ejecutó en esta auditoría un DAW gráfico en Windows ni un APK en el Pixel Fold/Lenovo. No se certificaron ergonomía, legibilidad, latencia de apertura de menús, gestos físicos, grabación de micrófono ni ausencia de clicks/pops. La prueba táctil dedicada usa `TrackPlaylistTouchTap`; no recorre toda la cadena panel → callback → comando → audio.

Antes de cerrar la función: corregir P1 de renombrado, resolver los límites P1 de comping o hacer explícito el alcance admitido, cerrar los P2 de UX y ejecutar un flujo completo en Windows y Android: crear → grabar tres tomas → escuchar la misma frase → promover a Target distinto de Main → Undo/Redo → guardar/reabrir → exportar Main. Repetir con ratón, teclado y touch, y con fuentes mixtas 44.1/48 kHz, reverse, stretch, fades y FX.

## Referencias

- [Avid — Playlists View](https://apps.avid.com/ProToolsHelp/versioncurrent/enu/Content/Pro%20Tools%20Reference%20Guide/Part5_Editing/Playlists_View.htm).
- Auditoría previa: `docs/APEX_RADIANT_WHEEL_UX_AUDIT.md`. Sus notas sobre la ruta antigua de promoción y algunos límites deben contrastarse con V4.35; esta revisión sigue el cableado real actual.

No se modificaron Tools, gestos de edición, DSP ni sesiones del usuario durante esta auditoría.
