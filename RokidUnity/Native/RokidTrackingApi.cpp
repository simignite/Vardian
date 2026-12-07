#include "RokidTrackingApi.h"

#include <Windows.h>

#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "Rokid.h"
#include "helpers.h"
#include "easylogging++.h"

INITIALIZE_EASYLOGGINGPP

namespace
{
std::mutex g_mutex;
// Deliberately never deleted: destroying it during DLL unload would join
// the sensor thread under the loader lock. Hosts call Stop() instead.
Rokid* g_device = nullptr;

constexpr double kDegreesPerRadian = 57.29577951308232;

void configure_logging_once()
{
    static bool configured = false;
    if (configured) {
        return;
    }
    configured = true;

    wchar_t temp[MAX_PATH]{};
    const DWORD length = GetTempPathW(MAX_PATH, temp);
    const std::wstring path = std::wstring(temp, length) + L"RokidTracking.log";

    el::Configurations config;
    config.setToDefault();
    config.set(el::Level::Global, el::ConfigurationType::Format, "%datetime %level >> %msg");
    config.set(el::Level::Global, el::ConfigurationType::ToFile, "true");
    config.set(el::Level::Global, el::ConfigurationType::ToStandardOutput, "false");
    config.set(el::Level::Global, el::ConfigurationType::Filename, ws2s(path));
    config.set(el::Level::Global, el::ConfigurationType::MaxLogFileSize, "1048576");
    el::Loggers::reconfigureLogger("default", config);
}

Rokid& device()
{
    if (g_device == nullptr) {
        g_device = new Rokid();
    }
    return *g_device;
}

// Fusion world (right-handed, Z up, +X forward at recenter, +Y left) to
// Unity (left-handed, +X right, +Y up, +Z forward).
void to_unity(const RokidFusion::Vec3& v, float* out) noexcept
{
    out[0] = static_cast<float>(-v.y);
    out[1] = static_cast<float>(v.z);
    out[2] = static_cast<float>(v.x);
}

bool head_pose(float prediction_seconds, float* forward3, float* up3, float* right3)
{
    if (g_device == nullptr || !g_device->is_running()) {
        return false;
    }
    if (!std::isfinite(prediction_seconds) || prediction_seconds < 0.0f) {
        prediction_seconds = 0.0f;
    }
    if (prediction_seconds > 0.1f) {
        prediction_seconds = 0.1f;
    }
    RokidFusion::Vec3 right, up, forward;
    if (!g_device->get_head_basis(prediction_seconds, right, up, forward)) {
        return false;
    }
    to_unity(forward, forward3);
    to_unity(up, up3);
    if (right3 != nullptr) {
        to_unity(right, right3);
    }
    return true;
}
}

ROKIDTRACKING_API int RokidTracking_GetApiVersion(void)
{
    return ROKIDTRACKING_API_VERSION;
}

ROKIDTRACKING_API int RokidTracking_Start(void)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    configure_logging_once();
    Rokid& rokid = device();
    rokid.set_use_fusion(true);
    const bool ok = rokid.start();
    LOG(INFO) << "RokidTracking_Start: " << (ok ? "running" : "no supported glasses found");
    return ok ? 1 : 0;
}

ROKIDTRACKING_API void RokidTracking_Stop(void)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_device != nullptr) {
        g_device->stop();
        LOG(INFO) << "RokidTracking_Stop";
    }
}

ROKIDTRACKING_API int RokidTracking_IsRunning(void)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return (g_device != nullptr && g_device->is_running()) ? 1 : 0;
}

ROKIDTRACKING_API int RokidTracking_GetHeadPose(float predictionSeconds, float* forward3, float* up3)
{
    if (forward3 == nullptr || up3 == nullptr) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    return head_pose(predictionSeconds, forward3, up3, nullptr) ? 1 : 0;
}

ROKIDTRACKING_API int RokidTracking_GetYawPitchRoll(float predictionSeconds, float* yawPitchRoll3)
{
    if (yawPitchRoll3 == nullptr) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    float f[3], u[3], r[3];
    if (!head_pose(predictionSeconds, f, u, r)) {
        return 0;
    }
    const double horizontal = std::sqrt(static_cast<double>(f[0]) * f[0] + static_cast<double>(f[2]) * f[2]);
    yawPitchRoll3[0] = static_cast<float>(std::atan2(f[0], f[2]) * kDegreesPerRadian);
    yawPitchRoll3[1] = static_cast<float>(std::atan2(f[1], horizontal) * kDegreesPerRadian);
    yawPitchRoll3[2] = static_cast<float>(std::atan2(-r[1], u[1]) * kDegreesPerRadian);
    return 1;
}

