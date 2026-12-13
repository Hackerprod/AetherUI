# Imágenes de referencia del render propio

Tarea T0.9 del roadmap (`docs/render-nativo-roadmap.md`).

- `own-renderer.hashes`: una línea por escena y escala de pantalla (1, 1,25, 1,5 y 2) con el hash de la imagen o, si el modo estricto rechaza la escena, su estado y su motivo.
- `<escena>.bmp`: la imagen a escala 1, BMP de 32 bits sin comprimir con los bytes BGRA premultiplicados tal como los entrega `aether_surface_copy_frame`. Un visor corriente la muestra sin tener en cuenta el alfa.

La prueba `aether.native-surface-golden` (`native/tests/test_native_surface_golden.c`) pinta las escenas por la ABI pública y exige igualdad byte a byte. Si algo difiere, escribe la imagen obtenida en la carpeta `native-surface-golden` del directorio de compilación e imprime cuántos píxeles cambian, la diferencia máxima por canal y el primer píxel distinto.

Para comparar dos imágenes a mano:

```
build/aether_golden_diff referencia.bmp obtenida.bmp
build/aether_golden_diff referencia.bmp obtenida.bmp --max-canal 2 --max-porcentaje 0.5
```

La primera forma aplica la política exacta, que es la del backend de CPU. La segunda aplica la tolerante, pensada para backends de GPU.

Para regenerar las referencias después de revisar a ojo que el cambio es el esperado:

```
build/aether_native_surface_golden_test native/tests/fixtures/fonts/DejaVuSans.ttf \
    native/tests/fixtures/fonts/DejaVuSans-Bold.ttf native/tests/golden build/native-surface-golden --update
```

Las escenas pasan por el estilo y el layout reales del motor. Un cambio legítimo del motor, por ejemplo en la medida del texto, mueve píxeles sin que el render haya cambiado.

Límites actuales: las referencias se generaron en Linux con GCC 13.3 y no se han comprobado con MSVC; la política tolerante todavía no mide el error de cobertura en bordes; las escenas cubren lo que el render propio pinta hoy en modo estricto, no la matriz de compatibilidad completa.
