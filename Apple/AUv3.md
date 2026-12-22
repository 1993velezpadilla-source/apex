# Efectos AUv3 en APEX para iPad y iPhone

## Qué se descubrió

La IPA 19 de desarrollo se distribuyó sin firma y sin perfil. El ejecutable carecía de la solicitud `inter-app-audio` que JUCE genera para el host. Eso deja el acceso a los AUv3 en manos de la firma local. Una captura con cero FX, instrumentos y MIDI no permite saber qué permisos quedaron después de instalar. Tampoco identifica un fallo de un fabricante.

[n-Track](https://ntrack.com/ios-multitrack-studio.php/support) documenta el control de Audio Units dentro del DAW. [Audio Evolution Mobile](https://apps.apple.com/us/app/audio-evolution-mobile-studio/id1094758623) admite efectos, instrumentos y AU MIDI. [Cubasis](https://download.steinberg.net/downloads_software/Cubasis/Cubasis_3_Web_Help/ACCESSORIES.html) separa esos destinos. Estas fuentes describen el comportamiento público. Los detalles de implementación de APEX siguen las interfaces documentadas por Apple.

## Firma para un dispositivo real

1. Habilitar [Inter-App Audio](https://developer.apple.com/documentation/bundleresources/entitlements/inter-app-audio) en el identificador de APEX y en el destino APEX de Xcode. Al usar firma manual, regenerar el perfil de desarrollo con esta capacidad. El permiso del micrófono es independiente.
2. Compilar con firma de desarrollo o firmar la IPA con una identidad y un perfil que autoricen `inter-app-audio` como valor booleano verdadero. El archivo de permisos que acompaña la IPA refleja la solicitud de JUCE. La firma ad hoc de CI permite comprobar el paquete antes de la firma de instalación. Por sí sola carece de autorización para el dispositivo.
3. Si se vuelve a firmar, comprobar el resultado final. [Apple TN3125](https://developer.apple.com/documentation/technotes/tn3125-inside-code-signing-provisioning-profiles) explica la diferencia entre la solicitud en la firma y la autorización del perfil. [Sideloadly](https://sideloadly.io/changelog.html) documenta condiciones específicas para su opción de permisos personalizados. La conservación automática depende del firmador. No enviar claves, contraseñas ni perfiles a terceros.
4. En macOS, desde la raíz del repositorio y con la IPA de desarrollo ya firmada y descomprimida, ejecutar `python3 Apple/sign_auv3_host.py verify Payload/APEX.app`. Verifica la firma, el permiso en ambas capas y que el identificador concuerde. La instalación en el dispositivo sigue dependiendo de iOS.

## Cómo funciona

- `Apple/CMakeLists.txt` toma el permiso de JUCE para `PLUGINHOST_AU`. `Apple/sign_auv3_host.py`, funciones `prepare` y `verify_provisioned`, distingue el paquete de CI del instalado. `Apple/check_device_ipa.py` comprueba también el ejecutable dentro de la IPA.
- `Apple/AudioUnitEditor.mm`, funciones `installedHostSigning` y `registeredAudioUnits`, consulta la firma propia para orientar al usuario y [enumera los componentes registrados](https://developer.apple.com/documentation/audiotoolbox/incorporating-audio-effects-and-instruments) sin especificar fabricante, subtipo ni tipo. Una firma ilegible se informa como desconocida. El resultado de ese diagnóstico jamás bloquea una unidad.
- `My DAW/DAW_Core/Source/PluginScanCore/IOSAudioUnitCatalog.h`, método `refresh`, combina el registro de AVFAudio con Core Audio en el hilo de interfaz. Elimina duplicados por tipo, subtipo y fabricante. FX acepta efectos, efectos musicales y panoramizadores. Los contadores de instrumentos, generadores y MIDI se mantienen separados. APEX no carga ejecutables de otras aplicaciones desde el sistema de archivos.
- `Apple/juce-ios-au-host.patch` conserva los tres códigos de cuatro caracteres e inicia la [instanciación asíncrona](https://developer.apple.com/documentation/audiotoolbox/hosting-audio-unit-extensions-using-the-auv2-api) cuando la versión o las banderas lo requieren. `PluginChainCore::loadAudioUnitAsync` instala el efecto en el destino seleccionado. `AudioUnitEditor::requestView` solicita la interfaz al proveedor. Si tarda, se ofrecen controles genéricos disponibles y se recibe la vista tardía sin interrumpir un arrastre.

## Pruebas antes de distribuir

Los casos de simulador usan extensiones independientes de prueba. La prueba de iPad exige selección en Master FX, procesamiento, bypass, apertura y cierre de la vista nativa y recuperación de la sesión. La de iPhone instala un efecto musical de otro fabricante mientras hay una búsqueda activa en Track FX. Los nombres de las pruebas viven exclusivamente en el código de prueba.

En hardware, comparar en el mismo dispositivo dos o más efectos de fabricantes distintos que ya funcionen en otro host. Verificar el selector sin texto de búsqueda, insertar en una pista y en Master, abrir la interfaz, mover un parámetro durante la reproducción, comprobar bypass y restaurar el proyecto. Repetir tras instalar otro AUv3 y volver a APEX. Anotar por separado cualquier fallo de registro, carga, vista o audio. El simulador no valida los permisos del perfil instalado ni la compatibilidad de esos productos.

En automatización, [Logic Pro para iPad](https://support.apple.com/guide/logicpro-ipad/lpipccc7e9ff/ipados) usa un toque en modo Pencil y arrastre en modo Brush. En APEX, comprobar en la pista seleccionada que Draw añade un punto, Brush permite un trazo y el control se puede desactivar. Al mantener el Pencil 500 ms sobre un punto existente con Brush desactivado, el menú debe abrirse al soltar y el valor debe conservarse. Repetir con el dedo y comprobar que un arrastre deliberado sigue moviendo el punto.
