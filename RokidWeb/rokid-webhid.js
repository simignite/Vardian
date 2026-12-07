// Rokid Max / Max 2 head tracking over WebHID (Chrome / Edge).
//
// A straight port of DepthTether's RokidFusion (Mahony filter + gyro bias
// estimation) and packet parser. No dependencies; works with any renderer.
//
//   import { RokidGlasses } from './rokid-webhid.js';
//   const glasses = new RokidGlasses();
//   await glasses.connect();          // from a click handler (shows Chrome's device chooser)
//   const pose = glasses.getPose(0.02); // { right, up, forward } in three.js axes, or null
//
// Pose axes follow three.js: +X right, +Y up, -Z forward (right-handed).

export const ROKID_VENDOR_ID = 0x04d2;
export const ROKID_USAGE_PAGE = 0xff00;
export const ROKID_MODELS = [
  { productId: 0x162f, name: 'Rokid Max' },
  { productId: 0x2002, name: 'Rokid Max 2' },
];

const PKT_SENSOR = 4;     // old-style, one sensor per packet
const PKT_COMBINED = 17;  // 0x11: timestamp + accel + gyro + magnetometer
const SENSOR_ACCEL = 1;
const SENSOR_GYRO = 2;

// ---------------------------------------------------------------------------
// Small vector / quaternion helpers (plain arrays: [x, y, z], [w, x, y, z]).

const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const scale = (a, s) => [a[0] * s, a[1] * s, a[2] * s];
const add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const length = (a) => Math.sqrt(dot(a, a));

function qnormalize(q) {
  const n = Math.hypot(q[0], q[1], q[2], q[3]);
  if (!(n > 0) || !Number.isFinite(n)) return [1, 0, 0, 0];
  return [q[0] / n, q[1] / n, q[2] / n, q[3] / n];
}

function qmultiply(a, b) {
  return [
    a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3],
    a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2],
    a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1],
    a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0],
  ];
}

// Rotates v by q (sensor -> world).
function qrotate(q, v) {
  const u = [q[1], q[2], q[3]];
  const t = scale(cross(u, v), 2);
  return add(add(v, scale(t, q[0])), cross(u, t));
}

const qconjugate = (q) => [q[0], -q[1], -q[2], -q[3]];

// ---------------------------------------------------------------------------
// Sensor fusion. World frame: right-handed, Z up, X forward at recenter, Y left.

const STANDARD_GRAVITY = 9.80665;
const GRAVITY_TOLERANCE = 1.5;     // m/s^2 around 1 g where accel is trusted for tilt
const KP = 1.0;                    // Mahony gains
const KI = 0.005;
const STILL_GYRO_THRESHOLD = 0.03; // rad/s per axis
const STILL_WINDOW_SECONDS = 1.0;
const BIAS_BLEND = 0.25;
const MAX_STEP_SECONDS = 0.1;

export class RokidFusion {
  constructor() {
    this.bias = [0, 0, 0];
    this.biasValid = false;
    this.reset();
  }

  reset() {
    this.initialized = false;
    this.lastTimestamp = 0;   // ns (Number: exact up to ~104 days of uptime)
    this.q = [1, 0, 0, 0];
    this.integralError = [0, 0, 0];
    this.stillSum = [0, 0, 0];
    this.stillSamples = 0;
    this.stillSeconds = 0;
    this.stationary = false;
    this.headUpSign = 1;
    this.yawReference = 0;
    this.lastOmega = [0, 0, 0];
    // The gyro bias belongs to the sensor, so it survives resets.
  }

  upInSensor() {
    return qrotate(qconjugate(this.q), [0, 0, 1]);
  }

  initializeFromAccel(accel) {
    const a = scale(accel, 1 / length(accel));
    const d = a[2]; // dot(a, +Z)
    if (d < -0.999999) {
      this.q = [0, 1, 0, 0];
    } else {
      const c = cross(a, [0, 0, 1]);
      this.q = qnormalize([1 + d, c[0], c[1], c[2]]);
    }
    this.initialized = true;
    this.recenter();
  }

