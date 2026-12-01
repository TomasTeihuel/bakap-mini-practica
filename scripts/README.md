# Herramientas del BAKAP Mini

| Herramienta | Uso | Dependencia |
| --- | --- | --- |
| [Configurar por USB](configure-mini-usb.py) | Guardar la red WiFi y la URL de la API en el dispositivo. La contraseña de WiFi se solicita de forma oculta. | PySerial |
| [Medir rendimiento](benchmark-mini-touch.py) | Ejecutar las mediciones de escritura y lectura expuestas por el firmware Touch. | PySerial |
| [Recuperar un respaldo](decrypt-mini-backup.py) | Descifrar una copia de la microSD con una clave autorizada. | cryptography |

Ejecuta cada script con la opción --help para ver sus parámetros.
