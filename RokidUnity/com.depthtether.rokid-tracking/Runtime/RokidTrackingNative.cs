using System.Runtime.InteropServices;
using System.Text;

namespace DepthTether.Rokid
{
    /// <summary>
    /// Raw bindings to RokidTracking.dll (Plugins/x86_64). Prefer <see cref="RokidHeadTracker"/>.
    /// All vectors are already in Unity's left-handed frame (+X right, +Y up, +Z forward).
    /// </summary>
    public static class RokidTrackingNative
    {
        const string Dll = "RokidTracking";

        public const int ExpectedApiVersion = 1;

        [DllImport(Dll)] public static extern int RokidTracking_GetApiVersion();

        /// <summary>Opens the glasses' sensor interface and starts fusion. Returns 1 on success.</summary>
        [DllImport(Dll)] public static extern int RokidTracking_Start();

        [DllImport(Dll)] public static extern void RokidTracking_Stop();

        [DllImport(Dll)] public static extern int RokidTracking_IsRunning();

        /// <summary>Head forward and up vectors; use Quaternion.LookRotation(forward, up). Returns 1 when valid.</summary>
        [DllImport(Dll)]
        public static extern int RokidTracking_GetHeadPose(float predictionSeconds,
            [Out] float[] forward3, [Out] float[] up3);

        /// <summary>Degrees: yaw &gt; 0 right, pitch &gt; 0 up, roll &gt; 0 tilted right.</summary>
        [DllImport(Dll)]
        public static extern int RokidTracking_GetYawPitchRoll(float predictionSeconds, [Out] float[] yawPitchRoll3);

        /// <summary>Makes the current heading "straight ahead" (yaw = 0). Pitch and roll stay gravity-referenced.</summary>
        [DllImport(Dll)] public static extern void RokidTracking_Recenter();

        [DllImport(Dll)] public static extern int RokidTracking_GetModelName(StringBuilder buffer, int bufferSize);

        /// <summary>Desktop rectangle (x, y, width, height) of the glasses' display. Returns 1 when found.</summary>
        [DllImport(Dll)] public static extern int RokidTracking_GetDisplayRect([Out] int[] xywh4);
    }
}
