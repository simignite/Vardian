using System;
using System.Text;
using UnityEngine;
using UnityEngine.Events;

namespace DepthTether.Rokid
{
    /// <summary>
    /// Rotates this transform with the wearer's head (3DoF, rotation only).
    /// Put it on the camera rig root (or a parent of the camera). The pose is
    /// applied just before rendering, so it is as fresh as possible.
    /// </summary>
    [DisallowMultipleComponent]
    [AddComponentMenu("Rokid/Rokid Head Tracker")]
    public class RokidHeadTracker : MonoBehaviour
    {
        [Tooltip("Look-ahead in milliseconds to hide sensor and display latency. 15-30 ms is typical; 0 disables.")]
        [Range(0f, 100f)] public float predictionMs = 30f;

        [Tooltip("Start the sensor stream automatically in OnEnable.")]
        public bool autoStart = true;

        [Tooltip("Recenter (make the current heading straight ahead) once tracking starts.")]
        public bool recenterOnStart = true;

        [Tooltip("Key that recenters the view (legacy Input Manager only). None disables.")]
        public KeyCode recenterKey = KeyCode.R;

        [Tooltip("Apply rotation in local space (relative to the parent) instead of world space.")]
        public bool useLocalRotation = true;

        [Tooltip("Recenter automatically whenever the glasses are put on (proximity sensor).")]
        public bool recenterWhenPutOn = false;

        [Serializable] public class IntEvent : UnityEvent<int> { }

        [Header("Glasses events")]
        [Tooltip("The glasses were put on (proximity sensor covered).")]
        public UnityEvent onPutOn = new UnityEvent();
        [Tooltip("The glasses were taken off.")]
        public UnityEvent onTakenOff = new UnityEvent();
        [Tooltip("Brightness changed with the glasses' buttons (0-100).")]
        public IntEvent onBrightnessChanged = new IntEvent();
        [Tooltip("Volume changed with the glasses' buttons (0-100).")]
        public IntEvent onVolumeChanged = new IntEvent();
        [Tooltip("The undecoded button/event byte changed (raw value). Useful for experimenting with the glasses' buttons.")]
        public IntEvent onRawButtonEvent = new IntEvent();

        /// <summary>Latest device state (brightness, volume, worn, sample rate...).</summary>
        public RokidTrackingStatus Status => _status;

        /// <summary>Display brightness 0-100 as set on the glasses, or -1 before data arrives.</summary>
        public int Brightness => _hasStatus ? _status.brightness : -1;

        /// <summary>Speaker volume 0-100 as set on the glasses, or -1 before data arrives.</summary>
        public int Volume => _hasStatus ? _status.volume : -1;

        /// <summary>True while the glasses are on someone's face.</summary>
        public bool IsWorn => _hasStatus && _status.worn == 1;

        /// <summary>USB serial number of the glasses.</summary>
        public string SerialNumber { get; private set; } = "";

        /// <summary>True when the glasses are streaming and the last pose was valid.</summary>
        public bool IsTracking { get; private set; }

        /// <summary>Model name reported by the glasses, e.g. "Rokid Max 2".</summary>
        public string ModelName { get; private set; } = "";

        /// <summary>Last applied head rotation.</summary>
        public Quaternion HeadRotation { get; private set; } = Quaternion.identity;

        RokidTrackingStatus _status;
        bool _hasStatus;
        readonly float[] _forward = new float[3];
        readonly float[] _up = new float[3];
        bool _started;
        bool _dllMissing;
        bool _pendingRecenter;
        float _nextRetry;

        void OnEnable()
        {
            Application.onBeforeRender += OnBeforeRender;
            if (autoStart) StartTracking();
        }

        void OnDisable()
        {
            Application.onBeforeRender -= OnBeforeRender;
            StopTracking();
        }

        void OnApplicationQuit() => StopTracking();

