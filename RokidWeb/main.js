import * as THREE from 'three';
import { RokidGlasses } from './rokid-webhid.js';
import { StereoGallery, LEFT_EYE_LAYER, RIGHT_EYE_LAYER } from './stereo-gallery.js';

// ---------------------------------------------------------------------------
// Settings (kept in localStorage)

const defaults = {
  mode: 'auto', predictionMs: 30, focalPx: 2360, ipdMm: 63, lowLatency: true, recenterOnPutOn: true,
  galleryView: 'room', galleryWidth: 2.0, galleryDistance: 2.5, keepDemo: false,
};
const settings = { ...defaults, ...JSON.parse(localStorage.getItem('rokid-webhid') || '{}') };
const save = () => localStorage.setItem('rokid-webhid', JSON.stringify(settings));

const EYE_HEIGHT_PX = 1080;        // one eye image on the glasses
const EYE_HEIGHT_M = 1.6;          // virtual eye height above the floor
const $ = (id) => document.getElementById(id);

// ---------------------------------------------------------------------------
// Renderer, rig and scene

// Low-latency mode: a "desynchronized" canvas lets Chrome put frames on screen
// without waiting for the page compositor (most effective in fullscreen),
// saving about one frame of delay. It can show tearing on some GPUs.
const canvas = document.createElement('canvas');
const context = canvas.getContext('webgl2', {
  antialias: true,
  alpha: false,
  desynchronized: !!settings.lowLatency,
  powerPreference: 'high-performance',
  xrCompatible: true,
});
const renderer = new THREE.WebGLRenderer({ canvas, context });
renderer.setPixelRatio(window.devicePixelRatio);
renderer.setSize(window.innerWidth, window.innerHeight);
renderer.setClearColor(0x000000, 1); // black = see-through on the glasses
document.body.prepend(renderer.domElement);

const scene = new THREE.Scene();

// head: rotated by the glasses; eyes: children offset by half the IPD.
const head = new THREE.Group();
head.position.set(0, EYE_HEIGHT_M, 0);
scene.add(head);
const leftEye = new THREE.PerspectiveCamera(30, 1, 0.05, 200);
const rightEye = new THREE.PerspectiveCamera(30, 1, 0.05, 200);
head.add(leftEye, rightEye);
// Stereo images: each eye camera also sees its own layer.
leftEye.layers.enable(LEFT_EYE_LAYER);
rightEye.layers.enable(RIGHT_EYE_LAYER);

// Camera used by WebXR (three positions it from the headset itself).
const xrCamera = new THREE.PerspectiveCamera(70, 1, 0.05, 200);
scene.add(xrCamera);

const spinners = [];
const demo = new THREE.Group();
scene.add(demo);
buildScene(demo);

const gallery = new StereoGallery(scene, head);

// ---------------------------------------------------------------------------
// Glasses

const glasses = new RokidGlasses();
// For experimenting from the browser console.
window.depthTether = { glasses, gallery, scene, head, THREE };
const basis = new THREE.Matrix4();
const vRight = new THREE.Vector3(), vUp = new THREE.Vector3(), vBack = new THREE.Vector3();

glasses.addEventListener('connect', (e) => {
  $('connect').textContent = 'Disconnect';
  $('recenter').disabled = false;
  showError('');
  console.log('Connected:', e.detail.modelName);
});
glasses.addEventListener('disconnect', () => {
  $('connect').textContent = 'Connect glasses';
  $('recenter').disabled = true;
});

$('connect').addEventListener('click', async () => {
  try {
    if (glasses.connected) await glasses.disconnect();
    else await glasses.connect();
  } catch (err) {
    showError(err.name === 'NotFoundError' ? 'No device chosen.' : String(err.message || err));
  }
});
$('recenter').addEventListener('click', () => glasses.recenter());

// Glasses' own controls (read from the sensor stream).
glasses.addEventListener('puton', () => { if (settings.recenterOnPutOn) glasses.recenter(); });
glasses.addEventListener('rawbutton', (e) => console.log('Rokid raw button/event byte:', e.detail.value));

if (!RokidGlasses.isSupported()) {
  $('connect').disabled = true;
  showError(window.isSecureContext
    ? 'This browser has no WebHID. Use Chrome or Edge on Windows.'
    : 'WebHID needs a secure page: open it from http://localhost or https://.');
} else {
  // Glasses granted on an earlier visit open without a prompt.
  glasses.reconnect().catch((err) => showError(String(err.message || err)));
}

