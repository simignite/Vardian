#pragma once

// C API of RokidTracking.dll: 3DoF head tracking for Rokid Max / Max 2
// glasses on Windows, for Unity (or any other host) via P/Invoke.
//
// Coordinates are returned in Unity's convention: left-handed, +X right,
// +Y up, +Z forward. Forward is +Z right after Start() and after Recenter().
// All functions are safe to call from one thread (Unity's main thread);
// sensor reading runs on an internal thread.

#ifdef ROKIDTRACKING_EXPORTS
#define ROKIDTRACKING_API extern "C" __declspec(dllexport)
#else
#define ROKIDTRACKING_API extern "C" __declspec(dllimport)
#endif

#define ROKIDTRACKING_API_VERSION 2

// Device state from the sensor stream (API version 2). Layout is fixed:
// nine 32-bit ints, one float, two 64-bit unsigned ints (56 bytes).
typedef struct RokidTrackingStatus
{
    int brightness;      // display brightness 0-100 as set with the glasses' buttons, -1 unknown
    int volume;          // speaker volume 0-100 as set with the glasses' buttons, -1 unknown
    int worn;            // 1 = on someone's face (proximity sensor covered), 0 = not worn, -1 unknown
    int proximityRaw;    // raw proximity byte (0 = covered)
    int keysRaw;         // raw "keys" byte 45 (stays 0 on the Max 2)
    int eventRaw;        // raw byte 58: changes with some button presses; meaning not decoded
    int gyroCalibrated;  // 1 once the gyro bias has been measured (hold still ~1 s)
    int stationary;      // 1 while the head is still
    int reserved;
    float sampleRate;    // sensor packets per second (about 440 on the Max 2), 0 if stalled
    unsigned long long packets;     // packets received since Start
    unsigned long long timestampNs; // device clock of the latest sample
} RokidTrackingStatus;

// Returns ROKIDTRACKING_API_VERSION.
ROKIDTRACKING_API int RokidTracking_GetApiVersion(void);

// Finds the glasses and starts reading the IMU. Returns 1 on success,
// 0 if no supported glasses are connected. Calling it again restarts.
ROKIDTRACKING_API int RokidTracking_Start(void);

// Stops reading and closes the device. Call before unloading.
ROKIDTRACKING_API void RokidTracking_Stop(void);

// 1 while the sensor thread is running (the glasses are connected).
ROKIDTRACKING_API int RokidTracking_IsRunning(void);

// Head orientation as forward and up unit vectors (3 floats each), Unity
// convention, extrapolated predictionSeconds ahead (0 = latest sample).
// Use Quaternion.LookRotation(forward, up). Returns 0 until the fusion has
// a pose (a few milliseconds after Start), 1 otherwise.
ROKIDTRACKING_API int RokidTracking_GetHeadPose(float predictionSeconds, float* forward3, float* up3);

// Same pose as yaw, pitch and roll in degrees: yaw > 0 = turned right,
// pitch > 0 = looking up, roll > 0 = head tilted to the right.
ROKIDTRACKING_API int RokidTracking_GetYawPitchRoll(float predictionSeconds, float* yawPitchRoll3);

// Makes the current heading "forward" (pitch and roll stay absolute).
ROKIDTRACKING_API void RokidTracking_Recenter(void);

// Model name ("Rokid Max", "Rokid Max 2") as UTF-8. Returns the length, or
// 0 if no device is open.
ROKIDTRACKING_API int RokidTracking_GetModelName(char* buffer, int bufferSize);

// Desktop rectangle of the glasses' display (x, y, width, height in
// physical pixels). Returns 1 if the display was found.
ROKIDTRACKING_API int RokidTracking_GetDisplayRect(int* xywh4);

// --- API version 2 --------------------------------------------------------

// Fills *status. Returns 1 once sensor data has arrived, 0 otherwise.
// Brightness and volume are read-only here: the glasses report them, but
// changing them needs USB commands Windows' HID driver cannot send.
ROKIDTRACKING_API int RokidTracking_GetStatus(RokidTrackingStatus* status);

// Latest raw sensor values in the glasses' own sensor axes (not Unity's):
// accelerometer m/s^2, gyroscope rad/s (bias not removed), magnetometer.
// Any pointer may be null. Returns 1 once sensor data has arrived.
ROKIDTRACKING_API int RokidTracking_GetRawImu(float* accel3, float* gyro3, float* mag3);

// USB serial number as UTF-8. Returns the length, or 0 if no device is open.
ROKIDTRACKING_API int RokidTracking_GetSerialNumber(char* buffer, int bufferSize);
