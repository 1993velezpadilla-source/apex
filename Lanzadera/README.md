# Lanzadera celular · experimento 0.2

Adaptación independiente de SideStore para iPhone y iPad. AGPL-3.0, ver LICENSE. Cambios del 26 de diciembre de 2026 en changes.diff. Fuente base fijada en https://github.com/SideStore/SideStore/tree/0a83c781678775e7fb3732d9ce47ee7621890b2a

## Alcance

La primera pestaña es Mis apps. Install IPA permite activar el modo celular experimental antes de abrir Archivos. En usos siguientes, mientras siga activado, abre directamente el selector de archivos. Comprueba extensión y tamaño, conserva el diálogo de SideStore y llama a AppManager para la firma e instalación. No hay catálogo HTTPS de APEX. El modo celular afecta también a las renovaciones del instalador. No se implementó una VPN propia.

## Compilación

Con macOS, Xcode compatible con la revisión (la CI original selecciona 27.2), git, Python 3 y ldid instalado, ejecutar bash Lanzadera/build.sh desde la raíz. También se incluye .github/workflows/lanzadera.yml para una rama lanzadera-ios en un repositorio de pruebas. El runner necesita un Xcode compatible. El script descarga la revisión exacta con sus submódulos, aplica la adaptación y ejecuta las tareas originales de empaquetado. verify.py comprueba la estructura resultante, nombre y familias 1 y 2. No prueba la firma en iOS. No subir credenciales ni archivos de emparejamiento al repositorio.

## Validación pendiente en hardware

1. Respaldar los proyectos de APEX. Usar primero un dispositivo de prueba, con datos celulares propios. Se conserva el identificador de SideStore por compatibilidad con su renovación. Puede reemplazar una instalación previa. No usar sobre una instalación importante.
2. Probar la firma inicial de Lanzadera.ipa con Sideloadly y la cuenta personal del dueño de cada equipo. Sideloadly por sí solo no genera todo el emparejamiento de SideStore. Crear e importar el archivo específico de cada equipo con iloader. Mantenerlo privado. Ver https://docs.sidestore.io/docs/advanced/pairing-file y https://docs.sidestore.io/docs/installation/install
3. Configurar LocalDevVPN y los atajos indicados en pantalla. TurnOffData debe desactivar los datos celulares y volver a Lanzadera. TurnOnData debe activarlos y volver a Lanzadera. Probar ambos con el equipo desbloqueado. Si los datos no regresan, reactivarlos manualmente. No realizar la prueba durante llamadas o trabajo que requiera conexión.
4. Con Wi-Fi apagado, LocalDevVPN activo y el IPA descargado localmente, abrir Install IPA, aceptar el modo experimental y seleccionar una app de prueba propia. Cancelar primero y verificar que nada cambió. Repetir, confirmar y verificar apertura. Probar luego una segunda versión con el mismo identificador y equipo de firma. Verificar datos conservados, conectividad restaurada y renovación antes del séptimo día.
5. Repetir en el otro dispositivo. Detenerse ante errores de perfil, conexión o renovación. No se ha validado la instalación de un IPA nuevo por celular ni el funcionamiento con Sideloadly. Un iPad sin módem no tiene datos propios.

## Comprobaciones efectuadas

Se aplicó adapt.py a los tres archivos de la revisión indicada. Se revisó el enlace del selector con AppManager y se verificó la sintaxis del script de shell y del YAML. Falta compilar con Xcode y probar en equipos reales.
