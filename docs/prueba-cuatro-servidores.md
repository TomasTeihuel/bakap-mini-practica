# Prueba del Mini con cuatro servidores

Proyecto BAKAP · Registro de pruebas · 9 de octubre de 2026

## Procedimiento

Cuatro agentes locales generaron respaldos de bases MySQL de prueba independientes en el mismo ciclo. El Mini descargó los archivos uno por uno y los guardó en carpetas separadas por servidor. Para cada archivo se compararon el tamaño y el SHA-256 de la copia leída directamente desde la microSD con el archivo cifrado de origen.

## Resultado

| Servidor de prueba | Tamaño en microSD (bytes) | Tamaño y SHA-256 |
| --- | ---: | --- |
| 1 | 3.854.700 | Coincidieron |
| 2 | 3.842.943 | Coincidieron |
| 3 | 3.827.511 | Coincidieron |
| 4 | 3.835.071 | Coincidieron |

Los cuatro archivos quedaron en sus carpetas correspondientes. En el primer intento del servidor 1, dos instancias del agente con la misma identidad recibieron la tarea. Se detuvo la instancia duplicada y se repitió ese respaldo. La tabla recoge el resultado final.
