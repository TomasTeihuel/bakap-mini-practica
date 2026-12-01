# BAKAP Mini · Práctica intermedia

Tomás Felipe Teihuel Arriagada · Ingeniería Civil en Informática · Universidad de Los Lagos · 2026

BAKAP Mini es un prototipo con ESP32 que guarda copias cifradas de respaldos MySQL y MariaDB en una microSD. El trabajo de práctica consistió en integrar el dispositivo con una plataforma de respaldos preexistente y validar el proceso en un entorno de pruebas.

El agente prepara el respaldo y la API coordina su disponibilidad. El Mini descarga la copia a un archivo temporal y conserva el avance ante una interrupción. Antes de marcar el archivo como completo, comprueba su tamaño y la suma SHA-256. También se preparó un procedimiento para recuperar el respaldo desde la tarjeta.

## Código del prototipo

- [Mini OLED con botón](bakap-mini/README.md). Firmware C++ para ESP32 con lector microSD externo y esquema de conexiones.
- [Mini Touch](bakap_mini_touch/README.md). Firmware C++ y LVGL para la placa ESP32-2432S028 de dos USB. Incluye diagnóstico táctil y una prueba de la pulsación mantenida.
- [Herramientas Python](scripts/README.md). Configuración por USB, diagnóstico de rendimiento y recuperación de una copia autorizada.

Desde la raíz, con PlatformIO disponible:

```bash
pio run -d bakap-mini/firmware
pio run -d bakap_mini_touch/firmware
```

El firmware es el cliente embebido. Para probar emparejamiento, descarga o restauración se necesita acceso a una API BAKAP compatible y a su agente. Las bibliotecas externas se instalan como dependencias de PlatformIO.

## Evidencia citada en el informe

| Referencia | Registro | Resultado |
| --- | --- | --- |
| [8] | [Prueba con cuatro servidores](docs/prueba-cuatro-servidores.md) | Los cuatro respaldos se almacenaron por separado y coincidieron con los originales cifrados. |
| [9] | [Diagnóstico de velocidad](docs/diagnostico-velocidad.md) | Las mediciones separadas de red y escritura ayudaron a acotar el cuello de botella. |
| [10] | [Prueba de respaldo de 1 GB](docs/prueba-respaldo-1gb.md) | Se registraron el tamaño del volcado, el tamaño transferido y el tiempo total de descarga. |

Estos registros describen pruebas del prototipo en un entorno controlado. Los resultados de velocidad corresponden a la configuración medida.
