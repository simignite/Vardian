using System;
using System.Text;
using UnityEngine;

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
        [Range(0f, 100f)] public float predictionMs = 20f;

        [Tooltip("Start the sensor stream automatically in OnEnable.")]
        public bool autoStart = true;

        [Tooltip("Recenter (make the current heading straight ahead) once tracking starts.")]
        public bool recenterOnStart = true;

        [Tooltip("Key that recenters the view (legacy Input Manager only). None disables.")]
        public KeyCode recenterKey = KeyCode.R;

        [Tooltip("Apply rotation in local space (relative to the parent) instead of world space.")]
        public bool useLocalRotation = true;

        /// <summary>True when the glasses are streaming and the last pose was valid.</summary>
        public bool IsTracking { get; private set; }

        /// <summary>Model name reported by the glasses, e.g. "Rokid Max 2".</summary>
        public string ModelName { get; private set; } = "";

        /// <summary>Last applied head rotation.</summary>
        public Quaternion HeadRotation { get; private set; } = Quaternion.identity;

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

#if ENABLE_LEGACY_INPUT_MANAGER
            if (recenterKey != KeyCode.None && Input.GetKeyDown(recenterKey))
                Recenter();
#endif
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
