# Uso y límites de Lunaria NX2

## Prueba de proveedores en 0.28.0

En Linux, usa `LUNARIA_PROVIDERS=all` delante del comando de arranque para instalar en orden los proveedores habilitados del proceso principal. Para probar uno por separado usa su nombre de clase con barras, tal como aparece en `provider_decl`. En Switch 2, el archivo vacío `/switch/lunaria-probe/providers.flag` activa la prueba conjunta. Sin ese archivo se mantiene el recorrido habitual.

El registro distingue `provider_start`, `provider_oncreate` y `provider_installed`. Un fallo de la clase, el constructor, la conexión al contexto o el método de inicio detiene la prueba. El estado `isolated_provider_returned` indica que la prueba individual terminó. El código de salida 3 sigue indicando que no hay ventana.

El lector de recursos admite cadenas directas de la configuración predeterminada del APK base. El puente admite metadatos de proveedores y servicios, registro de patrones URI, registro de callbacks y una parte de las colecciones y la reflexión de Java. No cubre todas las configuraciones de recursos, consultas de contenido, entrega de eventos ni ejecución de servicios Android.

## Comprobar el arranque en Linux o WSL

Se necesitan Bash, Python 3.10 o posterior, GCC con pthreads, zlib de desarrollo y las herramientas de binutils. Desde la raíz del código usa tu copia local del APKM 7.1.0 (1635) o del XAPK 7.0.3 (1626).

```bash
bash tests/check-launch.sh /ruta/AppleMusic.apkm 320
bash tests/check-launch.sh /ruta/AppleMusic.apkm 480
```

El script crea un directorio temporal, prepara los APK originales, compila el intérprete para el PC y ejecuta el arranque. Devuelve **3** cuando falta alguno de los tres hitos de aplicación, actividad o ventana. La versión actual devuelve 3 en las dos densidades. El programa de PC dibuja en memoria. Solo la ruta de consola puede registrar un envío al búfer de pantalla. Un fallo de compilación o de entrada se comunica por separado.

La línea `dex_jni_path=directory` indica que el resultado de convertir una cadena de ruta a bytes corresponde a un directorio del sistema de archivos virtual. Se comprueba sin crear el directorio ni escribir su nombre en el registro. Esta comprobación por sí sola no certifica que un servicio de Android esté disponible ni que la aplicación pueda completar sus operaciones allí.

Para revisar un registro de la SD ejecuta `python3 diagnose.py /ruta/probe.log`. El resumen indica la primera fase pendiente y el número de llamadas JNI completadas y el resultado de la última. Si la última queda bloqueada, el resumen evita atribuirle el código de la anterior. Devuelve 0 si se registró el envío de la ventana, 3 si no se alcanzó y 2 si el registro es incompleto o contradictorio.

### Comparar la consola con la prueba de PC

Para la versión 7.1.0 a 320 dpi, usa el registro que se genera en la SD y la referencia de esta versión del repositorio.

```bash
python3 diagnose.py probe.log --compare docs/launch-320.log
```

Para 480 dpi usa `docs/launch-480.log`. La comparación sigue el orden de las cargas, las llamadas JNI y los hitos de la aplicación y la pantalla. Ignora los pasos de CPU, que pueden variar. El código de salida refleja el resultado del arranque incluso cuando ambos registros coinciden.

El bucle principal comprueba el mando mientras el hilo de la aplicación ejecuta Dalvik. Con **+** se solicita la cancelación. Hay puntos de comprobación entre ficheros DEX y cada 65.536 pasos de CPU tras la inicialización de la biblioteca C++. La carga de archivos y las llamadas de plataforma pueden retrasar la salida. El registro incluye `boot_worker=joined` al terminar el hilo y `boot_cancelled=yes` si se solicitó la salida durante esa fase.

### Comprobar los contadores

Desde 0.27.1, `boot_final_loads`, `boot_final_jni` y `boot_jni_steps` se escriben después de esperar al hilo. El analizador compara estos valores con las cargas registradas, los retornos JNI y la suma de `dex_jni_steps`. La cifra de pasos de la pantalla final solo incluye las llamadas JNI desde Java. El contador de progreso durante el arranque también incluye la inicialización de bibliotecas. El valor exacto puede variar entre ejecuciones.

### Interpretar el primer fotograma

| Registro | Significado |
| --- | --- |
| `app_directories=ready` | El sistema de archivos virtual tiene los directorios privados de la aplicación |
| `window_views` | Número de vistas que construyó la actividad |
| `window_content=yes` | La actividad asignó una vista raíz mediante `setContentView(View)` |
| `window_rendered=yes` | El motor produjo un fotograma RGBA en memoria |
| `window_presented=yes` | El programa envió el fotograma al búfer de la consola. La visibilidad física requiere comprobación en el dispositivo |

