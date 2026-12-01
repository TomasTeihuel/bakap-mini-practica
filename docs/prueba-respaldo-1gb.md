# Prueba local de respaldo de 1 GB

Proyecto BAKAP · Registro de pruebas · 15 de octubre de 2026

## Procedimiento

Se generó un volcado SQL de una base sintética. El agente lo comprimió y cifró para que BAKAP Mini descargara la copia hacia la microSD. Se registró el tiempo de la descarga y se comprobó el tamaño final informado.

| Magnitud | Resultado |
| --- | ---: |
| Volcado SQL original | 1.112.337.453 bytes |
| Archivo comprimido y cifrado en microSD | 547.437.286 bytes |
| Tiempo de descarga observado | 1 h 57 min |
| Tasa media aproximada, calculada a partir de los bytes transferidos y el tiempo | 76 KiB/s |

La transferencia terminó y la API verificó el tamaño. El tiempo corresponde a la descarga del archivo comprimido y cifrado. La recuperación de un archivo SQL se evaluó en una prueba aparte.