  /** accel in m/s^2, gyro in rad/s (sensor axes), timestamp in ns. */
  update(accel, gyro, timestampNs) {
    if (![...accel, ...gyro].every(Number.isFinite)) return false;

    const accelNorm = length(accel);
    const accelUsable = Math.abs(accelNorm - STANDARD_GRAVITY) < GRAVITY_TOLERANCE;

    if (!this.initialized) {
      if (!accelUsable) return false;
      this.initializeFromAccel(accel);
      this.lastTimestamp = timestampNs;
      return true;
    }

    if (timestampNs <= this.lastTimestamp) { // device clock restarted
      this.lastTimestamp = timestampNs;
      return false;
    }
    const dt = (timestampNs - this.lastTimestamp) / 1e9;
    this.lastTimestamp = timestampNs;
    if (dt > MAX_STEP_SECONDS) return false;

    // Gyro bias: average the raw gyro over 1 s windows in which the head is still.
    const corrected = sub(gyro, this.bias);
    const stillNow = accelUsable &&
      Math.abs(corrected[0]) < STILL_GYRO_THRESHOLD &&
      Math.abs(corrected[1]) < STILL_GYRO_THRESHOLD &&
      Math.abs(corrected[2]) < STILL_GYRO_THRESHOLD;
    if (stillNow) {
      this.stillSum = add(this.stillSum, gyro);
      this.stillSamples++;
      this.stillSeconds += dt;
      this.stationary = this.stillSeconds >= STILL_WINDOW_SECONDS * 0.5;
      if (this.stillSeconds >= STILL_WINDOW_SECONDS) {
        const mean = scale(this.stillSum, 1 / this.stillSamples);
        this.bias = this.biasValid ? add(this.bias, scale(sub(mean, this.bias), BIAS_BLEND)) : mean;
        this.biasValid = true;
        this.stillSum = [0, 0, 0];
        this.stillSamples = 0;
        this.stillSeconds = 0;
      }
    } else {
      this.stillSum = [0, 0, 0];
      this.stillSamples = 0;
      this.stillSeconds = 0;
      this.stationary = false;
    }
    this.lastOmega = corrected;

    // Mahony: integrate gyro, steering "up" toward the measured gravity.
    const up = this.upInSensor();
    let omega = corrected;
    if (accelUsable) {
      const measuredUp = scale(accel, 1 / accelNorm);
      const error = cross(measuredUp, up);
      this.integralError = add(this.integralError, scale(error, dt));
      omega = add(omega, add(scale(error, KP), scale(this.integralError, KI)));
    }
    const dq = qmultiply(this.q, [0, omega[0], omega[1], omega[2]]);
    this.q = qnormalize([
      this.q[0] + 0.5 * dq[0] * dt,
      this.q[1] + 0.5 * dq[1] * dt,
      this.q[2] + 0.5 * dq[2] * dt,
      this.q[3] + 0.5 * dq[3] * dt,
    ]);
    return true;
  }

  /** Makes the current heading straight ahead (pitch and roll stay gravity-referenced). */
  recenter() {
    this.headUpSign = this.upInSensor()[1] < 0 ? -1 : 1;
    const right = qrotate(this.q, [1, 0, 0]);
    const forward = cross(qrotate(this.q, [0, this.headUpSign, 0]), right);
    this.yawReference = Math.atan2(forward[1], forward[0]);
  }

  /** Head axes in the fusion world frame, extrapolated by predictSeconds. */
  headBasis(predictSeconds = 0) {
    let q = this.q;
    const w = this.lastOmega;
    const rate = length(w);
    const angle = rate * predictSeconds;
    if (predictSeconds > 0 && rate > 1e-9 && Number.isFinite(angle)) {
      const s = Math.sin(0.5 * angle) / rate;
      q = qnormalize(qmultiply(q, [Math.cos(0.5 * angle), w[0] * s, w[1] * s, w[2] * s]));
    }
    const r = qrotate(q, [1, 0, 0]);
    const u = qrotate(q, [0, this.headUpSign, 0]);
    const f = cross(u, r);
    const c = Math.cos(this.yawReference), sn = Math.sin(this.yawReference);
    const unyaw = (v) => [c * v[0] + sn * v[1], -sn * v[0] + c * v[1], v[2]];
    return { right: unyaw(r), up: unyaw(u), forward: unyaw(f) };
  }
}

// Fusion world (X fwd, Y left, Z up) -> three.js (X right, Y up, -Z fwd).
const toThree = (v) => [-v[1], v[2], -v[0]];

// ---------------------------------------------------------------------------
// WebHID device wrapper.

