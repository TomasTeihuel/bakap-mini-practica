# Diagnóstico de velocidad BAKAP Mini con botón

Proyecto BAKAP · Informe técnico · 23 de octubre de 2026

## Procedimiento

Se utilizó un archivo de 23.228.863 bytes para medir el tiempo de recepción por red sin escribir en microSD, la escritura aislada a la tarjeta y el flujo completo. En la escritura aislada se compararon bloques de 16 y 64 KiB sobre SPI compartido y bloques de 64 KiB sobre SPI dedicado.

## Resultados

| Configuración | Tiempo | Tasa aproximada |
| --- | ---: | ---: |
| Red y SHA-256, sin escritura en microSD | 107,112 s | 212 KiB/s |
| Escritura SPI compartido, bloques de 16 KiB | 98,467 s | 230 KiB/s |
| Escritura SPI compartido, bloques de 64 KiB | 99,659 s | 228 KiB/s |
| Escritura SPI dedicado, bloques de 64 KiB | 59,540 s | 381 KiB/s |
| Transferencia completa hacia la microSD | 374,584 s | 60,6 KiB/s |

La tarjeta operó a 10 MHz en esta configuración. La escritura aislada con SPI dedicado tardó aproximadamente un 40 % menos que con SPI compartido para el mismo tamaño de bloque. La red por sí sola no explica el tiempo del flujo completo. Los resultados apuntan a la interacción entre la recepción y las escrituras en microSD. La prueba no aisló por separado el efecto de la tarjeta, el adaptador y el cableado.