// ---------------------------------------------------------------------------
// Fullscreen on the glasses' display

async function fullscreenOnGlasses() {
  if (document.fullscreenElement) { await document.exitFullscreen(); return; }
  let target;
  if ('getScreenDetails' in window) {
    try {
      const details = await window.getScreenDetails(); // asks for "window management" once
      const screens = details.screens;
      target = screens.find((s) => /rokid/i.test(s.label)) ||
               screens.find((s) => s.width >= 3 * s.height) ||        // 3840x1080 full SBS
               screens.find((s) => s.width === 1920 && s.height === 1080 && !s.isPrimary) ||
               screens.find((s) => !s.isPrimary);
    } catch { /* permission denied: fall back to the current screen */ }
  }
  try {
    await document.documentElement.requestFullscreen(target ? { screen: target } : {});
  } catch {
    // The permission prompt can use up the click; a second click then works.
    showError('Fullscreen was blocked. Click "Fullscreen on glasses" again, or drag this window onto the glasses and press F.');
  }
}
$('fullscreen').addEventListener('click', fullscreenOnGlasses);

// ---------------------------------------------------------------------------
// WebXR: on a real XR headset the headset drives the camera instead.

if (navigator.xr) {
  navigator.xr.isSessionSupported('immersive-vr').then((ok) => {
    if (!ok) return;
    const button = $('xr');
    button.hidden = false;
    renderer.xr.enabled = true;
    button.addEventListener('click', async () => {
      if (renderer.xr.isPresenting) { renderer.xr.getSession().end(); return; }
      const session = await navigator.xr.requestSession('immersive-vr', { optionalFeatures: ['local-floor'] });
      await renderer.xr.setSession(session);
      button.textContent = 'Exit VR';
      session.addEventListener('end', () => { button.textContent = 'Enter VR (WebXR)'; });
    });
  }).catch(() => {});
}

// ---------------------------------------------------------------------------
// Controls

const modes = ['auto', 'mono', 'half', 'full'];
function bindRange(id, key, format) {
  const input = $(id), out = $(id + 'Out');
  input.value = settings[key];
  const sync = () => { settings[key] = Number(input.value); out.textContent = format(settings[key]); save(); };
  input.addEventListener('input', sync);
  sync();
}
bindRange('prediction', 'predictionMs', (v) => `${v} ms`);
bindRange('focal', 'focalPx', (v) => `${v}`);
bindRange('ipd', 'ipdMm', (v) => `${v}`);
$('recenterOnPutOn').checked = !!settings.recenterOnPutOn;
$('recenterOnPutOn').addEventListener('change', () => { settings.recenterOnPutOn = $('recenterOnPutOn').checked; save(); });
$('lowLatency').checked = !!settings.lowLatency;
$('lowLatency').addEventListener('change', () => {
  settings.lowLatency = $('lowLatency').checked; save();
  location.reload(); // context attributes are fixed at creation
});
$('mode').value = settings.mode;
$('mode').addEventListener('change', () => { settings.mode = $('mode').value; save(); });

window.addEventListener('keydown', (e) => {
  if (e.target instanceof HTMLInputElement || e.target instanceof HTMLSelectElement) return;
  const key = e.key.toLowerCase();
  if (galleryKey(e)) { e.preventDefault(); return; }
  if (key === 'r') glasses.recenter();
  else if (key === 'f') fullscreenOnGlasses();
  else if (key === 'm') {
    settings.mode = modes[(modes.indexOf(settings.mode) + 1) % modes.length];
    $('mode').value = settings.mode; save();
  }
});

window.addEventListener('resize', () => renderer.setSize(window.innerWidth, window.innerHeight));

function showError(text) { $('error').textContent = text; }

// ---------------------------------------------------------------------------
// Stereo image gallery

const galleryViews = ['room', 'view'];
gallery.widthM = settings.galleryWidth;
gallery.distanceM = settings.galleryDistance;
gallery.setViewMode(settings.galleryView);

