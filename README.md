# Lunaria NX2 0.22.0

**Apple Music aún no abre su ventana.** El APK original 7.0.3 llega a `AppleMusicApplication.onCreate()` en Linux x86-64. La prueba funciona sin instalar Android ni Ouncarium.

| Componente | Estado actual |
| --- | --- |
| Carga nativa | 18 solicitudes completadas, 17 bibliotecas directas y una dependencia indirecta |
| Inicialización | 112 constructores ELF y seis llamadas a `JNI_OnLoad` completadas |
| Archivos virtuales | Java y Bionic comparten archivos en memoria. Probados los directorios privados por aplicación y el reemplazo de archivos abiertos. Sin persistencia en la SD |
| Aplicación | Constructor completado. `onCreate()` se interrumpe antes de crear `MainActivity` |
| Switch 2 | NRO pendiente de compilación y prueba física |
| Cuenta y reproducción | Sin verificar |

**Bloqueo de arranque**

En las pruebas a [320 dpi](docs/launch-320.log) y [480 dpi](docs/launch-480.log), la ruta que recibe JNI corresponde a un directorio del sistema virtual. La llamada `ADISetProvisioningPath` devuelve `-45075` y la aplicación lanza `R8/b` en `H1/a.n(I)V`. La causa sigue sin confirmar.
