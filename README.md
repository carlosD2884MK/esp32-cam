# GOOUUU ESP32-S3-CAM

Proyecto PlatformIO/Arduino para una GOOUUU ESP32-S3-CAM con camara OV3660:
crea una red Wi-Fi local con portal cautivo, video MJPEG, captura y descarga de
fotos, ajuste de resolucion y calidad, y se puede agregar como **camara IP**
(URL de video/instantaneas o descubrimiento ONVIF). El LED RGB muestra el
estado del equipo.

## Antes de cargar

La configuracion supone una placa **N16R8** (flash de 16 MB y PSRAM octal de
8 MB). Comprueba el texto del modulo: si es diferente, ajusta `platformio.ini`.
El mapa de [pines](include/config.h) y el LED WS2812 en GPIO 48 se basan en
[referencias de GOOUUU ESP32-S3-CAM](https://github.com/nilseuropa/solar_os/blob/1276700075f05e70893b17b0de9a9b821f638812/boards/manifests/goouuu_esp32_s3cam.toml);
no se ha confirmado que todas las V1.5 sean identicas. Comprueba el esquema de
tu placa si la camara o el LED no funcionan.

## Cargar y usar

1. Abre esta carpeta en VS Code con PlatformIO.
2. Conecta la placa por USB. En placas con dos conectores, prueba primero el
   puerto USB-UART. Selecciona el puerto serie en PlatformIO si es necesario.
3. Ejecuta **Build** y despues **Upload**. Si no entra en modo de carga, mantén
   BOOT, pulsa RESET, suelta BOOT y vuelve a intentar.
4. Abre el monitor serie a **115200 baudios** y reinicia la placa.
5. Conecta el telefono o computadora a la red **MKJ-CAM**. Es una red
   **abierta, sin contrasena y sin Internet**: cualquier persona cercana
   conectada puede ver la imagen y controlar el LED. Usala solo en un entorno
   de confianza y desconecta la placa cuando no la uses.
6. Si el portal no aparece automaticamente, abre **http://192.168.1.1/** en el
   navegador. Algunos dispositivos avisan que la red no tiene Internet; elige
   mantener la conexion. La apertura automatica depende del sistema operativo;
   las redirecciones HTTPS no se pueden interceptar.
7. En el portal puedes ver el video en vivo, tomar una foto con **Tomar foto**
   y descargarla con **Descargar foto**. Tambien puedes cambiar la resolucion
   (QVGA a UXGA) y la calidad JPEG; los cambios se aplican al instante. La
   ultima foto permanece en la memoria de la placa hasta la siguiente captura o
   el reinicio. Si la ventana del portal no permite descargarla, abre
   **http://192.168.1.1/photo** en un navegador normal. El video usa el puerto
   HTTP 81. El video sirve a un solo cliente a la vez. Usa **Detener video** para
   liberar la camara (por ejemplo, para que Security Eye o VMS la usen) y
   **Reproducir video** para tomarla de nuevo desde el portal; esto cierra
   cualquier otro stream activo. Las fotos siguen disponibles mientras el video
   esta detenido. Si el video esta detenido, el stream responde 503.
8. Para conectar la camara a otra red de **2.4 GHz**, selecciona **Buscar
   redes**, elige una red, escribe su contrasena y pulsa **Conectar**. Al
   conectarse, la pagina muestra la IP asignada por el router. Anotala, conecta
   el telefono a esa misma red y abre esa direccion. El monitor serie tambien
   muestra la IP. Si falla, usa **Intentar de nuevo**.
   El AP permanece activo mientras tenga clientes; se apaga despues de 30
   segundos sin clientes, solo si la conexion al router tuvo exito. Si la
   conexion falla o se pierde, el AP permanece disponible o vuelve a activarse.
   El cambio de canal durante el escaneo o la conexion puede desconectar el
   telefono brevemente y cerrar el portal cautivo: vuelve a conectar a
   **MKJ-CAM** y abre **http://192.168.1.1/** si ocurre.
   La busqueda puede tardar varios segundos; si falla, la pagina y el monitor
   serie muestran en que etapa ocurrio el error.

## Agregar la camara como camara IP

Cuando la placa esta conectada al router (LED verde), puedes usarla desde
software de vigilancia, NVR o cualquier cliente que acepte URL:

| Uso | Direccion (reemplaza `IP`) |
| --- | --- |
| Video RTSP (VMS Pro, NVR, apps) | `rtsp://IP:554/stream` |
| Video MJPEG (navegador) | `http://IP:81/stream` |
| Instantanea JPEG | `http://IP/snapshot.jpg` |
| Servicio ONVIF | `http://IP/onvif/device_service` |

La pagina del portal muestra estas URL y permite copiarlas con un toque.

**RTSP:** el servidor escucha en el puerto 554 y envia JPEG con RFC 2435. Solo
acepta transporte TCP entrelazado (`RTP/AVP/TCP`), que es el que usan VMS Pro y
la mayoria de NVR. Atiende un cliente a la vez. Si pulsas **Detener video** en
el portal, la sesion RTSP activa se cierra y la camara queda libre para otro
programa. Ten en cuenta que no se ha probado aun con hardware: la compatibilidad
depende de que las tablas de Huffman del sensor coincidan con las estandar.

**Descubrimiento ONVIF:** mientras este conectada al router, la placa responde
a las busquedas WS-Discovery (multicast `239.255.255.250:3702`). Software como
ONVIF Device Manager puede encontrarla en la red y agregarla. Si no aparece,
prueba a agregarla manualmente con la URL de servicio ONVIF o la URL de video.

Limitaciones de la implementacion ONVIF:

- Es minima: cubre dispositivo, medios, perfil de video, URL de stream e
  instantanea. No implementa todos los servicios del estandar.
- No tiene autenticacion; las peticiones con WS-Security se ignoran.
- Falta `GetSystemDateAndTime` y `GetServiceCapabilities`, por lo que algunos
  NVR pueden rechazarla.
- No se ha probado con todos los clientes ONVIF; puede requerir ajustes.
- El descubrimiento solo funciona mientras la placa esta conectada a la red del
  router, no en el modo AP.

El AP usa `192.168.1.1/24`. Se rechazan las redes cuya subred se solape con
`192.168.1.0/24`, algo habitual en routers domesticos. En ese caso hay que
usar otra red o cambiar la subred del router. La comprobacion se realiza al
recibir la IP, por lo que puede haber una interrupcion breve antes del rechazo.
La ultima red conectada correctamente se guarda en la memoria no volatil y se
intenta al reiniciar. La contrasena se guarda en esa memoria y se transmite
sin cifrar por el portal HTTP abierto; cualquier cliente conectado podria
capturarla. En la red del router tampoco hay autenticacion para acceder a la
camara o cambiar la configuracion. Usa solo redes y entornos de confianza.

## Restablecer Wi-Fi

Conecta un pulsador entre **GPIO20 y GND**; el firmware utiliza la resistencia
pull-up interna. Mantenerlo pulsado durante **10 segundos** borra la red
guardada y reinicia la placa en modo AP. Un toque corto no borra nada.
GPIO20 tambien corresponde a USB D+ en el ESP32-S3: verifica el cableado de tu
placa y no lo uses como boton si esta ocupado por el USB nativo. Utiliza el
puerto USB-UART para programar cuando corresponda.

## Estado del LED RGB

El LED WS2812 (GPIO 48) indica el estado del equipo. Si varias condiciones
ocurren a la vez, se muestra la de mayor prioridad:

| Prioridad | Estado | LED |
| --- | --- | --- |
| 1 | Error fatal (no arranca) | Rojo fijo |
| 2 | Arrancando | Blanco parpadeo rapido |
| 3 | Error de la camara | Rojo parpadeo rapido |
| 4 | Modo AP (red MKJ-CAM activa) | Azul parpadeo lento |
| 5 | Conectando al router | Ambar parpadeo rapido |
| 6 | Error de Wi-Fi | Magenta parpadeo rapido |
| 7 | Conectado al router y listo | Verde fijo |

El LED de prueba RGB y su control en el portal se eliminaron.

Sin PSRAM se intenta usar un solo buffer; el rendimiento puede ser inferior.
El firmware esta pensado para pruebas locales, sin autenticacion ni cifrado.