export class RokidGlasses extends EventTarget {
  constructor() {
    super();
    this.device = null;
    this.modelName = '';
    this.fusion = new RokidFusion();
    this.packets = 0;
    this.packetRate = 0;
    /** { brightness, volume, worn, proximityRaw, keysRaw, eventRaw } or null before data arrives. */
    this.status = null;
    /** Latest raw sensor values in the glasses' own axes: m/s^2, rad/s, magnetometer units. */
    this.accel = null;
    this.gyro = null;
    this.mag = null;
    this.lastSampleTime = 0; // performance.now() of the last fused sample
    this._lastAccel = null;
    this._rateWindowStart = 0;
    this._rateWindowCount = 0;
    this._pendingRecenter = false;
    this._onReport = (e) => this._handleReport(e);
    this._onDisconnect = (e) => { if (e.device === this.device) this._closed('disconnected'); };
  }

  static isSupported() {
    return typeof navigator !== 'undefined' && 'hid' in navigator;
  }

  static get filters() {
    return ROKID_MODELS.map((m) => ({ vendorId: ROKID_VENDOR_ID, productId: m.productId, usagePage: ROKID_USAGE_PAGE }));
  }

  get connected() {
    return !!(this.device && this.device.opened);
  }

  /** True when a valid orientation is available. */
  get tracking() {
    return this.connected && this.fusion.initialized;
  }

  /** Re-opens glasses this site was already given permission for. No prompt; needs no click. */
  async reconnect() {
    if (!RokidGlasses.isSupported()) return false;
    const devices = await navigator.hid.getDevices();
    const device = devices.find((d) => this._isSensorInterface(d));
    if (!device) return false;
    await this._open(device);
    return true;
  }

  /** Shows Chrome's chooser (must be called from a user gesture), then opens the glasses. */
  async connect() {
    if (!RokidGlasses.isSupported()) throw new Error('WebHID is not available. Use Chrome or Edge over https:// or http://localhost.');
    if (this.connected) return true;
    if (await this.reconnect()) return true;
    const devices = await navigator.hid.requestDevice({ filters: RokidGlasses.filters });
    const device = devices.find((d) => this._isSensorInterface(d)) || devices[0];
    if (!device) return false;
    await this._open(device);
    return true;
  }

  async disconnect() {
    const device = this.device;
    this._closed('closed');
    if (device && device.opened) await device.close();
  }

  recenter() {
    if (this.fusion.initialized) this.fusion.recenter();
    else this._pendingRecenter = true;
  }

  /**
   * Head orientation for rendering, in three.js axes, or null before the first sample.
   * predictSeconds: look-ahead to hide display latency (time since the last sample is added).
   */
  getPose(predictSeconds = 0) {
    if (!this.tracking) return null;
    const age = Math.min(0.05, Math.max(0, (performance.now() - this.lastSampleTime) / 1000));
    const b = this.fusion.headBasis(Math.min(0.1, Math.max(0, predictSeconds)) + age);
    return { right: toThree(b.right), up: toThree(b.up), forward: toThree(b.forward) };
  }

  /** Degrees: yaw > 0 right, pitch > 0 up, roll > 0 tilted right. */
  getYawPitchRoll(predictSeconds = 0) {
    const pose = this.getPose(predictSeconds);
    if (!pose) return null;
    const [fx, fy, fz] = pose.forward;
    const deg = 180 / Math.PI;
    const yaw = Math.atan2(fx, -fz) * deg;
    const pitch = Math.asin(Math.max(-1, Math.min(1, fy))) * deg;
    const roll = Math.atan2(-pose.right[1], pose.up[1]) * deg;
    return { yaw, pitch, roll };
  }

  _isSensorInterface(device) {
    return device.vendorId === ROKID_VENDOR_ID &&
      ROKID_MODELS.some((m) => m.productId === device.productId) &&
      device.collections.some((c) => c.usagePage === ROKID_USAGE_PAGE);
  }

  async _open(device) {
    if (!device.opened) await device.open();
    this.device = device;
    const model = ROKID_MODELS.find((m) => m.productId === device.productId);
    this.modelName = model ? model.name : device.productName;
    this.fusion.reset();
    this._lastAccel = null;
    this.status = null;
    this._pendingRecenter = true;
    device.addEventListener('inputreport', this._onReport);
    navigator.hid.addEventListener('disconnect', this._onDisconnect);
    this.dispatchEvent(new CustomEvent('connect', { detail: { modelName: this.modelName } }));
  }

  _closed(reason) {
    if (!this.device) return;
    this.device.removeEventListener('inputreport', this._onReport);
    navigator.hid.removeEventListener('disconnect', this._onDisconnect);
    this.device = null;
    this.dispatchEvent(new CustomEvent('disconnect', { detail: { reason } }));
  }