El recorrido gráfico admite vistas creadas por código, hasta 128 nodos y un primer fotograma de 1280 × 720. Incluye fondos, transparencia, recorte, márgenes internos, visibilidad, `FrameLayout`, `LinearLayout` y texto básico con un alfabeto latino reducido en mayúsculas. No interpreta todavía diseños XML, Jetpack Compose, animaciones ni eventos táctiles.

### Pruebas de regresión

```bash
bash tests/check-unicode.sh
bash tests/run-host-tests.sh
bash tests/run-host-tests.sh /ruta/AppleMusic.apkm
ASAN_OPTIONS=detect_leaks=0 SANITIZE=1 bash tests/run-host-tests.sh /ruta/AppleMusic.apkm
bash tests/test_apk.sh /ruta/AppleMusic.apkm
```

La suite genera dos DEX propios para ejecutar una clase `Application` y una `Activity` de prueba. Verifica los retornos de ambos métodos `onCreate()`, tres vistas, píxeles de texto y fondo, y el comportamiento ante un fallo de presentación. La prueba funciona sin los APK de Apple. Los resultados del arranque de Apple Music se registran por separado.

La prueba Unicode recorre los 1.112.064 valores escalares válidos en bloques. La suite también verifica con datos sintéticos los bytes de una ruta con caracteres no ASCII, las longitudes UTF-16, las regiones de cadenas JNI, la liberación de copias y una operación completa de escritura, lectura y eliminación en memoria. Los registros de [Linux](host-validation.log) y [sanitizadores](host-sanitizers.log) incluyen los resultados.

La suite comprueba el estado observado, incluido el punto de parada. Un resultado PASS aquí confirma que se alcanzó ese punto. El script de arranque anterior comprueba el objetivo de abrir la aplicación. La ejecución con sanitizadores excluye la detección de fugas. Los controles, el dispositivo de audio y la pantalla del NRO se simulan en el PC. Las pruebas de sonido reproducen datos sintéticos.

## Preparar el diagnóstico para Switch 2