$('addFolder').addEventListener('click', async () => {
  showError('');
  if (StereoGallery.canPickFolders) {
    try { await gallery.pickFolder(); } catch (err) { if (err.name !== 'AbortError') showError(String(err.message || err)); }
  } else {
    $('folderInput').click();
  }
});
$('folderInput').addEventListener('change', (e) => { gallery.addFileList(e.target.files); e.target.value = ''; });
$('prevImage').addEventListener('click', () => gallery.step(-1));
$('nextImage').addEventListener('click', () => gallery.step(1));
$('closeImage').addEventListener('click', () => gallery.close());
$('placeImage').addEventListener('click', () => gallery.placeInFront());
$('swapEyes').addEventListener('click', () => gallery.toggleSwap());
$('imageList').addEventListener('change', () => {
  const [f, i] = $('imageList').value.split(':').map(Number);
  const folder = gallery.folders[f];
  if (folder) gallery.show(folder, i);
});
$('layoutOverride').addEventListener('change', () => gallery.setLayoutOverride($('layoutOverride').value));
$('galleryView').value = settings.galleryView;
$('galleryView').addEventListener('change', () => setGalleryView($('galleryView').value));
bindRange('galleryWidth', 'galleryWidth', (v) => `${v.toFixed(1)} m`);
bindRange('galleryDistance', 'galleryDistance', (v) => `${v.toFixed(1)} m`);
$('galleryWidth').addEventListener('input', () => { gallery.widthM = settings.galleryWidth; gallery.relayout(); });
$('galleryDistance').addEventListener('input', () => { gallery.distanceM = settings.galleryDistance; gallery.relayout(); });
$('keepDemo').checked = !!settings.keepDemo;
$('keepDemo').addEventListener('change', () => { settings.keepDemo = $('keepDemo').checked; save(); });

gallery.addEventListener('error', (e) => showError(`Could not open image: ${e.detail.message || e.detail}`));
gallery.addEventListener('change', renderGallery);
gallery.restore();
renderGallery();

function setGalleryView(view) {
  settings.galleryView = view;
  $('galleryView').value = view;
  save();
  gallery.setViewMode(view);
}

function renderGallery() {
  // Remembered / open folders
  const list = $('folderList');
  list.replaceChildren();
  gallery.folders.forEach((folder) => {
    const chip = document.createElement('div');
    chip.className = 'folder' + (folder.open ? ' open' : '');
    const open = document.createElement('button');
    open.textContent = folder.open ? `${folder.name} (${folder.items.length})` : `Open ${folder.name}`;
    open.title = folder.open ? 'Read this folder again' : 'Open this remembered folder';
    open.addEventListener('click', async () => {
      showError('');
      try { await gallery.openFolder(folder); } catch (err) { showError(String(err.message || err)); }
    });
    const forget = document.createElement('button');
    forget.textContent = '×';
    forget.title = 'Forget this folder';
    forget.addEventListener('click', () => gallery.forgetFolder(folder));
    chip.append(open, forget);
    list.append(chip);
  });

  // Images, grouped by folder
  const select = $('imageList');
  select.replaceChildren();
  gallery.folders.forEach((folder, f) => {
    if (!folder.open || !folder.items.length) return;
    const group = document.createElement('optgroup');
    group.label = folder.name;
    folder.items.forEach((item, i) => {
      const opt = document.createElement('option');
      opt.value = `${f}:${i}`;
      opt.textContent = `${item.title}  [${{ parallel: 'SBS', cross: 'cross', pair: 'L+R', mono: 'mono' }[item.layout]}]`;
      group.append(opt);
    });
    select.append(group);
  });
  if (gallery.current) select.value = `${gallery.folders.indexOf(gallery.current.folder)}:${gallery.current.index}`;

  const hasImages = gallery.allEntries.length > 0;
  $('prevImage').disabled = $('nextImage').disabled = !hasImages;
  for (const id of ['closeImage', 'placeImage', 'swapEyes']) $(id).disabled = !gallery.active;
  $('imageInfo').textContent = gallery.active ? gallery.describe()
    : hasImages ? 'Choose an image, or press → in fullscreen.'
    : gallery.folders.length ? 'Open a folder to list its images.' : '';
}

