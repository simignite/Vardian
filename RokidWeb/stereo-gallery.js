// Stereo image gallery: shows side-by-side (parallel), cross-eyed and
// left/right-pair images from local folders, each eye seeing its own image.
//
// Eye separation uses three.js layers: the left camera renders layer 1, the
// right camera layer 2 (WebXR cameras use the same convention). Everything
// else stays on layer 0 and is seen by both eyes.

import * as THREE from 'three';

export const LEFT_EYE_LAYER = 1;
export const RIGHT_EYE_LAYER = 2;

const IMAGE_EXT = /\.(png|jpe?g|webp|gif|bmp|avif)$/i;
const CROSS_TOKENS = new Set(['rlf', 'rl', 'cross', 'crosseyed', 'crossview', 'xeyed', 'x']);
const PARALLEL_TOKENS = new Set(['lrf', 'lr', 'sbs', 'fsbs', 'hsbs', 'parallel', 'stereo']);
const HALF_TOKENS = new Set(['half', 'hsbs']);
const SKIP_TOKENS = new Set(['depth', 'disparity', 'normal', 'normals', 'mask']);

export const LAYOUT_LABELS = {
  parallel: 'Parallel SBS (left | right)',
  cross: 'Cross-eyed (right | left)',
  pair: 'Separate left/right files',
  mono: 'Mono (same image both eyes)',
};

/**
 * Works out the stereo layout from a file name:
 *   ..._LRF_Full_SBS.png  -> parallel     ..._RLF_cross.png -> cross
 *   ..._left_rgba.png + ..._right_rgba.png -> one "pair" item
 *   ..._Half_SBS.png      -> parallel, each half squeezed to half width
 * Returns null for non-images and depth/normal maps.
 */
export function classifyName(name) {
  if (!IMAGE_EXT.test(name)) return null;
  const stem = name.replace(/\.[^.]+$/, '');
  const tokens = stem.toLowerCase().split(/[_\-.\s]+/).filter(Boolean);
  if (tokens.some((t) => SKIP_TOKENS.has(t))) return null;

  const sideIndex = tokens.findIndex((t) => t === 'left' || t === 'right');
  if (sideIndex >= 0) {
    // Pair key: the name with the side word removed, e.g. "Dev_left_rgba" -> "dev|rgba".
    const key = tokens.filter((_, i) => i !== sideIndex).join('|');
    return { layout: 'pair', side: tokens[sideIndex], key, base: stem };
  }
  const half = tokens.some((t) => HALF_TOKENS.has(t));
  if (tokens.some((t) => CROSS_TOKENS.has(t))) return { layout: 'cross', half, base: stem };
  if (tokens.some((t) => PARALLEL_TOKENS.has(t))) return { layout: 'parallel', half, base: stem };
  return { layout: 'mono', half: false, base: stem, guessed: true };
}

/** Groups a folder's file names into viewable items (pairs merged, sorted by name). */
export function buildItems(names) {
  const items = [];
  const pairs = new Map();
  for (const name of names) {
    const c = classifyName(name);
    if (!c) continue;
    if (c.layout === 'pair') {
      const p = pairs.get(c.key) || { left: null, right: null, base: c.base };
      p[c.side] = name;
      pairs.set(c.key, p);
    } else {
      items.push({ title: name, layout: c.layout, half: c.half, guessed: !!c.guessed, files: { main: name } });
    }
  }
  for (const p of pairs.values()) {
    if (p.left && p.right) {
      const title = p.left.replace(/left/i, 'L+R');
      items.push({ title, layout: 'pair', half: false, files: { left: p.left, right: p.right } });
    } else {
      const only = p.left || p.right; // a lone half of a pair: show it in both eyes
      items.push({ title: only, layout: 'mono', half: false, files: { main: only } });
    }
  }
  items.sort((a, b) => a.title.localeCompare(b.title, undefined, { numeric: true, sensitivity: 'base' }));
  return items;
}

// ---------------------------------------------------------------------------
// Remembered folders (File System Access API handles kept in IndexedDB)

const DB_NAME = 'depthtether-gallery';

