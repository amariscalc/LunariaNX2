# Lunaria NX2 0.28.0

**Apple Music todavía no abre la ventana.** El modo habitual registra los proveedores del manifiesto sin ejecutarlos. Se detiene en `Application.onCreate()` tras el retorno `-42032` de `FairPlayInitContext`. La causa sigue sin confirmar. El modo experimental ejecuta los proveedores antes de esa fase y se detiene en Firebase.

Lunaria ejecuta el código Dalvik y ARM64 del paquete en un entorno mínimo. No requiere instalar Android ni Ouncarium.

## Proveedores de contenido en Linux

Pruebas con Apple Music 7.1.0 (1635), 320 dpi. Cada prueba aislada arranca una VM nueva y termina antes de llamar a `Application.onCreate()`.

| Proveedor | Resultado aislado |
| --- | --- |
| FirebaseInitProvider | Bloqueado al inicializar componentes de Firebase |
| FileProvider | Retorna y completa la instalación local |
| ArtworkContentProvider | Retorna y completa la instalación local |
| WidgetImageProvider | Retorna y completa la instalación local |
| InitializationProvider | Excepción `idk` en la inicialización de AndroidX |
| AMSStableIdentifier | Retorna y completa la instalación local |

Con los seis habilitados, Firebase se ejecuta primero por su prioridad 100. La primera llamada sin resolver es `Collections.synchronizedMap()` durante la inicialización de Crashlytics. Después falla `Class.forName()`. Los otros cinco proveedores no llegan a ejecutarse en esta prueba conjunta. Los cuatro retornos aislados no verifican consultas, persistencia ni servicios remotos.

## Arranque habitual

| Paquete probado | Densidad | Último resultado JNI | MainActivity |
| --- | --- | --- | --- |
| [7.1.0 · 1635](docs/launch-320.log) | 320 dpi | `-42032` | Sin crear |
| [7.1.0 · 1635](docs/launch-480.log) | 480 dpi | `-42032` | Sin crear |
| [7.0.3 · 1626](docs/host-legacy.log) | 320 dpi | `-42032` | Sin crear |

## Estado del modo habitual

- **Carga nativa.** Las 18 solicitudes de carga se completan. La 7.1.0 ejecuta 113 constructores ELF y seis llamadas a `JNI_OnLoad`. El cargador dinámico resuelve nueve símbolos en tres aperturas de bibliotecas del invitado.
- **Aplicación.** El constructor de `AppleMusicApplication` retorna. Durante `onCreate()`, diez llamadas JNI devuelven cero, cinco completan sin código entero y la última devuelve el error. La aplicación lanza una excepción. El registro no muestra métodos externos pendientes.
- **Pantalla.** Una actividad DEX de prueba genera un fotograma de 1280 × 720 en memoria. Apple Music no llega a crear vistas.
- **Switch 2.** La prueba física con Lunaria 0.27.1 y Apple Music 7.1.0 (1635) coincide con los 69 hitos comparados en Linux. El hilo terminó sin cancelación. Los tres contadores finales del registro coinciden con el recuento de eventos. Inicio de sesión y reproducción sin verificar.

## Última prueba física con 0.27.1

La ejecución registrada en Switch 2 completó 18 cargas y 75.776.030 pasos ARM64 en 16 llamadas JNI. Después de que `FairPlayInitContext` devolviera `-42032`, la aplicación lanzó `qe8` en `vk1.e(I)V`. El registro confirma que el hilo terminó sin que se creara MainActivity. El número de pasos ARM64 puede variar entre ejecuciones.

## Probar el diagnóstico en Switch 2

La 0.28.0 está pendiente de prueba física. Descarga el ZIP de la compilación correspondiente en [GitHub Actions](https://github.com/amariscalc/LunariaNX2/actions/workflows/switch2.yml). Si ya tienes la 0.27.1 en la SD, guarda el registro anterior y sustituye solo `switch/lunaria-probe/lunaria-probe.nro`. Para probar los proveedores crea un archivo vacío `switch/lunaria-probe/providers.flag`. Elimínalo para recuperar el modo habitual.

Para una instalación nueva, desde la raíz del repositorio ejecuta con Python 3.10 o posterior el siguiente comando. Usa una carpeta de destino nueva.

```bash
python3 preparar_sd.py LunariaNX2-diagnostic.zip AppleMusic.apkm stage --dpi 320
```

Copia la carpeta `stage/switch` a la raíz de la SD. Abre **Lunaria NX2 Probe** en hbmenu. El registro queda en `/switch/lunaria-probe/probe.log`. Puedes analizarlo en el PC con `python3 diagnose.py probe.log`. El paquete generado localmente contiene tu copia de la aplicación y es para uso privado.

Durante la ejecución de la aplicación, la pantalla muestra las bibliotecas cargadas, las llamadas JNI completadas y el avance del intérprete ARM64. Pulsa **+** para solicitar la salida. El hilo de la aplicación tiene una pila propia de 8 MiB. El hilo principal gestiona la pantalla y el mando. El traspaso de fotogramas y la cancelación se han probado en PC con datos sintéticos.

## Reproducir la prueba en Linux o WSL

Usa una copia local del APKM. El repositorio no incluye Apple Music.

```bash
bash tests/check-launch.sh /ruta/AppleMusic.apkm 320
LUNARIA_PROVIDERS=all bash tests/check-launch.sh /ruta/AppleMusic.apkm 320
LUNARIA_PROVIDERS=androidx/core/content/FileProvider bash tests/check-launch.sh /ruta/AppleMusic.apkm 320
```

El comando devuelve **3** cuando la ventana no llega a presentarse. Las pruebas de regresión comprueban por separado que el intérprete alcanza el punto de parada observado.

[Preparación, controles y límites](docs/uso.md)
