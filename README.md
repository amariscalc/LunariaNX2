# Lunaria NX2 0.23.0

**Apple Music 7.1.0 (1635) llega a `AppleMusicApplication.onCreate()` en Linux x86-64. La ventana aún no se abre.** La prueba usa los APK originales sin instalar Android ni Ouncarium.

| Componente | Estado actual |
| --- | --- |
| Paquete | APK base con cinco DEX, módulo ARM64 y una densidad. También se admite el XAPK 7.0.3 |
| Carga nativa | 18 solicitudes completadas, 17 bibliotecas directas y una dependencia indirecta |
| Inicialización | 113 constructores ELF y seis llamadas a `JNI_OnLoad` completadas en 7.1.0 |
| Aplicación | Constructor completado. `onCreate()` se interrumpe antes de crear `MainActivity` |
| Interfaz | Falta la presentación de vistas Android |
| Switch 2 | NRO pendiente de compilación y prueba física |
| Cuenta y reproducción | Sin verificar |

En las pruebas a [320 dpi](docs/launch-320.log) y [480 dpi](docs/launch-480.log), `ADISetProvisioningPath` devuelve `-45075` y la aplicación lanza `qe8` en `vk1.e(I)V`. La ruta corresponde a un directorio virtual. La causa del error sigue sin confirmar.

[Pruebas reproducibles y límites de la implementación](docs/uso.md)