Con el ZIP de Actions puedes seguir las [instrucciones de preparación automática](../README.md#probar-el-diagnóstico-en-switch-2). El preparador comprueba las sumas del archivo, la cabecera del NRO, los cuatro archivos de prueba y el perfil de los APK. Usa solo compilaciones de confianza. Las sumas incluidas comprueban la integridad interna del paquete.

Antes de cada llamada nativa desde Java, Lunaria guarda `native_enter` en la SD. Si el registro termina sin el correspondiente `dex_jni`, el diagnóstico identifica la llamada incompleta. Esto por sí solo no establece la causa de la interrupción. El contador `jni_completed` indica cuántas llamadas devolvieron el control al código Java.

### Compilación local

1. En Windows abre `Lunaria.cmd`, elige **0** y facilita la ruta del APKM o XAPK. En Linux o WSL utiliza la primera orden de abajo. Elige un destino nuevo. El preparador valida el perfil local, conserva las firmas y copia el APK base, ARM64 y una sola densidad.
2. Para compilar ejecuta la segunda orden en Bash. Se requieren devkitA64, libounce y las herramientas de devkitPro, o una imagen local de Docker `ounce-devkit:latest` seleccionable con `OUNCE_IMAGE`. Se necesita zlib para el destino en `$DEVKITPRO/portlibs/switch` o en `ZLIB_ROOT`. Sin zlib, las pruebas básicas siguen disponibles y se bloquea la lectura del paquete.
3. Tras una compilación correcta, extrae `build/Lunaria-NX2-0.28.0-SD.zip` en la raíz de la SD. Copia también el contenido de `stage/` a esa raíz para situar los APK en `/switch/lunaria-probe/apple/`. El ZIP para SD solo contiene el NRO y los cuatro archivos de prueba propios.
4. Abre **Lunaria NX2 Probe** en hbmenu. Conserva una copia de `/switch/lunaria-probe/probe.log` antes de reiniciar, ya que cada ejecución reemplaza el registro.

```bash
python3 minimal.py /ruta/AppleMusic.apkm stage/switch/lunaria-probe/apple --dpi 320
bash switch2.sh
```

El APKM se prepara a partir de `base.apk` y de los módulos `split_config` de ARM64 y pantalla. Los archivos seleccionados cambian de nombre en la carpeta de destino. Su contenido se conserva íntegro. El cargador reconoce los cinco DEX de 7.1.0 y los cuatro de [7.0.3](runtime-profile-703.json).

La combinación válida usa `com.apple.android.music.apk`, `config.arm64_v8a.apk` y solo uno de `config.xhdpi.apk` o `config.xxhdpi.apk`. El lector comprueba tamaños y CRC, y evita mezclar un conjunto incompleto con archivos sueltos. El preparador de PC comprueba los SHA-256 del perfil. Véanse [el inventario](runtime-profile.json) y [las pruebas de integridad](apk-validation.log).

| Control | Función del diagnóstico |
| --- | --- |
| A | Comprobar el mando |
| R | Mostrar el icono del APK como prueba de imagen |
| X | Iniciar la prueba de audio estéreo |
| Y | Pausar o reanudar la prueba |
| B | Cancelar el audio o volver al diagnóstico desde el primer fotograma |
| + | Salir |

El modo heredado `preparar-apple-dex.py` analiza archivos sueltos y carece del recorrido completo desde el manifiesto. El asistente conserva las opciones independientes de ADB para quien ya disponga de Ouncarium. La opción predeterminada funciona sin esas herramientas y no se ha incorporado una imagen del sistema.

## Implementación y límites

- Cada máquina virtual crea un perfil temporal con un identificador aleatorio de 64 bits. Se conserva durante esa ejecución, sin copiar el identificador de otro dispositivo ni escribirlo en los registros. El servicio de ajustes permite consultas de lectura y valores predeterminados.
- La cuota de 128 MiB cubre cabeceras de objetos, campos, cadenas y matrices. Los metadatos de la VM y las asignaciones nativas se contabilizan aparte. El intérprete limita cada entrada JNI desde Java a 128 millones de pasos, con un máximo acumulado de 256 millones. Los contadores pueden variar entre ejecuciones.
- `guest_link` resume las búsquedas del cargador en las bibliotecas de la aplicación. `dex_jni_steps` mide las instrucciones de cada llamada. `result=returned` indica que el método devolvió el control a Java, incluso si devolvió un error. `ndk_step_limit`, `ndk_stop_offset` y `jni_unimplemented_slot` identifican paradas del intérprete.
- El puente admite los ocho tipos de matrices primitivas, copias JNI críticas y llamadas con argumentos en matrices de valores JNI. La lectura y escritura de campos por JNI admite enteros y referencias. Los campos flotantes quedan pendientes.


- `source/ndk_image.c` resuelve símbolos con tablas SysV o GNU y sigue las dependencias conocidas del APK. Separa los constructores ELF de la entrada JNI. `source/ndk_cpu.inc` ejecuta un subconjunto ARM64 con memoria de invitado y límites de pasos. Una importación enlazada puede tener solo parte de la API implementada.
- `source/app_jni.inc` y `source/java_native.inc` gestionan referencias locales y globales, llamadas DEX, exportaciones JNI y copias de arrays. El puente convierte las cadenas entre UTF-16, UTF-8 y UTF-8 modificado. Algunas operaciones de Java todavía se limitan a ASCII. La compatibilidad con Java, Kotlin y la reflexión es parcial.
- `source/app_lifecycle.inc` comprueba cada retorno antes de avanzar. Los metadatos de la aplicación proceden del manifiesto. El perfil simula API 32 para 7.1.0 y API 30 para 7.0.3. Ambos APK tienen como objetivo API 36. La cobertura de las API es parcial.
- El sistema de archivos y las preferencias son volátiles. Java y Bionic comparten el árbol de archivos. Las rutas privadas bajo `/data/data` y `/data/user/0` apuntan a los mismos archivos del usuario virtual. La ruta devuelta por `getDatabasePath` está disponible. La implementación del ayudante SQLite difiere la apertura, sin motor de base de datos conectado. El planificador cooperativo puede volver a entrar en `run()` tras una espera y no reanuda una pila arbitraria. El soporte de ejecutores y del bucle de mensajes es parcial.
- Faltan servicios de plataforma, red real para la aplicación y soporte completo de la interfaz Android. La prueba de imagen del icono funciona por separado. El NRO compila en GitHub Actions. La prueba física de Lunaria 0.27.1 confirma que los contadores finales del registro coinciden con los eventos y que Apple Music 7.1.0 se detiene en Application.onCreate.

## Créditos

Basado en [Lunaria de Yuichiro Nakada](https://github.com/yui0/lunaria). Se conservan sus avisos y la [licencia MPL 2.0](../source/vendor/LICENSE). El destino usa [libounce](https://github.com/ouncebrew/libounce) y el entorno de [ounce-devkit](https://github.com/ouncebrew/ounce-devkit). [Ouncarium](https://github.com/nyathea/ouncarium) figura como referencia para las pruebas opcionales. Proyecto independiente de Apple y Nintendo.