ROKIDTRACKING_API void RokidTracking_Recenter(void)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_device != nullptr) {
        g_device->recenter();
    }
}

namespace
{
int copy_utf8(const std::wstring& text, char* buffer, int bufferSize)
{
    if (buffer == nullptr || bufferSize <= 0) {
        return 0;
    }
    buffer[0] = '\0';
    if (text.empty()) {
        return 0;
    }
    const int needed = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 0 || needed > bufferSize) {
        return 0;
    }
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, buffer, bufferSize, nullptr, nullptr);
    return needed - 1;
}

void store3(const RokidFusion::Vec3& v, float* out) noexcept
{
    if (out != nullptr) {
        out[0] = static_cast<float>(v.x);
        out[1] = static_cast<float>(v.y);
        out[2] = static_cast<float>(v.z);
    }
}
}

ROKIDTRACKING_API int RokidTracking_GetModelName(char* buffer, int bufferSize)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_device == nullptr || g_device->model() == nullptr) {
        return copy_utf8(L"", buffer, bufferSize);
    }
    return copy_utf8(g_device->model()->name, buffer, bufferSize);
}

ROKIDTRACKING_API int RokidTracking_GetSerialNumber(char* buffer, int bufferSize)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_device == nullptr || g_device->model() == nullptr) {
        return copy_utf8(L"", buffer, bufferSize);
    }
    return copy_utf8(g_device->serial(), buffer, bufferSize);
}

ROKIDTRACKING_API int RokidTracking_GetStatus(RokidTrackingStatus* status)
{
    if (status == nullptr) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    RokidStatus s;
    const bool ok = g_device != nullptr && g_device->is_running() && g_device->get_status(s);
    *status = {};
    status->brightness = s.brightness;
    status->volume = s.volume;
    status->proximityRaw = s.proximity_raw;
    status->worn = s.proximity_raw < 0 ? -1 : (s.proximity_raw == 0 ? 1 : 0);
    status->keysRaw = s.keys_raw;
    status->eventRaw = s.event_raw;
    status->gyroCalibrated = s.gyro_calibrated ? 1 : 0;
    status->stationary = s.stationary ? 1 : 0;
    status->sampleRate = ok ? static_cast<float>(s.sample_rate) : 0.0f;
    status->packets = s.packets;
    status->timestampNs = s.timestamp_ns;
    return ok ? 1 : 0;
}

ROKIDTRACKING_API int RokidTracking_GetRawImu(float* accel3, float* gyro3, float* mag3)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    RokidStatus s;
    if (g_device == nullptr || !g_device->is_running() || !g_device->get_status(s)) {
        return 0;
    }
    store3(s.accel, accel3);
    store3(s.gyro, gyro3);
    store3(s.mag, mag3);
    return 1;
}

ROKIDTRACKING_API int RokidTracking_GetDisplayRect(int* xywh4)
{
    if (xywh4 == nullptr) {
        return 0;
    }
    UINT pathCount = 0;
    UINT modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) {
        return 0;
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS) {
        return 0;
    }

    for (UINT i = 0; i < pathCount; i++) {
        DISPLAYCONFIG_TARGET_DEVICE_NAME target = {};
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target.header.size = sizeof(target);
        target.header.adapterId = paths[i].targetInfo.adapterId;
        target.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS ||
            !Rokid::is_rokid_monitor_name(target.monitorFriendlyDeviceName)) {
            continue;
        }
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source = {};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = paths[i].sourceInfo.adapterId;
        source.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) {
            continue;
        }
        DEVMODEW mode = {};
        mode.dmSize = sizeof(mode);
        if (!EnumDisplaySettingsW(source.viewGdiDeviceName, ENUM_CURRENT_SETTINGS, &mode)) {
            continue;
        }
        xywh4[0] = mode.dmPosition.x;
        xywh4[1] = mode.dmPosition.y;
        xywh4[2] = static_cast<int>(mode.dmPelsWidth);
        xywh4[3] = static_cast<int>(mode.dmPelsHeight);
        return 1;
    }
    return 0;
}