  // Device state carried in every combined packet (verified on a Max 2 by
  // pressing its buttons). Fires events on changes:
  //   'puton' / 'takeoff'        proximity sensor (glasses worn or not)
  //   'brightness' / 'volume'    detail.value 0-100, changed with the glasses' buttons
  //   'rawbutton'                detail.value: undecoded byte 58, changes with some buttons
  //   'status'                   detail: the full status object, on any change
  _updateStatus(next) {
    const prev = this.status;
    next.worn = next.proximityRaw === 0;
    this.status = next;
    if (!prev) {
      this.dispatchEvent(new CustomEvent('status', { detail: next }));
      return;
    }
    let changed = false;
    const fire = (name, value) => { changed = true; this.dispatchEvent(new CustomEvent(name, { detail: { value } })); };
    if (next.worn !== prev.worn) fire(next.worn ? 'puton' : 'takeoff', next.worn);
    if (next.brightness !== prev.brightness) fire('brightness', next.brightness);
    if (next.volume !== prev.volume) fire('volume', next.volume);
    if (next.eventRaw !== prev.eventRaw) fire('rawbutton', next.eventRaw);
    if (next.keysRaw !== prev.keysRaw) changed = true;
    if (changed) this.dispatchEvent(new CustomEvent('status', { detail: next }));
  }

  /** Diagnostics: what the device is actually sending. */
  get debugInfo() {
    return {
      rawReports: this.rawReports || 0,
      lastReportId: this.lastReportId,
      lastReportBytes: this.lastReportBytes,
      lastHead: this.lastHead || '',
      fused: this.packets,
      initialized: this.fusion.initialized,
      collections: this.device ? this.device.collections.map((c) => '0x' + c.usagePage.toString(16)).join(',') : '',
    };
  }

  _handleReport(event) {
    const dv = event.data;
    this.rawReports = (this.rawReports || 0) + 1;
    this.lastReportId = event.reportId;
    this.lastReportBytes = dv.byteLength;
    if (this.rawReports % 50 === 1) {
      const n = Math.min(12, dv.byteLength);
      this.lastHead = Array.from({ length: n }, (_, i) => dv.getUint8(i).toString(16).padStart(2, '0')).join(' ');
    }
    // The glasses use numbered reports whose ID is the packet type; WebHID
    // strips that byte. Offsets below are those of the raw packet (type at 0).
    let type, base;
    if (event.reportId !== 0) { type = event.reportId; base = -1; }
    else { if (dv.byteLength < 1) return; type = dv.getUint8(0); base = 0; }

    const vec = (offset) => [
      dv.getFloat32(base + offset, true),
      dv.getFloat32(base + offset + 4, true),
      dv.getFloat32(base + offset + 8, true),
    ];

    let accel, gyro, timestamp;
    if (type === PKT_COMBINED) {
      if (dv.byteLength < base + 33) return;
      timestamp = Number(dv.getBigUint64(base + 1, true));
      accel = vec(9);
      gyro = vec(21);
      this._lastAccel = accel;
      if (dv.byteLength >= base + 61) {
        this.mag = vec(33);
        this._updateStatus({
          keysRaw: dv.getUint8(base + 45),
          proximityRaw: dv.getUint8(base + 46),
          eventRaw: dv.getUint8(base + 58),
          brightness: dv.getUint8(base + 59),
          volume: dv.getUint8(base + 60),
        });
      }
    } else if (type === PKT_SENSOR) {
      if (dv.byteLength < base + 33) return;
      const sensor = dv.getUint8(base + 1);
      if (sensor === SENSOR_ACCEL) { this._lastAccel = vec(21); return; }
      if (sensor !== SENSOR_GYRO || !this._lastAccel) return;
      timestamp = Number(dv.getBigUint64(base + 9, true));
      gyro = vec(21);
      accel = this._lastAccel;
    } else {
      return;
    }

    this.accel = accel;
    this.gyro = gyro;
    if (!this.fusion.update(accel, gyro, timestamp)) return;
    this.packets++;
    const now = performance.now();
    this.lastSampleTime = now;
    if (this._pendingRecenter && this.fusion.initialized) {
      this._pendingRecenter = false;
      this.fusion.recenter();
    }
    if (now - this._rateWindowStart >= 1000) {
      this.packetRate = this._rateWindowCount * 1000 / Math.max(1, now - this._rateWindowStart);
      this._rateWindowStart = now;
      this._rateWindowCount = 0;
    }
    this._rateWindowCount++;
  }
}
