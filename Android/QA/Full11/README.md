# Full11 · prueba de reproducción en Android

Esta rama conserva el proyecto completo cifrado en 25 partes para comparar versiones de APEX. El contenido del proyecto y la clave quedan fuera de los registros de pruebas. La clave se entrega al propietario por separado. No se debe incluir en Git.

## Recuperar una copia con autorización

Usa Python 3 con el paquete `cryptography`. Desde la raíz de esta rama, indica la ubicación privada del archivo de clave y una ruta nueva fuera del repositorio.

```sh
python3 Android/QA/Full11/restore.py ../APEX-Full11-clave-privada.json ../Solozipfull11.apexzip
```

La herramienta comprueba la integridad de las partes y del proyecto original. Se detiene si ya existe el archivo de destino. No utiliza la red.

## Repetir la prueba

Abre una copia en APEX, ajusta 48 kHz y 2048 muestras en Auto y comprueba el valor real de CB y Q. Desde 1:12.110, mide 14 segundos de reproducción sin tocar la pantalla y 14 segundos con desplazamientos verticales. Anota los incrementos de XRuns de salida y Late por separado. También puedes comparar el mismo tramo con y sin gestos volviendo al punto inicial antes de la segunda pasada.

- [Comparación de versiones](https://github.com/1993velezpadilla-source/apex/actions/runs/52072654310)
- [Prueba de efectos](https://github.com/1993velezpadilla-source/apex/actions/runs/52073058196)

Usa solo los contadores agregados al publicar resultados. Mantén las pruebas de sesión en una rama independiente de la distribución de la aplicación.
