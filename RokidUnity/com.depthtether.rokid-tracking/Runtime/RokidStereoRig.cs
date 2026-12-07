using UnityEngine;

namespace DepthTether.Rokid
{
    public enum RokidDisplayMode
    {
        /// <summary>Full SBS when the window is at least 3x wider than tall (3840x1080), else mono.</summary>
        Auto,
        /// <summary>One camera, full window (2D mode, 1920x1080).</summary>
        Mono,
        /// <summary>Two eyes squeezed into 1920x1080; the glasses stretch each half back.</summary>
        HalfSideBySide,
        /// <summary>Two full-resolution eyes side by side (3840x1080).</summary>
        FullSideBySide,
    }

    /// <summary>
    /// Side-by-side stereo camera rig for Rokid glasses. Put this on the same
    /// object as <see cref="RokidHeadTracker"/>; it creates (or uses) a left and
    /// a right camera as children, offset by half the IPD each.
    /// </summary>
    [ExecuteAlways]
    [DisallowMultipleComponent]
    [AddComponentMenu("Rokid/Rokid Stereo Rig")]
    public class RokidStereoRig : MonoBehaviour
    {
        [Tooltip("How the frame is laid out. Must match the mode the glasses are in.")]
        public RokidDisplayMode displayMode = RokidDisplayMode.Auto;

        [Tooltip("Distance between the eyes in metres.")]
        [Range(0.05f, 0.08f)] public float ipd = 0.063f;

        [Tooltip("Optical focal length of one eye in pixels (depthtether.ini [calibration] focal_px). " +
                 "2360 = about 44 deg horizontal / 26 deg vertical. Sets the field of view so virtual objects keep their real size.")]
        [Range(900f, 6000f)] public float focalPixels = 2360f;

        [Tooltip("Height of one eye image in pixels on the glasses (1080 for Max / Max 2).")]
        public float eyeHeightPixels = 1080f;

        public float nearClip = 0.05f;
        public float farClip = 1000f;

        [Tooltip("Black is transparent on the see-through glasses.")]
        public Color backgroundColor = Color.black;

        public Camera leftEye;
        public Camera rightEye;

        public RokidDisplayMode ActiveMode { get; private set; }

        void OnEnable()
        {
            EnsureCameras();
            Apply();
        }

        void OnValidate()
        {
            if (isActiveAndEnabled) Apply();
        }

        void LateUpdate() => Apply();

        /// <summary>Vertical field of view (degrees) that matches the optics.</summary>
        public float VerticalFov => 2f * Mathf.Atan(eyeHeightPixels * 0.5f / Mathf.Max(1f, focalPixels)) * Mathf.Rad2Deg;

        public void EnsureCameras()
        {
            if (leftEye == null) leftEye = FindOrCreateEye("Left Eye");
            if (rightEye == null) rightEye = FindOrCreateEye("Right Eye");
        }

        Camera FindOrCreateEye(string name)
        {
            var child = transform.Find(name);
            if (child == null)
            {
                var go = new GameObject(name);
                go.transform.SetParent(transform, false);
                child = go.transform;
            }
            var cam = child.GetComponent<Camera>();
            if (cam == null) cam = child.gameObject.AddComponent<Camera>();
            return cam;
        }

        RokidDisplayMode Resolve()
        {
            if (displayMode != RokidDisplayMode.Auto) return displayMode;
            return Screen.width >= 3 * Screen.height ? RokidDisplayMode.FullSideBySide : RokidDisplayMode.Mono;
        }

        public void Apply()
        {
            if (leftEye == null || rightEye == null) return;
            ActiveMode = Resolve();
            bool stereo = ActiveMode != RokidDisplayMode.Mono;
            float fov = VerticalFov;

            Setup(leftEye, stereo ? -ipd * 0.5f : 0f, stereo ? new Rect(0f, 0f, 0.5f, 1f) : new Rect(0f, 0f, 1f, 1f), fov);
            rightEye.enabled = stereo;
            if (stereo) Setup(rightEye, ipd * 0.5f, new Rect(0.5f, 0f, 0.5f, 1f), fov);

            // Half SBS: each eye renders into a half-width viewport but is shown
            // stretched to full width, so render it with the full-frame aspect.
            if (ActiveMode == RokidDisplayMode.HalfSideBySide && Screen.height > 0)
            {
                float aspect = (float)Screen.width / Screen.height;
                leftEye.aspect = aspect;
                rightEye.aspect = aspect;
            }
            else
            {
                leftEye.ResetAspect();
                rightEye.ResetAspect();
            }
        }

        void Setup(Camera cam, float x, Rect rect, float fov)
        {
            cam.enabled = true;
            cam.transform.localPosition = new Vector3(x, 0f, 0f);
            cam.transform.localRotation = Quaternion.identity;
            cam.rect = rect;
            cam.fieldOfView = fov;
            cam.nearClipPlane = nearClip;
            cam.farClipPlane = farClip;
            cam.clearFlags = CameraClearFlags.SolidColor;
            cam.backgroundColor = backgroundColor;
            cam.stereoTargetEye = StereoTargetEyeMask.None;
        }
    }
}