function galleryKey(e) {
  switch (e.key) {
    case 'ArrowRight': case 'PageDown': gallery.step(1); return true;
    case 'ArrowLeft': case 'PageUp': gallery.step(-1); return true;
  }
  switch (e.key.toLowerCase()) {
    case 'p': gallery.placeInFront(); return true;
    case 'x': gallery.toggleSwap(); return true;
    case 'c': gallery.close(); return true;
    case 'v': setGalleryView(galleryViews[(galleryViews.indexOf(settings.galleryView) + 1) % galleryViews.length]); return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// Frame loop

function resolveMode(width, height) {
  if (settings.mode !== 'auto') return settings.mode;
  return width >= 3 * height ? 'full' : 'mono';
}

let lastStatus = 0;
const clock = new THREE.Clock();

renderer.setAnimationLoop(() => {
  const dt = clock.getDelta();
  animate(scene, dt);

  if (renderer.xr.isPresenting) {
    renderer.render(scene, xrCamera);
    return;
  }

  // Head rotation from the glasses, as late as possible before drawing.
  const pose = glasses.getPose(settings.predictionMs / 1000);
  if (pose) {
    vRight.fromArray(pose.right);
    vUp.fromArray(pose.up);
    vBack.fromArray(pose.forward).negate();
    basis.makeBasis(vRight, vUp, vBack);
    head.quaternion.setFromRotationMatrix(basis);
  }

  const width = window.innerWidth, height = window.innerHeight;
  const mode = resolveMode(width, height);
  const fov = 2 * Math.atan(EYE_HEIGHT_PX / 2 / settings.focalPx) * THREE.MathUtils.RAD2DEG;
  const half = settings.ipdMm / 2000;
  gallery.update(fov, mode === 'full' ? (width / 2) / height : width / height);
  demo.visible = !gallery.active || settings.keepDemo;

  if (mode === 'mono') {
    leftEye.position.set(0, 0, 0);
    setupEye(leftEye, fov, width / height);
    renderer.setScissorTest(false);
    renderer.setViewport(0, 0, width, height);
    renderer.render(scene, leftEye);
  } else {
    // Full SBS: each half is a real eye image. Half SBS: each half is shown
    // stretched to the full width, so render it with the full-frame aspect.
    const aspect = mode === 'full' ? (width / 2) / height : width / height;
    leftEye.position.set(-half, 0, 0);
    rightEye.position.set(half, 0, 0);
    setupEye(leftEye, fov, aspect);
    setupEye(rightEye, fov, aspect);
    renderer.setScissorTest(true);
    const w = Math.floor(width / 2);
    renderer.setViewport(0, 0, w, height); renderer.setScissor(0, 0, w, height);
    renderer.render(scene, leftEye);
    renderer.setViewport(w, 0, width - w, height); renderer.setScissor(w, 0, width - w, height);
    renderer.render(scene, rightEye);
    renderer.setScissorTest(false);
  }

  const now = performance.now();
  if (now - lastStatus > 200) {
    lastStatus = now;
    updateStatus(mode, width, height);
  }
});

function setupEye(cam, fov, aspect) {
  if (cam.fov !== fov || cam.aspect !== aspect) {
    cam.fov = fov;
    cam.aspect = aspect;
    cam.updateProjectionMatrix();
  }
}

function updateStatus(mode, width, height) {
  const lines = [];
  if (!glasses.connected) lines.push('Not connected');
  else {
    lines.push(`${glasses.modelName}: ${glasses.packetRate.toFixed(0)} samples/s` +
      (glasses.fusion.biasValid ? '' : '  (hold still ~1 s to calibrate gyro)'));
    const ypr = glasses.getYawPitchRoll(0);
    if (ypr) lines.push(`yaw ${fmt(ypr.yaw)}°  pitch ${fmt(ypr.pitch)}°  roll ${fmt(ypr.roll)}°`);
    else lines.push('Waiting for sensor data…');
    const s = glasses.status;
    if (s) lines.push(`brightness ${s.brightness}%  volume ${s.volume}%  ${s.worn ? 'worn' : 'not worn'}`);
    const d = glasses.debugInfo;
    lines.push(`raw ${d.rawReports} (id ${d.lastReportId}, ${d.lastReportBytes} B)  fused ${d.fused}  init ${d.initialized}  pages ${d.collections}`);
    if (d.lastHead) lines.push(`bytes: ${d.lastHead}`);
  }
  lines.push(`Window ${width}x${height}, rendering ${{ mono: '2D', half: 'half SBS', full: 'full SBS' }[mode]}`);
  $('status').textContent = lines.join('\n');
}
const fmt = (v) => (v >= 0 ? ' ' : '') + v.toFixed(1);

// ---------------------------------------------------------------------------
// Demo content: things fixed in the room around the wearer.

function buildScene(scene) {
  scene.add(new THREE.HemisphereLight(0xffffff, 0x404060, 1.2));
  const sun = new THREE.DirectionalLight(0xffffff, 2.0);
  sun.position.set(2, 4, 3);
  scene.add(sun);

  const ahead = (deg, dist, y) => {
    const a = THREE.MathUtils.degToRad(deg);
    return new THREE.Vector3(Math.sin(a) * dist, y, -Math.cos(a) * dist);
  };

  // Heading markers every 15 degrees at 3 m: a lit compass around you.
  for (let deg = -180; deg < 180; deg += 15) {
    const major = deg % 45 === 0;
    const label = textSprite(deg === 0 ? 'AHEAD' : `${deg > 0 ? '+' : ''}${deg}°`, major ? '#7fd4ff' : '#4b88a8', major ? 0.22 : 0.15);
    label.position.copy(ahead(deg, 3, EYE_HEIGHT_M + 0.35));
    scene.add(label);
    const tick = new THREE.Mesh(new THREE.BoxGeometry(0.02, major ? 0.25 : 0.12, 0.02),
      new THREE.MeshBasicMaterial({ color: major ? 0x7fd4ff : 0x3a6a85 }));
    tick.position.copy(ahead(deg, 3, EYE_HEIGHT_M));
    scene.add(tick);
  }
  // Eye-level horizon ring.
  const ring = new THREE.Mesh(new THREE.TorusGeometry(3, 0.004, 6, 256), new THREE.MeshBasicMaterial({ color: 0x24506a }));
  ring.rotation.x = Math.PI / 2;
  ring.position.y = EYE_HEIGHT_M;
  scene.add(ring);

  // A 1 m wide panel straight ahead at 2 m: check the scale against the room.
  const panel = textPanel(['1 m wide panel, 2 m away', 'R = recenter   M = mode'], 1.0, 0.3);
  panel.position.copy(ahead(0, 2, EYE_HEIGHT_M - 0.45));
  panel.lookAt(head.position.clone().setY(panel.position.y));
  scene.add(panel);

  // Objects to the front, left and right.
  const knot = new THREE.Mesh(new THREE.TorusKnotGeometry(0.18, 0.06, 160, 20),
    new THREE.MeshStandardMaterial({ color: 0xff8a3d, metalness: 0.3, roughness: 0.35 }));
  knot.position.copy(ahead(0, 2, EYE_HEIGHT_M));
  scene.add(knot); spinners.push(knot);

  const colors = [0x5ee28a, 0xe25e9b, 0xf2d04b, 0x8f7bff];
  [-90, -40, 40, 90].forEach((deg, i) => {
    const cube = new THREE.Mesh(new THREE.BoxGeometry(0.3, 0.3, 0.3),
      new THREE.MeshStandardMaterial({ color: colors[i], roughness: 0.4 }));
    cube.position.copy(ahead(deg, 2.2, EYE_HEIGHT_M + (i % 2 ? 0.25 : -0.2)));
    scene.add(cube); spinners.push(cube);
  });

  // Floor grid 1 m squares (dim, so it doesn't hide the real floor).
  const grid = new THREE.GridHelper(10, 10, 0x2a3c48, 0x1a262e);
  scene.add(grid);
}

function animate(scene, dt) {
  for (const s of spinners) { s.rotation.y += dt * 0.6; s.rotation.x += dt * 0.25; }
}

function textCanvas(lines, widthPx, heightPx, color, background) {
  const canvas = document.createElement('canvas');
  canvas.width = widthPx; canvas.height = heightPx;
  const ctx = canvas.getContext('2d');
  if (background) {
    ctx.fillStyle = background; ctx.fillRect(0, 0, widthPx, heightPx);
    ctx.strokeStyle = '#7fd4ff'; ctx.lineWidth = 6; ctx.strokeRect(3, 3, widthPx - 6, heightPx - 6);
  }
  ctx.fillStyle = color;
  ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
  const size = Math.floor(heightPx / (lines.length + 1));
  ctx.font = `600 ${size}px system-ui, sans-serif`;
  lines.forEach((line, i) => ctx.fillText(line, widthPx / 2, heightPx * (i + 1) / (lines.length + 1)));
  const texture = new THREE.CanvasTexture(canvas);
  texture.colorSpace = THREE.SRGBColorSpace;
  texture.anisotropy = 4;
  return texture;
}

function textSprite(text, color, heightM) {
  const texture = textCanvas([text], 512, 128, color, null);
  const sprite = new THREE.Sprite(new THREE.SpriteMaterial({ map: texture, transparent: true, depthWrite: false }));
  sprite.scale.set(heightM * 4, heightM, 1);
  return sprite;
}

function textPanel(lines, widthM, heightM) {
  const texture = textCanvas(lines, 1024, Math.round(1024 * heightM / widthM), '#e8f6ff', '#0d2230');
  return new THREE.Mesh(new THREE.PlaneGeometry(widthM, heightM), new THREE.MeshBasicMaterial({ map: texture }));
}
