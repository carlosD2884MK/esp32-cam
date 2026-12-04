#pragma once

#include <Arduino.h>

const char PORTAL_PAGE[] PROGMEM = R"HTML(
<!doctype html>
<html lang="es">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>MKJ CAM</title>
  <style>
    :root{--bg:#0d1420;--card:#162131;--line:#263650;--text:#eef3f8;--muted:#9fb0c3;--accent:#3ea6ff;--ok:#38d27a;--warn:#ffc35a;--err:#ff6b6b}
    *{box-sizing:border-box}
    body{margin:0;font-family:system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;background:radial-gradient(circle at top,#1b2a40,var(--bg) 55%);color:var(--text);min-height:100vh}
    header{display:flex;align-items:center;justify-content:space-between;flex-wrap:wrap;gap:12px;max-width:1100px;margin:0 auto;padding:24px 20px 8px}
    h1{margin:0;font-size:1.6rem;letter-spacing:.5px}
    h2{margin:0 0 12px;font-size:1.05rem}
    .subtitle{color:var(--muted);margin:4px 0 0;font-size:.95rem}
    .pill{display:inline-flex;align-items:center;gap:8px;padding:6px 12px;border-radius:999px;background:var(--card);border:1px solid var(--line);font-size:.9rem}
    .dot{display:inline-block;width:12px;height:12px;border-radius:50%;flex:none}
    main{max-width:1100px;margin:0 auto;padding:12px 20px 40px;display:grid;grid-template-columns:repeat(auto-fit,minmax(300px,1fr));gap:16px}
    .card{background:var(--card);border:1px solid var(--line);border-radius:16px;padding:18px;box-shadow:0 8px 24px rgba(0,0,0,.25);min-width:0}
    .wide{grid-column:1/-1}
    img{display:block;max-width:100%}
    img#stream{width:100%;aspect-ratio:4/3;object-fit:contain;background:#000;border-radius:12px}
    img#photo{width:100%;margin-top:12px;border-radius:12px;background:#000}
    img[hidden],[hidden]{display:none!important}
    .buttons{display:flex;flex-wrap:wrap;gap:10px;margin-top:14px}
    button,.btn{background:var(--accent);color:#06121f;border:0;border-radius:10px;padding:10px 14px;font:inherit;font-weight:600;cursor:pointer;text-decoration:none;display:inline-block}
    button.secondary,.btn.secondary{background:#2a3b55;color:var(--text)}
    button:disabled{opacity:.5;cursor:default}
    input,select{font:inherit;padding:9px 10px;border-radius:8px;border:1px solid var(--line);background:#0d1523;color:var(--text);max-width:100%}
    input[readonly]{width:100%;min-width:0;font-family:ui-monospace,Consolas,monospace;font-size:.85rem}
    select,input[type=password]{width:100%}
    input[type=range]{width:100%;accent-color:var(--accent)}
    label{display:block;margin:12px 0 6px;color:var(--muted)}
    .field{display:flex;gap:8px;align-items:center;margin-bottom:12px}
    .field input{flex:1}
    .muted{color:var(--muted);font-size:.9rem;margin:6px 0}
    .msg{min-height:1.4em;margin:12px 0 0;color:var(--muted)}
    .warning{font-size:.88rem;color:var(--warn);margin:8px 0 0}
    .legend{list-style:none;padding:0;margin:0;display:grid;gap:12px}
    .legend li{display:flex;gap:12px;align-items:center;font-size:.92rem}
    .legend strong{color:var(--text)}
    .blink-fast{animation:blink 1s steps(1,end) infinite}
    .blink-slow{animation:blink 2.4s steps(1,end) infinite}
    @keyframes blink{50%{opacity:.1}}
    @media (prefers-reduced-motion:reduce){.blink-fast,.blink-slow{animation:none}}
    #wifiControls{margin-top:8px}
  </style>
</head>
<body>
<header>
  <div>
    <h1>MKJ CAM</h1>
    <p class="subtitle">Camara IP ESP32-S3 con video, fotos y descubrimiento ONVIF</p>
  </div>
  <div class="pill"><span class="dot" id="cameraDot"></span><span id="cameraText">Comprobando camara...</span></div>
</header>
<main>
  <section class="card wide">
    <h2>Video en vivo</h2>
    <img id="stream" alt="Video de la camara">
    <div class="buttons">
      <button id="streamPlay">Reproducir video</button>
      <button id="streamStop" class="secondary">Detener video</button>
      <button id="capture">Tomar foto</button>
      <a id="download" class="btn secondary" hidden>Descargar foto</a>
    </div>
    <img id="photo" alt="Foto capturada" hidden>
    <p id="photoHelp" class="warning" hidden></p>
    <p id="statusLine" class="msg" role="status">Conectando video...</p>
  </section>

  <section class="card">
    <h2>Agregar como camara IP</h2>
    <p class="muted">Copia la URL en tu NVR o app de camara. Tambien puede encontrarse por ONVIF en la misma red.</p>
    <label for="urlRtsp">Video RTSP (para VMS Pro, NVR y apps)</label>
    <div class="field"><input id="urlRtsp" readonly><button class="secondary" data-copy="urlRtsp">Copiar</button></div>
    <label for="urlStream">Video MJPEG (navegador)</label>
    <div class="field"><input id="urlStream" readonly><button class="secondary" data-copy="urlStream">Copiar</button></div>
    <label for="urlSnapshot">Foto (snapshot JPEG)</label>
    <div class="field"><input id="urlSnapshot" readonly><button class="secondary" data-copy="urlSnapshot">Copiar</button></div>
    <label for="urlOnvif">Servicio ONVIF</label>
    <div class="field"><input id="urlOnvif" readonly><button class="secondary" data-copy="urlOnvif">Copiar</button></div>
    <p id="onvifState" class="muted"></p>
  </section>

  <section class="card">
    <h2>Ajustes de imagen</h2>
    <label for="resolution">Resolucion</label>
    <select id="resolution">
      <option value="0">QVGA 320x240</option>
      <option value="1">VGA 640x480</option>
      <option value="2">SVGA 800x600</option>
      <option value="3">XGA 1024x768</option>
      <option value="4">HD 1280x720</option>
      <option value="5">SXGA 1280x1024</option>
      <option value="6">UXGA 1600x1200</option>
    </select>
    <label for="quality">Calidad JPEG: <output id="qualityValue"></output></label>
    <input id="quality" type="range" min="10" max="50" step="1">
    <p class="muted">Numero menor = mejor calidad y archivos mas grandes. Las resoluciones altas reducen los fps.</p>
  </section>

  <section class="card">
    <h2>Estado del LED RGB</h2>
    <ul class="legend">
      <li><span class="dot blink-fast" style="background:#e6e6e6"></span><span><strong>Blanco parpadeo rapido:</strong> arrancando</span></li>
      <li><span class="dot blink-slow" style="background:#3366ff"></span><span><strong>Azul lento:</strong> punto de acceso MKJ-CAM activo, esperando configuracion</span></li>
      <li><span class="dot blink-fast" style="background:#ffa630"></span><span><strong>Ambar parpadeo:</strong> conectando a la red Wi-Fi</span></li>
      <li><span class="dot" style="background:#38d27a"></span><span><strong>Verde fijo:</strong> conectada a la red y camara lista</span></li>
      <li><span class="dot blink-fast" style="background:#e04bff"></span><span><strong>Magenta parpadeo:</strong> error de Wi-Fi</span></li>
      <li><span class="dot blink-fast" style="background:#ff4d4d"></span><span><strong>Rojo parpadeo:</strong> camara no disponible</span></li>
      <li><span class="dot" style="background:#ff4d4d"></span><span><strong>Rojo fijo:</strong> error critico, revisa el monitor serie</span></li>
    </ul>
  </section>

  <section class="card">
    <h2>Conexion Wi-Fi</h2>
    <p id="wifiStatus" class="msg" role="status">Consultando estado...</p>
    <div id="wifiControls">
      <button id="scan" class="secondary">Buscar redes</button>
      <p id="scanStatus" class="muted" role="status"></p>
      <form id="wifiForm" hidden>
        <label>Red
          <select id="networks" required><option value="">Primero busca redes</option></select>
        </label>
        <label>Contrasena (vacia para redes abiertas)
          <input id="password" type="password" maxlength="64" autocomplete="off">
        </label>
        <button type="submit">Conectar</button>
      </form>
    </div>
  </section>

  <section class="card wide">
    <h2>Seguridad y notas</h2>
    <p class="warning">El AP es abierto: cualquiera cerca puede ver la camara, cambiar la red y capturar la contrasena. Usalo solo en un lugar de confianza.</p>
    <p class="warning">La red conectada tambien puede acceder a la camara sin autenticacion.</p>
    <p class="warning">Solo redes de 2.4 GHz. La conexion o el escaneo pueden cambiar el canal Wi-Fi e interrumpir el portal brevemente. Las redes 192.168.1.x seran rechazadas por conflicto con el AP.</p>
  </section>
</main>
<script>
  const $ = id => document.getElementById(id);
  const statusLine = $('statusLine');
  const stream = $('stream');
  const capture = $('capture');
  const download = $('download');
  const photo = $('photo');
  const photoHelp = $('photoHelp');
  const resolution = $('resolution');
  const quality = $('quality');
  const qualityValue = $('qualityValue');
  const cameraText = $('cameraText');
  const cameraDot = $('cameraDot');

  function setStatusLine(text) { statusLine.textContent = text; }

  photoHelp.textContent = 'Si el portal no permite descargar, manten pulsada la foto para guardarla, o abre ' + location.origin + '/photo en un navegador normal.';
  photo.onerror = () => setStatusLine('No se pudo mostrar la foto. Intenta tomarla de nuevo.');
  stream.onerror = () => { if (streamWanted) setStatusLine('No se pudo abrir el video. Puede estar en uso por otro programa: pulsa Reproducir para tomarlo.'); };
  stream.onload = () => { if (streamWanted) setStatusLine('Video conectado.'); };

  let streamWanted = false;

  async function playStream() {
    setStatusLine('Tomando el control del video...');
    try {
      const response = await fetch('/stream/play', {method: 'POST', cache: 'no-store'});
      if (!response.ok) throw new Error(await response.text());
      streamWanted = true;
      stream.src = 'http://' + location.hostname + ':81/stream';
    } catch (error) {
      setStatusLine('No se pudo reproducir el video: ' + error.message);
    }
  }

  async function stopStream() {
    streamWanted = false;
    stream.removeAttribute('src');
    try {
      await fetch('/stream/stop', {method: 'POST', cache: 'no-store'});
      setStatusLine('Video detenido. La camara queda libre para otros programas.');
    } catch (error) {
      setStatusLine('Video detenido en el portal, pero no se pudo avisar a la camara.');
    }
  }

  $('streamPlay').onclick = playStream;
  $('streamStop').onclick = stopStream;
  playStream();

  capture.onclick = async () => {
    capture.disabled = true;
    setStatusLine('Tomando foto...');
    try {
      const response = await fetch('/capture', {cache: 'no-store'});
      if (!response.ok) throw new Error(await response.text());
      await response.blob();
      photo.src = '/photo?t=' + Date.now();
      photo.hidden = false;
      photoHelp.hidden = false;
      download.href = '/download';
      download.hidden = false;
      setStatusLine('Foto lista para descargar.');
    } catch (error) {
      setStatusLine('Error al tomar la foto: ' + error.message);
    } finally { capture.disabled = false; }
  };

  function copyText(text) {
    const area = document.createElement('textarea');
    area.value = text;
    area.setAttribute('readonly', '');
    area.style.position = 'fixed';
    area.style.opacity = '0';
    document.body.appendChild(area);
    area.select();
    let copied = false;
    try { copied = document.execCommand('copy'); } catch (error) { copied = false; }
    area.remove();
    return copied;
  }
  document.querySelectorAll('[data-copy]').forEach(button => {
    button.onclick = () => {
      const input = $(button.dataset.copy);
      setStatusLine(copyText(input.value) ? 'URL copiada.' : 'No se pudo copiar. Selecciona el texto y copialo manualmente.');
    };
  });
  document.querySelectorAll('input[readonly]').forEach(input => { input.onfocus = () => input.select(); });

  async function loadCameraInfo() {
    try {
      const response = await fetch('/camera/info', {cache: 'no-store'});
      if (!response.ok) throw new Error(await response.text());
      const info = await response.json();
      $('urlStream').value = info.stream;
      $('urlRtsp').value = info.rtsp;
      $('urlSnapshot').value = info.snapshot;
      $('urlOnvif').value = info.onvifDevice;
      resolution.value = String(info.resolution);
      quality.value = info.quality;
      qualityValue.textContent = info.quality;
      cameraText.textContent = info.camera ? 'Camara lista' : 'Camara no disponible';
      cameraDot.style.background = info.camera ? 'var(--ok)' : 'var(--err)';
      $('onvifState').textContent = info.onvif
        ? 'ONVIF activo: la camara responde a la busqueda en tu red.'
        : 'ONVIF inactivo: se activa cuando la camara esta conectada a tu Wi-Fi.';
    } catch (error) {
      cameraText.textContent = 'Sin datos de la camara';
      cameraDot.style.background = 'var(--err)';
    }
  }

  async function applyCameraSetting(query) {
    const response = await fetch('/camera/settings?' + query, {method: 'POST'});
    if (!response.ok) throw new Error(await response.text());
  }
  resolution.onchange = async () => {
    try {
      await applyCameraSetting('res=' + resolution.value);
      setStatusLine('Resolucion aplicada.');
    } catch (error) { setStatusLine('No se pudo cambiar la resolucion: ' + error.message); }
  };
  quality.oninput = () => { qualityValue.textContent = quality.value; };
  quality.onchange = async () => {
    try {
      await applyCameraSetting('quality=' + quality.value);
      setStatusLine('Calidad aplicada.');
    } catch (error) { setStatusLine('No se pudo cambiar la calidad: ' + error.message); }
  };

  const wifiStatus = $('wifiStatus');
  const wifiControls = $('wifiControls');
  const scanStatus = $('scanStatus');
  const wifiForm = $('wifiForm');
  const networks = $('networks');
  const scan = $('scan');
  let connectionView = false;
  let submitting = false;
  let statusGeneration = 0;
  let connectionError = '';
  function showNetworkControls(event) {
    event.preventDefault();
    statusGeneration++;
    connectionView = false;
    connectionError = '';
    wifiControls.hidden = false;
    wifiForm.hidden = true;
    scanStatus.textContent = '';
    updateWifiStatus();
  }
  function addWifiAction(text, action) {
    const link = document.createElement('a');
    link.href = '#';
    link.textContent = text;
    link.onclick = action;
    wifiStatus.append(' ', link);
  }
  async function updateWifiStatus() {
    if (submitting) return;
    const generation = statusGeneration;
    try {
      const response = await fetch('/wifi/status', {cache: 'no-store'});
      if (!response.ok) throw new Error(await response.text());
      const data = await response.json();
      if (generation !== statusGeneration || submitting) return;
      if (connectionError && data.state !== 'connecting' && data.state !== 'connected') {
        wifiStatus.textContent = connectionError;
        addWifiAction('Intentar de nuevo', showNetworkControls);
        return;
      }
      connectionError = '';
      if (data.state === 'connecting') {
        connectionView = true;
        wifiControls.hidden = true;
      }
      wifiStatus.textContent = data.message;
      if (data.state === 'connected' && data.ip) {
        wifiStatus.append(' Red: ' + data.ssid + '. ');
        if (location.hostname !== data.ip) {
          wifiStatus.append('Desconectate de MKJ-CAM y conecta el telefono a ' + data.ssid + '. Abre: ');
        } else {
          wifiStatus.append('Direccion: ');
        }
        const link = document.createElement('a');
        link.href = 'http://' + data.ip + '/';
        link.textContent = link.href;
        wifiStatus.append(link);
        if (connectionView) addWifiAction('Cambiar red', showNetworkControls);
      } else if (data.state === 'error' && connectionView) {
        addWifiAction('Intentar de nuevo', showNetworkControls);
      } else if (!connectionView) {
        wifiStatus.append(' Clientes del AP: ' + data.clients + '.');
      }
    } catch (error) {
      if (generation === statusGeneration && !submitting) {
        wifiStatus.textContent = 'Sin comunicacion con la camara. Reconecta a la red e intenta de nuevo.';
        if (connectionView) addWifiAction('Intentar de nuevo', showNetworkControls);
      }
    }
  }
  scan.onclick = async () => {
    scan.disabled = true;
    wifiForm.hidden = true;
    try {
      const response = await fetch('/wifi/scan', {method: 'POST'});
      if (!response.ok) throw new Error(await response.text());
      scanStatus.textContent = 'Buscando redes...';
      let data;
      do {
        await new Promise(resolve => setTimeout(resolve, 1000));
        const result = await fetch('/wifi/scan', {cache: 'no-store'});
        if (!result.ok) throw new Error(await result.text());
        data = await result.json();
      } while (data.state === 'scanning' || data.state === 'idle');
      if (data.state !== 'done') throw new Error(data.message || 'No se pudo completar el escaneo.');
      networks.replaceChildren();
      const placeholder = document.createElement('option');
      placeholder.value = '';
      placeholder.textContent = data.networks.length ? 'Selecciona una red' : 'No se encontraron redes';
      networks.appendChild(placeholder);
      data.networks.forEach(network => {
        const option = document.createElement('option');
        option.value = network.ssid;
        option.textContent = network.ssid + ' (' + network.rssi + ' dBm, ' + (network.secure ? 'protegida' : 'abierta') + ')';
        networks.appendChild(option);
      });
      wifiForm.hidden = data.networks.length === 0;
      scanStatus.textContent = data.networks.length ? 'Redes encontradas: ' + data.networks.length : 'No se encontraron redes.';
    } catch (error) { scanStatus.textContent = 'Error al buscar redes: ' + error.message; }
    finally { scan.disabled = false; }
  };
  wifiForm.onsubmit = async event => {
    event.preventDefault();
    connectionView = true;
    submitting = true;
    connectionError = '';
    statusGeneration++;
    wifiControls.hidden = true;
    wifiStatus.textContent = 'Conectando...';
    try {
      const body = new URLSearchParams({ssid: networks.value, password: $('password').value});
      const response = await fetch('/wifi/connect', {method: 'POST', body});
      if (!response.ok) throw new Error(await response.text());
      $('password').value = '';
      setTimeout(() => { submitting = false; updateWifiStatus(); }, 750);
    } catch (error) {
      submitting = false;
      connectionError = 'Error al conectar: ' + error.message;
      wifiStatus.textContent = connectionError;
      addWifiAction('Intentar de nuevo', showNetworkControls);
    }
  };

  loadCameraInfo();
  setInterval(loadCameraInfo, 5000);
  updateWifiStatus();
  setInterval(updateWifiStatus, 2000);
</script>
</body>
</html>
)HTML";
