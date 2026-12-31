# Lunaria NX2 0.27.1

**Apple Music se detiene en `Application.onCreate()` antes de abrir la ventana.** En Switch 2 y Linux x86-64, Apple Music 7.1.0 completa 16 llamadas JNI. La última, `FairPlayInitContext`, devuelve `-42032`. La causa del código sigue sin confirmar.

Lunaria ejecuta el código Dalvik y ARM64 del paquete en un entorno mínimo. No requiere instalar Android ni Ouncarium.

| Paquete probado | Densidad | Último resultado JNI | MainActivity |
| --- | --- | --- | --- |
| [7.1.0 · 1635](docs/launch-320.log) | 320 dpi | `-42032` | Sin crear |
| [7.1.0 · 1635](docs/launch-480.log) | 480 dpi | `-42032` | Sin crear |
| [7.0.3 · 1626](docs/host-legacy.log) | 320 dpi | `-42032` | Sin crear |

## Estado de la ejecución

- **Carga nativa.** Las 18 solicitudes de carga se completan. La 7.1.0 ejecuta 113 constructores ELF y seis llamadas a `JNI_OnLoad`. El cargador dinámico resuelve nueve símbolos en tres aperturas de bibliotecas del invitado.
- **Aplicación.** El constructor de `AppleMusicApplication` retorna. Durante `onCreate()`, diez llamadas JNI devuelven cero, cinco completan sin código entero y la última devuelve el error. La aplicación lanza una excepción. El registro no muestra métodos externos pendientes.
- **Pantalla.** Una actividad DEX de prueba genera un fotograma de 1280 × 720 en memoria. Apple Music no llega a crear vistas.
- **Switch 2.** La prueba física con Lunaria 0.27.0 y Apple Music 7.1.0 (1635) coincide con los 69 hitos comparados en Linux. El hilo terminó sin cancelación. La 0.27.1 está pendiente de prueba física. Inicio de sesión y reproducción sin verificar.

## Resultado en consola

La ejecución registrada en Switch 2 completó 18 cargas y 75.827.116 pasos ARM64 en las llamadas JNI. Después de que `FairPlayInitContext` devolviera `-42032`, la aplicación lanzó `qe8` en `vk1.e(I)V`. El contador de pantalla de la 0.27.0 podía conservar una lectura intermedia. La 0.27.1 actualiza los totales al terminar el hilo y muestra el método asociado al último resultado entero.

## Probar el diagnóstico en Switch 2

Descarga el [artefacto de GitHub Actions](https://github.com/amariscalc/LunariaNX2/actions/runs/52932815562/artifacts/18315833304) y conserva el ZIP exterior sin extraer. Si ya tienes la 0.27.0 en la SD, guarda el registro anterior y sustituye solo `switch/lunaria-probe/lunaria-probe.nro` por el NRO del ZIP. Para una instalación nueva, desde la raíz del repositorio ejecuta con Python 3.10 o posterior el siguiente comando. Usa una carpeta de destino nueva.

```bash
python3 preparar_sd.py LunariaNX2-diagnostic.zip AppleMusic.apkm stage --dpi 320
```

Copia la carpeta `stage/switch` a la raíz de la SD. Abre **Lunaria NX2 Probe** en hbmenu. El registro queda en `/switch/lunaria-probe/probe.log`. Puedes analizarlo en el PC con `python3 diagnose.py probe.log`. El paquete generado localmente contiene tu copia de la aplicación y es para uso privado.

Durante la ejecución de la aplicación, la pantalla muestra las bibliotecas cargadas, las llamadas JNI completadas y el avance del intérprete ARM64. Pulsa **+** para solicitar la salida. El hilo de la aplicación tiene una pila propia de 8 MiB. El hilo principal gestiona la pantalla y el mando. El traspaso de fotogramas y la cancelación se han probado en PC con datos sintéticos.

El artefacto caduca a los siete días. [El flujo de compilación](https://github.com/amariscalc/LunariaNX2/actions/workflows/switch2.yml) permite regenerarlo. La [compilación verificada](https://github.com/amariscalc/LunariaNX2/actions/runs/52932815562) produjo un NRO de 2.842.680 bytes con SHA-256 `e4e3594fcd3d8cafe1742d87e1dd86be7eada5931073dab381cf01453c57c692`.

## Reproducir la prueba en Linux o WSL

Usa una copia local del APKM. El repositorio no incluye Apple Music.

```bash
bash tests/check-launch.sh /ruta/AppleMusic.apkm 320
```

El comando devuelve **3** cuando la ventana no llega a presentarse. Las pruebas de regresión comprueban por separado que el intérprete alcanza el punto de parada observado.

[Preparación, controles y límites](docs/uso.md) · [Pruebas en Linux](docs/host-validation.log) · [ASan y UBSan](docs/host-sanitizers.log)
