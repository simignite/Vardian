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

#define ROKIDTRACKING_API_VERSION 1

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