        /// <summary>Opens the glasses. Safe to call repeatedly.</summary>
        public bool StartTracking()
        {
            if (_started || _dllMissing) return _started;
            try
            {
                int api = RokidTrackingNative.RokidTracking_GetApiVersion();
                if (api != RokidTrackingNative.ExpectedApiVersion)
                    Debug.LogWarning($"[Rokid] RokidTracking.dll API version {api}, expected {RokidTrackingNative.ExpectedApiVersion}.");

                if (RokidTrackingNative.RokidTracking_Start() == 0)
                {
                    _nextRetry = Time.unscaledTime + 2f;
                    return false;
                }
                _started = true;
                _pendingRecenter = recenterOnStart;
                var sb = new StringBuilder(64);
                RokidTrackingNative.RokidTracking_GetModelName(sb, sb.Capacity);
                ModelName = sb.ToString();
                sb.Clear();
                RokidTrackingNative.RokidTracking_GetSerialNumber(sb, sb.Capacity);
                SerialNumber = sb.ToString();
                _hasStatus = false;
                Debug.Log($"[Rokid] Tracking started: {ModelName}");
                return true;
            }
            catch (DllNotFoundException)
            {
                _dllMissing = true;
                Debug.LogError("[Rokid] RokidTracking.dll not found. It must be in the package's Plugins/x86_64 folder and the build target must be Windows x86_64.");
            }
            catch (EntryPointNotFoundException e)
            {
                _dllMissing = true;
                Debug.LogError("[Rokid] RokidTracking.dll is out of date: " + e.Message);
            }
            return false;
        }

        public void StopTracking()
        {
            if (!_started) return;
            _started = false;
            IsTracking = false;
            try { RokidTrackingNative.RokidTracking_Stop(); } catch (Exception) { }
        }

        /// <summary>Makes the current heading straight ahead.</summary>
        public void Recenter()
        {
            if (!_started) return;
            RokidTrackingNative.RokidTracking_Recenter();
        }

        void Update()
        {
            // Retry while the glasses are unplugged.
            if (autoStart && !_started && !_dllMissing && Time.unscaledTime >= _nextRetry)
                StartTracking();

            if (_started) PollStatus();

#if ENABLE_LEGACY_INPUT_MANAGER
            if (recenterKey != KeyCode.None && Input.GetKeyDown(recenterKey))
                Recenter();
#endif
        }

        void PollStatus()
        {
            if (RokidTrackingNative.RokidTracking_GetStatus(out var s) == 0) return;
            var previous = _status;
            bool first = !_hasStatus;
            _status = s;
            _hasStatus = true;
            if (first) return; // report changes only, not the initial values

            if (s.worn != previous.worn)
            {
                if (s.worn == 1)
                {
                    if (recenterWhenPutOn) _pendingRecenter = true;
                    onPutOn.Invoke();
                }
                else if (s.worn == 0) onTakenOff.Invoke();
            }
            if (s.brightness != previous.brightness) onBrightnessChanged.Invoke(s.brightness);
            if (s.volume != previous.volume) onVolumeChanged.Invoke(s.volume);
            if (s.eventRaw != previous.eventRaw) onRawButtonEvent.Invoke(s.eventRaw);
        }

        /// <summary>Latest raw accelerometer (m/s^2), gyro (rad/s) and magnetometer, in the glasses' sensor axes.</summary>
        public bool TryGetRawImu(out Vector3 accel, out Vector3 gyro, out Vector3 mag)
        {
            accel = gyro = mag = Vector3.zero;
            if (!_started) return false;
            var a = new float[3]; var g = new float[3]; var m = new float[3];
            if (RokidTrackingNative.RokidTracking_GetRawImu(a, g, m) == 0) return false;
            accel = new Vector3(a[0], a[1], a[2]);
            gyro = new Vector3(g[0], g[1], g[2]);
            mag = new Vector3(m[0], m[1], m[2]);
            return true;
        }

        void OnBeforeRender()
        {
            if (!_started) return;

            float prediction = Mathf.Max(0f, predictionMs) * 0.001f;
            if (RokidTrackingNative.RokidTracking_GetHeadPose(prediction, _forward, _up) == 0)
            {
                IsTracking = false;
                return;
            }
            if (_pendingRecenter)
            {
                // Wait for the first valid sample, then zero the heading.
                _pendingRecenter = false;
                RokidTrackingNative.RokidTracking_Recenter();
                RokidTrackingNative.RokidTracking_GetHeadPose(prediction, _forward, _up);
            }

            var forward = new Vector3(_forward[0], _forward[1], _forward[2]);
            var up = new Vector3(_up[0], _up[1], _up[2]);
            if (forward.sqrMagnitude < 1e-6f || up.sqrMagnitude < 1e-6f) return;

            HeadRotation = Quaternion.LookRotation(forward, up);
            IsTracking = true;
            if (useLocalRotation) transform.localRotation = HeadRotation;
            else transform.rotation = HeadRotation;
        }
    }
}
