# Lunaria NX2 0.25.0

**Apple Music se detiene en `Application.onCreate()` antes de abrir la ventana.** En Linux x86-64, el APK original ejecuta 16 llamadas JNI. La última, `FairPlayInitContext`, devuelve `-42032`. La causa del código sigue sin confirmar. No se ha probado en una Switch 2.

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
- **Switch 2.** Compilación del NRO y prueba física pendientes. Inicio de sesión y reproducción sin verificar.

## Reproducir la prueba en Linux o WSL

Usa una copia local del APKM. El repositorio no incluye Apple Music.

```bash
bash tests/check-launch.sh /ruta/AppleMusic.apkm 320
```

El comando devuelve **3** cuando la ventana no llega a presentarse. Las pruebas de regresión comprueban por separado que el intérprete alcanza el punto de parada observado.

[Preparación, controles y límites](docs/uso.md) · [Pruebas en Linux](docs/host-validation.log) · [ASan y UBSan](docs/host-sanitizers.log)
