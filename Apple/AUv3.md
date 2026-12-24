# Efectos AUv3 en APEX para iPad y iPhone

## Qué se descubrió

La captura de la pestaña AUv3 del iPad muestra cero efectos, instrumentos y procesadores MIDI. APEX leyó la firma del ejecutable instalado y el perfil incorporado, y en ambos faltaba `inter-app-audio`. Es una pista concreta sobre esa instalación. Apple [documenta este permiso](https://developer.apple.com/documentation/bundleresources/entitlements/inter-app-audio) para el acceso del host a las extensiones Audio Unit. El permiso conserva el nombre histórico de Inter-App Audio aunque el formato usado sea AUv3.

La IPA 32 verificada antes de instalar ya contenía la solicitud en el ejecutable. El paquete de CI carece de perfil personal. Una firma posterior puede cambiar tanto el identificador de la app como sus permisos. No se conoce qué versión concreta se instaló para tomar la captura. Para aislar la causa se debe verificar el paquete después de su última firma y comparar el catálogo de APEX con otro host en el mismo dispositivo.

## Cómo hacen la selección otros DAWs móviles

| Host | Comportamiento documentado | Qué comparar en APEX |
| --- | --- | --- |
| [Logic Pro para iPad](https://support.apple.com/es-es/guide/logicpro-ipad/lpipa3df90db/ipados) | La app de iPadOS instala una extensión que aparece en la categoría Audio Units de efectos o instrumentos. | Comprobar que el efecto esté disponible en ese iPad. Una licencia de Mac por sí sola no lo instala. |
| [GarageBand para iPhone](https://support.apple.com/es-co/guide/garageband-iphone/chse67d3af5f/ios) | Permite usar extensiones en un instrumento o en la cadena de efectos. | Comparar un efecto de audio en Plug-ins y EQ con Track FX y Master FX. |
| [Cubasis](https://download.steinberg.net/downloads_software/Cubasis/Cubasis_3_Web_Help/ACCESSORIES.html) | Clasifica Audio Units por destino y ofrece efectos en las inserciones y los envíos. | Verificar por separado audio, instrumentos y MIDI, incluso si las listas de las otras clases están vacías. |

[FabFilter](https://www.fabfilter.com/news/1561543200/fabfilter-pro-plug-ins-now-available-in-auv3-format-on-ios) distingue las antiguas compras internas de Auria de las extensiones AUv3 para otros hosts. Para comparar, elegir la edición móvil que aparece en más de un DAW.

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

## Registro, selección y fallos independientes

1. `AudioUnitRegistrationWatch` escucha cambios de AVFAudio y AudioToolbox, además de la vuelta a primer plano. Agrupa avisos en el hilo de interfaz. [Apple describe los cambios de registro](https://developer.apple.com/documentation/AVFAudio/AVAudioUnitComponentManager/registrationsChangedNotification). Si una extensión aún no aparece cuando llega el aviso, `PluginPickerSheet::trackReload` mantiene la consulta periódica con límite de frecuencia.
2. `IOSAudioUnitCatalog::refresh` combina el inventario general con consultas de Core Audio para `aufx`, `aumf` y `aupn`. Recupera el nombre si falta y rechaza identificadores incompletos. La lista de efectos no ofrece instrumentos ni procesadores MIDI como inserciones de audio.
3. Si la lista contiene el efecto, registrar por separado la selección, la instancia, el procesamiento, la vista del proveedor y la reapertura del proyecto. Un fallo de interfaz o de carga puede ocurrir con un catálogo correcto.
4. En el simulador de iPhone de [la ejecución 32](https://github.com/1993velezpadilla-source/apex/actions/runs/51450192492), PlugInKit observó la extensión de prueba instalada durante la búsqueda mientras APEX seguía mostrando cero efectos. El caso del iPad sí cargó el efecto preinstalado. Esta diferencia entre pruebas también incluye el momento de instalación, el tipo de efecto y la interfaz del proveedor. No permite atribuir el fallo al tamaño de pantalla.

## Pruebas antes de distribuir

Los casos de simulador usan extensiones independientes de prueba. La prueba de iPad exige selección en Master FX, procesamiento, bypass, apertura y cierre de la vista nativa y recuperación de la sesión. La de iPhone instala un efecto musical de otro fabricante mientras hay una búsqueda activa en Track FX. Los nombres de las pruebas viven exclusivamente en el código de prueba.

En hardware, comparar en el mismo dispositivo dos o más efectos de fabricantes distintos que ya funcionen en otro host. Verificar el selector sin texto de búsqueda, insertar en una pista y en Master, abrir la interfaz, mover un parámetro durante la reproducción, comprobar bypass y restaurar el proyecto. Repetir tras instalar otro AUv3 y volver a APEX. Anotar por separado cualquier fallo de registro, carga, vista o audio. El simulador no valida los permisos del perfil instalado ni la compatibilidad de esos productos.

En automatización, [Logic Pro para iPad](https://support.apple.com/guide/logicpro-ipad/lpipccc7e9ff/ipados) usa un toque en modo Pencil y arrastre en modo Brush. En APEX, comprobar en la pista seleccionada que Draw añade un punto, Brush permite un trazo y el control se puede desactivar. Al mantener el Pencil 500 ms sobre un punto existente con Brush desactivado, el menú debe abrirse al soltar y el valor debe conservarse. Repetir con el dedo y comprobar que un arrastre deliberado sigue moviendo el punto.

## Generar una IPA de desarrollo con autorización real

Desde la raíz del repositorio en una Mac con Xcode, CMake, Python 3.11 o posterior con pip y el equipo de desarrollo ya configurado, usa el identificador explícito de la instalación que deseas actualizar. Para conservar proyectos, mantén la misma identidad de aplicación y guarda una copia de los proyectos antes de cambiar de método de instalación.

```sh
python3 Apple/build_provisioned.py --team "$APPLE_TEAM_ID" --bundle "$APEX_BUNDLE_ID" --juce "$JUCE_ROOT" --output APEX-Development.ipa
```

El destino APEX usa firma automática de Apple y JUCE 8.0.12. Xcode puede actualizar los recursos de firma del equipo. Para comprobar un dispositivo concreto añade `--device` con su identificador local. La inscripción de un dispositivo nuevo requiere además `--register-device`. La herramienta verifica la firma, los permisos, el identificador y el perfil del paquete antes de guardar la IPA. Guarda esa IPA en privado. Instálala directamente con Xcode o Apple Configurator. En Windows, si ya está firmada para el iPad, usa Normal Install de Sideloadly o `ideviceinstaller install APEX-Development.ipa` sin firmarla de nuevo.

En Windows se puede comprobar una IPA ya firmada con `py -3 Apple/check_signed_ipa.py APEX-Development.ipa`. El verificador solo lee metadatos, sin enviarlos a la red. No certifica la validez criptográfica ni la autorización del dispositivo. Se espera que rechace la IPA genérica preparada por CI, que aún necesita la firma de instalación.

Al abrir AUv3, si falta el permiso, APEX intenta distinguir si el perfil incorporado lo menciona. Esta lectura del plist es orientativa. El permiso efectivo lo decide iOS. Ni el aviso ni la ausencia de un perfil bloquean la consulta del catálogo. Apple lo documenta en [WWDC 2017, diapositiva 103](https://devstreaming-cdn.apple.com/videos/wwdc/2017/501fo36iwi2moz2l222/501/501_whats_new_in_audio.pdf#page=103). [JUCE documentó la detección en iOS 16](https://forum.juce.com/t/issues-finding-installed-auv3-plugins-with-audiopluginhost-example-on-ios16/54901).

## Ventana flotante

La prueba del editor AUv3 en iPad exige que la ventana comparta la superficie del DAW. Un control exterior recibe el foco y cambia de estado mientras la vista nativa sigue montada. La X debe cerrar el editor sin eliminar el efecto. En un dispositivo real, repetir con transporte, selección de pistas, mixer, teclado y menús modales. Comprobar el retorno del editor tras cerrar el menú y que se pueda traer al frente desde la misma ranura.
