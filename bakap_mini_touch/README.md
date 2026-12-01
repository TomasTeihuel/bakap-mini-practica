# BAKAP Mini Touch

Variante independiente del firmware BAKAP Mini para el módulo táctil
**ESP32-2432S028 de dos USB / TPM408-2.8** con pantalla ST7789 de 2,8 pulgadas,
resolución **240x320** y controlador táctil resistivo XPT2046. La interfaz se
presenta en orientación vertical.

La variante conserva el flujo del Mini original:

- configuración de WiFi y API por USB, almacenada en NVS;
- emparejamiento físico con código temporal;
- consulta de hasta cuatro servidores;
- descarga autenticada y secuencial de respaldos;
- carpetas independientes por servidor en microSD;
- detección de duplicados y verificación SHA-256;
- envío de archivos para restauración;
- visualización del progreso y cancelación desde la pantalla.

## Interfaz táctil

La interfaz usa LVGL 8 y tiene cinco vistas: conexión, servidor, respaldos,
progreso y dashboard. Los botones inferiores permiten avanzar y retroceder.
Un toque corto en el botón central inicia el emparejamiento. Durante una
descarga, solo en Progreso aparece `Cancelar 5 s`: hay que mantenerlo pulsado
cinco segundos continuos; soltar antes o salir del botón reinicia la cuenta.

## Hardware integrado

Esta placa ya incorpora pantalla, táctil y lector microSD. No necesita un
esquema de conexiones ni cableado externo para esos componentes. La asignación
interna de GPIO está definida en `firmware/include/config.h`.

El TFT usa HSPI, la microSD usa el bus SPI principal y el táctil se lee por
software SPI. Así, tocar la pantalla no cambia el bus de la tarjeta durante
una descarga.

La interfaz usa la orientación vertical nativa 240x320 del TPM408-2.8. Esta
variante ESP32-2432S028 de dos USB usa el controlador ST7789; LVGL escribe
directamente en el panel, cubriendo la pantalla completa sin franjas,
reflejos ni contenido residual.

## Compilar y cargar

Desde la raíz del repositorio:

```bash
pio run -d bakap_mini_touch/firmware
pio run -d bakap_mini_touch/firmware -t upload --upload-port /dev/ttyUSB0
```

La configuración privada no se incorpora al firmware. Un dispositivo nuevo
se muestra como `CONFIGURAR USB` hasta recibir red/API y luego puede parearse
desde la web.

## Calibración táctil

Los límites iniciales están en `firmware/include/config.h`:

```cpp
BAKAP_TOUCH_X_MIN / BAKAP_TOUCH_X_MAX
BAKAP_TOUCH_Y_MIN / BAKAP_TOUCH_Y_MAX
BAKAP_TOUCH_SWAP_XY
BAKAP_TOUCH_INVERT_X / BAKAP_TOUCH_INVERT_Y
```

Si un toque aparece desplazado o invertido, se ajustan únicamente esos valores
y se vuelve a cargar el firmware. No es necesario modificar la lógica LVGL.

## Diagnóstico táctil independiente

Compilar con `pio run -d bakap_mini_touch/firmware -e touch_diagnostic`.
Este entorno sustituye temporalmente la aplicación por una prueba sin WiFi,
emparejamiento ni escrituras en microSD. Antes de cargarlo, guardar una copia
de la flash actual. No borra NVS; para recuperar la aplicación hay que volver
a cargar su firmware.

La pantalla muestra señal física IRQ, muestras aceptadas/rechazadas por el
filtro existente y coordenadas crudas y transformadas. Verde significa muestra
aceptada; naranja significa contacto detectado pero muestra inestable. Los
contadores de muestras no son contadores de clics. `Pulsaciones` cuenta flancos
IRQ observados por sondeo: ruido puede sumar varios y toques muy breves pueden
no registrarse. La consola a 115200 emite líneas `[TOUCH]` cada 100 ms.
Si IRQ responde pero predominan rechazos, investigar estabilidad/lectura; si
hay muestras aceptadas pero la posición es incorrecta, revisar calibración.
El diagnóstico ayuda a separar esas causas, pero no demuestra por sí solo
un fallo físico del panel.


## Rendimiento de microSD

La SD usa SPI dedicado (VSPI) a 20 MHz, separado del TFT (HSPI). PlatformIO
activa `USE_SPI_ARRAY_TRANSFER=1` para transferir bloques completos y
`MAINTAIN_FREE_CLUSTER_COUNT=1` para conservar el contador FAT actualizado en
vez de recorrer la tabla en cada consulta. No quitar estos flags sin repetir
las mediciones de rendimiento e integridad.

Las pruebas USB `benchmark` están limitadas a 32 MiB y usan un archivo
exclusivo `/touch-bench-*.tmp`, con lectura SHA-256 posterior y limpieza del
archivo creado. Cerrar el monitor/puente USB antes de usar
`scripts/benchmark-mini-touch.py`; no ejecutar durante una descarga o pareo.
Las pruebas se hacen sin modificar los respaldos existentes.


## Descarga con recepción y escritura solapadas

El descargador reparte su asignación de hasta 64 KiB entre dos bloques. Una
tarea dedicada escribe un bloque en microSD mientras la tarea principal recibe
el siguiente por WiFi. Las colas transfieren la propiedad de cada bloque: no
se reutiliza hasta terminar su escritura. Solo la tarea de escritura accede al
archivo mientras está activa; el cierre, renombrado y verificación ocurren
después de esperar su finalización. Si no se puede crear la tarea o sus colas,
se usa la escritura secuencial. La pila de la tarea añade 4 KiB.

La descarga normal conserva el control de cancelación desde la pantalla de Progreso.
