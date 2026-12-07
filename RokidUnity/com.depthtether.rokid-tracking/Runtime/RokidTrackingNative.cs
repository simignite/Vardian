using System.Runtime.InteropServices;
using System.Text;

namespace DepthTether.Rokid
{
    /// <summary>
    /// Raw bindings to RokidTracking.dll (Plugins/x86_64). Prefer <see cref="RokidHeadTracker"/>.
    /// All vectors are already in Unity's left-handed frame (+X right, +Y up, +Z forward).
    /// </summary>
    /// <summary>Device state reported in the glasses' sensor stream (mirrors RokidTrackingStatus in C).</summary>
    [StructLayout(LayoutKind.Sequential)]
    public struct RokidTrackingStatus
    {
        /// <summary>Display brightness 0-100 as set with the glasses' buttons; -1 unknown.</summary>
        public int brightness;
        /// <summary>Speaker volume 0-100 as set with the glasses' buttons; -1 unknown.</summary>
        public int volume;
        /// <summary>1 = worn (proximity sensor covered), 0 = not worn, -1 unknown.</summary>
        public int worn;
        public int proximityRaw;
        /// <summary>Raw "keys" byte (stays 0 on the Max 2).</summary>
        public int keysRaw;
        /// <summary>Raw byte that changes with some button presses; meaning not decoded yet.</summary>
        public int eventRaw;
        public int gyroCalibrated;
        public int stationary;
        public int reserved;
        /// <summary>Sensor packets per second (about 440 on the Max 2); 0 if the stream stalled.</summary>
        public float sampleRate;
        public ulong packets;
        public ulong timestampNs;
    }

    public static class RokidTrackingNative
    {
        const string Dll = "RokidTracking";

        public const int ExpectedApiVersion = 2;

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

        /// <summary>Brightness, volume, worn state, sample rate, calibration state. Returns 1 once data arrived.</summary>
        [DllImport(Dll)] public static extern int RokidTracking_GetStatus(out RokidTrackingStatus status);

        /// <summary>Raw accelerometer (m/s^2), gyro (rad/s) and magnetometer in the glasses' sensor axes.</summary>
        [DllImport(Dll)]
        public static extern int RokidTracking_GetRawImu([Out] float[] accel3, [Out] float[] gyro3, [Out] float[] mag3);

        [DllImport(Dll)] public static extern int RokidTracking_GetSerialNumber(StringBuilder buffer, int bufferSize);
    }
}
