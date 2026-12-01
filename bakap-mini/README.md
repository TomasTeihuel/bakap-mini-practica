# BAKAP Mini con OLED y botón

Firmware estable para ESP32-WROOM-32, pantalla OLED I2C 128x64, módulo microSD SPI y botón físico.

## Esquema de conexiones

```text
ESP32                 OLED 128x64
3V3  ---------------- VCC
GND  ---------------- GND
GPIO21 -------------- SDA
GPIO22 -------------- SCL

ESP32                 módulo microSD
VIN/5V -------------- VCC (*)
GND  ---------------- GND
GPIO5  -------------- CS
GPIO23 -------------- MOSI
GPIO19 -------------- MISO
GPIO18 -------------- SCK

ESP32                 botón momentáneo
GPIO4 --------------- pata A
GND ----------------- pata B
```

(*) Use 5 V solo si el adaptador microSD incluye regulador y adaptación de nivel, como el módulo del prototipo. Una microSD desnuda trabaja a 3,3 V.

| Componente | Señal | GPIO |
|---|---|---:|
| OLED | SDA | 21 |
| OLED | SCL | 22 |
| microSD | CS | 5 |
| microSD | MOSI | 23 |
| microSD | MISO | 19 |
| microSD | SCK | 18 |
| Botón | `INPUT_PULLUP` | 4 |

El botón se conecta con **dos contactos**, GPIO 4 y GND. En un pulsador de cuatro patas, use una pata de cada lado.

## Controles

- Pulsación corta: cambia de pantalla.
- Mantener 3 segundos en reposo: abre o cierra el código de emparejamiento.
- Mantener 10 segundos en Progreso: cancela la descarga.
- La cancelación solo se acepta desde la pantalla Progreso.

El botón se atiende en una tarea FreeRTOS para que las escrituras en microSD no pierdan pulsaciones.

## Compilar y cargar

```bash
pio run -d bakap-mini/firmware
pio run -d bakap-mini/firmware -t upload --upload-port /dev/ttyUSB0
pio device monitor --port /dev/ttyUSB0 --baud 115200
```

La configuración privada no se compila en el repositorio. `scripts/configure-mini-usb.py` permite configurar la red WiFi y la URL de la API por USB. El Mini la guarda en NVS y puede funcionar después conectado a una power bank.

## Almacenamiento

Los respaldos se guardan en `/servers/<id>/v2-<8 caracteres>.enc`. Durante la transferencia se usa `.part`; tras perder WiFi o energía, el siguiente intento pide el rango restante y continúa. `checksums.idx` evita repetir una copia verificada.

La tarjeta debe estar insertada al encender. Si no se detecta, el Mini informa el error y no descarga. La capacidad mostrada es la capacidad real del sistema de archivos.

Consulta el [resumen del prototipo y las pruebas](../README.md).