function openDb() {
  return new Promise((resolve, reject) => {
    const req = indexedDB.open(DB_NAME, 1);
    req.onupgradeneeded = () => req.result.createObjectStore('folders', { keyPath: 'id', autoIncrement: true });
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}

async function dbRequest(mode, fn) {
  const db = await openDb();
  return new Promise((resolve, reject) => {
    const tx = db.transaction('folders', mode);
    const req = fn(tx.objectStore('folders'));
    tx.oncomplete = () => { db.close(); resolve(req && req.result); };
    tx.onerror = () => { db.close(); reject(tx.error); };
  });
}

const dbAll = () => dbRequest('readonly', (s) => s.getAll());
const dbAdd = (record) => dbRequest('readwrite', (s) => s.add(record));
const dbDelete = (id) => dbRequest('readwrite', (s) => s.delete(id));

// ---------------------------------------------------------------------------

export class StereoGallery extends EventTarget {
  /**
   * @param {THREE.Scene} scene
   * @param {THREE.Object3D} head  the tracked head (eye cameras are its children)
   */
  constructor(scene, head) {
    super();
    this.scene = scene;
    this.head = head;
    /** @type {{id?:number, name:string, handle?:FileSystemDirectoryHandle, files?:Map<string,File>, items:object[], open:boolean}[]} */
    this.folders = [];
    this.current = null;       // { folder, index }
    this.layoutOverride = '';  // '' = from file name
    this.viewMode = 'room';    // 'room' | 'view'
    this.widthM = 2.0;         // panel width in the room
    this.distanceM = 2.5;
    this.fill = 0.95;          // 'view' mode: fraction of the eye's view to fill

    this.root = new THREE.Group();
    this.root.visible = false;
    scene.add(this.root);
    const geometry = new THREE.PlaneGeometry(1, 1);
    const mat = () => new THREE.MeshBasicMaterial({ transparent: true, toneMapped: false, side: THREE.DoubleSide });
    this.leftMesh = new THREE.Mesh(geometry, mat());
    this.rightMesh = new THREE.Mesh(geometry, mat());
    this.leftMesh.layers.set(LEFT_EYE_LAYER);
    this.rightMesh.layers.set(RIGHT_EYE_LAYER);
    this.root.add(this.leftMesh, this.rightMesh);
    this.caption = makeCaption();
    this.root.add(this.caption.sprite);

    this._textures = [];
    this._eyeAspect = 16 / 9;   // of the shown image
    this._loadToken = 0;
    this._placed = false;
  }

  static get canPickFolders() { return 'showDirectoryPicker' in window; }

  get active() { return !!this.current; }

  get currentItem() {
    return this.current ? this.current.folder.items[this.current.index] : null;
  }

  /** All items across open folders, in display order. */
  get allEntries() {
    const out = [];
    for (const folder of this.folders) {
      if (!folder.open) continue;
      folder.items.forEach((item, index) => out.push({ folder, index, item }));
    }
    return out;
  }

  // --- folders --------------------------------------------------------------

  /** Restores remembered folders (closed until reopened from a click). */
  async restore() {
    if (!StereoGallery.canPickFolders) return;
    try {
      for (const rec of await dbAll()) {
        this.folders.push({ id: rec.id, name: rec.name, handle: rec.handle, items: [], open: false });
      }
    } catch (err) { console.warn('Could not read remembered folders', err); }
    this._changed();
  }

  /** Shows the folder picker (call from a click) and opens the chosen folder. */
  async pickFolder() {
    const handle = await window.showDirectoryPicker({ id: 'depthtether-stereo', mode: 'read', startIn: 'pictures' });
    for (const f of this.folders) {
      if (f.handle && await f.handle.isSameEntry(handle)) { await this.openFolder(f); return f; }
    }
    const folder = { name: handle.name, handle, items: [], open: false };
    try { folder.id = await dbAdd({ name: handle.name, handle }); } catch (err) { console.warn('Could not remember folder', err); }
    this.folders.push(folder);
    await this.openFolder(folder);
    return folder;
  }

  /** Fallback for browsers without showDirectoryPicker: files from <input webkitdirectory>. */
  addFileList(fileList) {
    const byFolder = new Map();
    for (const file of fileList) {
      const parts = (file.webkitRelativePath || file.name).split('/');
      if (parts.length !== 2) continue; // top level of the chosen folder only
      if (!byFolder.has(parts[0])) byFolder.set(parts[0], new Map());
      byFolder.get(parts[0]).set(file.name, file);
    }
    let first = null;
    for (const [name, files] of byFolder) {
      const folder = { name, files, items: buildItems([...files.keys()]), open: true };
      this.folders.push(folder);
      first = first || folder;
    }
    this._changed();
    if (first && first.items.length && !this.current) this.show(first, 0);
  }

  /** Lists (or re-lists) a folder. Needs a click the first time per visit (read permission). */
  async openFolder(folder) {
    if (folder.handle) {
      let state = await folder.handle.queryPermission({ mode: 'read' });
      if (state !== 'granted') state = await folder.handle.requestPermission({ mode: 'read' });
      if (state !== 'granted') throw new Error(`No permission to read "${folder.name}".`);
      const names = [];
      for await (const entry of folder.handle.values()) {
        if (entry.kind === 'file') names.push(entry.name);
      }
      folder.items = buildItems(names);
    }
    folder.open = true;
    this._changed();
    if (folder.items.length && (!this.current || this.current.folder === folder)) {
      this.show(folder, Math.min(this.current ? this.current.index : 0, folder.items.length - 1));
    }
  }

  async forgetFolder(folder) {
    if (folder.id !== undefined) { try { await dbDelete(folder.id); } catch { /* ignore */ } }
    this.folders = this.folders.filter((f) => f !== folder);
    if (this.current && this.current.folder === folder) this.close();
    this._changed();
  }

  // --- showing ----------------------------------------------------------------

  async show(folder, index) {
    const item = folder.items[index];
    if (!item) return;
    this.current = { folder, index };
    const token = ++this._loadToken;
    this._changed();
    try {
      const get = (name) => folder.handle
        ? folder.handle.getFileHandle(name).then((h) => h.getFile())
        : Promise.resolve(folder.files.get(name));
      let textures;
      if (item.files.main) {
        textures = [await loadTexture(await get(item.files.main))];
      } else {
        textures = await Promise.all([get(item.files.left), get(item.files.right)].map(async (f) => loadTexture(await f)));
      }
      if (token !== this._loadToken) { textures.forEach((t) => t.dispose()); return; } // superseded
      const wasHidden = !this.root.visible;
      this._setTextures(item, textures);
      if (wasHidden || !this._placed) this.placeInFront(); // appear where you are looking
      this.root.visible = true;
      this._changed();
    } catch (err) {
      if (token === this._loadToken) this.dispatchEvent(new CustomEvent('error', { detail: err }));
    }
  }

  step(delta) {
    const entries = this.allEntries;
    if (!entries.length) return;
    let i = this.current ? entries.findIndex((e) => e.folder === this.current.folder && e.index === this.current.index) : -1;
    i = (i + delta + entries.length) % entries.length;
    this.show(entries[i].folder, entries[i].index);
  }

  close() {
    this._loadToken++;
    this.current = null;
    this.root.visible = false;
    this._disposeTextures();
    this._changed();
  }

  setLayoutOverride(layout) {
    this.layoutOverride = layout;
    if (this.current) this.show(this.current.folder, this.current.index);
  }

  /** Swaps parallel <-> cross for the current image (for files named the wrong way). */
  toggleSwap() {
    const item = this.currentItem;
    if (!item) return;
    const layout = this.layoutOverride || item.layout;
    if (layout === 'parallel' || layout === 'cross' || layout === 'pair') {
      this._swapped = !this._swapped;
      this._applyEyes();
      this._changed();
    }
  }

  setViewMode(mode) {
    this.viewMode = mode;
    if (mode === 'room') {
      this.scene.attach(this.root);
      this.placeInFront();
    } else {
      this.head.add(this.root);
      this.root.position.set(0, 0, 0);
      this.root.quaternion.identity();
    }
    this._layout();
    this._changed();
  }

  /** Room mode: puts the image straight along the current gaze, facing you. */
  placeInFront() {
    if (this.viewMode !== 'room') return;
    if (this.root.parent !== this.scene) this.scene.attach(this.root);
    const headPos = new THREE.Vector3();
    this.head.getWorldPosition(headPos);
    const dir = new THREE.Vector3(0, 0, -1).applyQuaternion(this.head.getWorldQuaternion(new THREE.Quaternion()));
    this.root.position.copy(headPos).addScaledVector(dir, this.distanceM);
    this.root.lookAt(headPos);
    this._placed = true;
    this._layout();
  }

  /** Re-applies width/distance after they were changed. */
  relayout() {
    if (this.viewMode === 'room' && this._placed) {
      // Keep the direction, change the distance.
      const headPos = new THREE.Vector3();
      this.head.getWorldPosition(headPos);
      const dir = this.root.position.clone().sub(headPos);
      if (dir.lengthSq() > 1e-6) this.root.position.copy(headPos).addScaledVector(dir.normalize(), this.distanceM);
    }
    this._layout();
  }

  /** Call every frame with the eye cameras' vertical FOV (deg) and aspect (view mode sizing). */
  update(fovDeg, eyeAspect) {
    this._fov = fovDeg;
    this._viewAspect = eyeAspect;
    if (this.viewMode === 'view' && this.root.visible) this._layout();
  }

  /** Text describing the current image. */
  describe() {
    const item = this.currentItem;
    if (!item) return '';
    const layout = this.layoutOverride || item.layout;
    const size = this._eyeSize ? `${this._eyeSize[0]}×${this._eyeSize[1]} per eye` : 'loading…';
    return `${item.title}\n${LAYOUT_LABELS[layout]}${item.half && !this.layoutOverride ? ', half width' : ''}` +
      `${this._swapped ? ' (eyes swapped)' : ''}${item.guessed && !this.layoutOverride ? ' (layout not in name)' : ''}, ${size}`;
  }

  // --- internals --------------------------------------------------------------

  _setTextures(item, textures) {
    this._disposeTextures();
    this._swapped = false;
    const layout = this.layoutOverride || item.layout;
    const img = textures[0].image;
    const half = !this.layoutOverride && item.half;
    let left, right, eyeW, eyeH = img.height;
    if (layout === 'pair' && textures.length === 2) {
      [left, right] = textures;
      eyeW = img.width;
    } else if (layout === 'parallel' || layout === 'cross' || layout === 'pair') {
      const base = textures[0];
      left = base;
      right = base.clone();
      const leftHalf = layout === 'cross' ? 0.5 : 0;
      left.repeat.set(0.5, 1); left.offset.set(leftHalf, 0);
      right.repeat.set(0.5, 1); right.offset.set(0.5 - leftHalf, 0);
      left.needsUpdate = right.needsUpdate = true;
      eyeW = half ? img.width : img.width / 2; // half SBS: each half is shown stretched back
      textures.push(right);
    } else {
      left = right = textures[0];
      eyeW = img.width;
    }
    this._textures = textures;
    this._eyeTextures = [left, right];
    this._eyeAspect = eyeW / eyeH;
    this._eyeSize = [Math.round(layout === 'pair' || layout === 'mono' ? img.width : img.width / 2), img.height];
    this._applyEyes();
    this.caption.set(item.title);
    this._layout();
  }

  _applyEyes() {
    if (!this._eyeTextures) return;
    const [l, r] = this._swapped ? [this._eyeTextures[1], this._eyeTextures[0]] : this._eyeTextures;
    this.leftMesh.material.map = l;
    this.rightMesh.material.map = r;
    this.leftMesh.material.needsUpdate = this.rightMesh.material.needsUpdate = true;
  }

  _layout() {
    let w, h, z = 0;
    if (this.viewMode === 'view') {
      // Fill the eye's view (fitted, keeping the image's aspect) at a fixed depth.
      const d = this.distanceM;
      const fov = THREE.MathUtils.degToRad(this._fov || 26);
      const viewH = 2 * d * Math.tan(fov / 2) * this.fill;
      const viewW = viewH * (this._viewAspect || 16 / 9);
      h = viewH; w = h * this._eyeAspect;
      if (w > viewW) { w = viewW; h = w / this._eyeAspect; }
      z = -d;
    } else {
      // Fit inside a 16:9 frame of the chosen width, so portrait sprites aren't huge.
      w = this.widthM; h = w / this._eyeAspect;
      const maxH = this.widthM * 9 / 16;
      if (h > maxH) { h = maxH; w = h * this._eyeAspect; }
    }
    for (const m of [this.leftMesh, this.rightMesh]) { m.scale.set(w, h, 1); m.position.set(0, 0, z); }
    const cap = this.caption.sprite;
    cap.visible = this.viewMode === 'room';
    cap.scale.set(Math.min(w, 1.6), Math.min(w, 1.6) / 8, 1);
    cap.position.set(0, -h / 2 - cap.scale.y * 0.7, z);
  }

  _disposeTextures() {
    for (const t of this._textures) t.dispose();
    this._textures = [];
    this._eyeTextures = null;
    this._eyeSize = null;
    this.leftMesh.material.map = this.rightMesh.material.map = null;
  }

  _changed() { this.dispatchEvent(new Event('change')); }
}

async function loadTexture(file) {
  if (!file) throw new Error('File not found');
  const url = URL.createObjectURL(file);
  try {
    const texture = await new THREE.TextureLoader().loadAsync(url);
    texture.colorSpace = THREE.SRGBColorSpace;
    texture.anisotropy = 8;
    texture.wrapS = texture.wrapT = THREE.ClampToEdgeWrapping;
    return texture;
  } finally {
    URL.revokeObjectURL(url);
  }
}

function makeCaption() {
  const canvas = document.createElement('canvas');
  canvas.width = 1024; canvas.height = 128;
  const texture = new THREE.CanvasTexture(canvas);
  texture.colorSpace = THREE.SRGBColorSpace;
  const sprite = new THREE.Sprite(new THREE.SpriteMaterial({ map: texture, transparent: true, depthWrite: false }));
  return {
    sprite,
    set(text) {
      const ctx = canvas.getContext('2d');
      ctx.clearRect(0, 0, canvas.width, canvas.height);
      ctx.fillStyle = '#9fd8ff';
      ctx.font = '500 52px system-ui, sans-serif';
      ctx.textAlign = 'center'; ctx.textBaseline = 'middle';
      let t = text;
      while (ctx.measureText(t).width > canvas.width - 40 && t.length > 8) t = t.slice(0, -2);
      if (t !== text) t = t.slice(0, -1) + '…';
      ctx.fillText(t, canvas.width / 2, canvas.height / 2);
      texture.needsUpdate = true;
    },
  };
}
