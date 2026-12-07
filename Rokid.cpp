#include "Rokid.h"
#include <SetupAPI.h>
extern "C" {
#include <hidsdi.h>
}
#include "helpers.h"
#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <format>
#include <iterator>
#include "easylogging++.h"

namespace
{
constexpr uint16_t ROKID_VID = 0x04D2;
// Rokid's IMU interface is a vendor-defined HID collection.
constexpr USHORT ROKID_IMU_USAGE_PAGE = 0xFF00;

// Packet types sent on the IMU interface.
constexpr uint8_t ROKID_PKT_SENSOR = 4;    // old-style, one sensor per packet
constexpr uint8_t ROKID_PKT_COMBINED = 17; // accel + gyro + mag in one packet
constexpr uint8_t ROKID_SENSOR_ACCEL = 1;
constexpr uint8_t ROKID_SENSOR_GYRO = 2;
constexpr uint8_t ROKID_SENSOR_MAG = 3;

const RokidModel kRokidModels[] = {
	{ 0x162F, L"Rokid Max",   L"Rokid Max",   +1 },
	// Max 2: left/right confirmed reversed relative to the original Max.
	{ 0x2002, L"Rokid Max 2", L"Rokid Max 2", -1 },
};

const RokidModel* find_model(uint16_t pid) noexcept
{
	for (const auto& model : kRokidModels) {
		if (model.pid == pid) {
			return &model;
		}
	}
	return nullptr;
}

std::wstring lower(std::wstring s)
{
	std::transform(s.begin(), s.end(), s.begin(),
		[](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
	return s;
}

struct FoundDevice
{
	std::wstring path;
	const RokidModel* model = nullptr;
};

// Enumerates HID interfaces and returns the IMU interface of the first
// supported Rokid glasses.
bool find_rokid_imu_interface(FoundDevice& found)
{
	GUID hid_guid{};
	HidD_GetHidGuid(&hid_guid);

	HDEVINFO dev_info = SetupDiGetClassDevs(&hid_guid, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
	if (dev_info == INVALID_HANDLE_VALUE) {
		LOG(ERROR) << "SetupDiGetClassDevs failed: " << getErrorCodeDescription(GetLastError());
		return false;
	}

	bool result = false;
	for (DWORD index = 0; !result; ++index) {
		SP_DEVICE_INTERFACE_DATA if_data{};
		if_data.cbSize = sizeof(if_data);
		if (!SetupDiEnumDeviceInterfaces(dev_info, NULL, &hid_guid, index, &if_data)) {
			break;
		}

		DWORD size = 0;
		SetupDiGetDeviceInterfaceDetail(dev_info, &if_data, NULL, 0, &size, NULL);
		if (size == 0) {
			continue;
		}
		std::vector<BYTE> buffer(size);
		auto* detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA>(buffer.data());
		detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA);
		if (!SetupDiGetDeviceInterfaceDetail(dev_info, &if_data, detail, size, NULL, NULL)) {
			continue;
		}

		const std::wstring path = detail->DevicePath;
		const std::wstring lpath = lower(path);
		if (lpath.find(std::format(L"vid_{:04x}", ROKID_VID)) == std::wstring::npos) {
			continue;
		}

		const size_t pid_pos = lpath.find(L"pid_");
		if (pid_pos == std::wstring::npos) {
			continue;
		}
		const uint16_t pid = static_cast<uint16_t>(std::wcstoul(lpath.c_str() + pid_pos + 4, nullptr, 16));
		const RokidModel* model = find_model(pid);
		LOG(INFO) << std::format("Rokid HID interface (PID {:04X}, {}): {}", pid,
			model ? ws2s(model->name) : std::string("unknown model"), ws2s(path));
		if (model == nullptr) {
			continue;
		}

		// Only the vendor-defined collection carries IMU data.
		HANDLE probe = CreateFile(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
			NULL, OPEN_EXISTING, 0, NULL);
		if (probe == INVALID_HANDLE_VALUE) {
			continue;
		}
		PHIDP_PREPARSED_DATA preparsed = nullptr;
		HIDP_CAPS caps{};
		bool is_imu = false;
		if (HidD_GetPreparsedData(probe, &preparsed)) {
			if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
				is_imu = caps.UsagePage == ROKID_IMU_USAGE_PAGE;
			}
			HidD_FreePreparsedData(preparsed);
		}
		CloseHandle(probe);

		if (is_imu) {
			found.path = path;
			found.model = model;
			result = true;
		}
	}

	SetupDiDestroyDeviceInfoList(dev_info);
	return result;
}
}

Rokid::Rokid() noexcept :
	cummulated_gyro_x(0),
	cummulated_gyro_y(0),
	cummulated_gyro_z(0),
	_last_sensor_timestamp(0),
	_stop(false),
	_stopped(true)
{
}

Rokid::~Rokid() {
	stop();
}

#if defined(__GNUC__)
#define ROKID_PACKED __attribute__((packed))
#else
#define ROKID_PACKED
#endif /* __GNUC__ */

#if defined(_MSC_VER)
#pragma pack(push, 1)
#endif

struct rokid_usb_packed_vec
{
	float x;
	float y;
	float z;
} ROKID_PACKED;

// Combined packet. Verified on Rokid Max 2 (firmware 2024): ~440 Hz,
// timestamp in ns, accel in m/s^2, gyro in rad/s, magnetometer in uT.
struct rokid_usb_pkt_combined
{
	uint8_t packet_type;
	uint64_t timestamp;
	struct rokid_usb_packed_vec accel;
	struct rokid_usb_packed_vec gyro;
	struct rokid_usb_packed_vec magnetometer;
	uint8_t keys_pressed;
	uint8_t proxy_sensor;
	uint8_t _unknown_0;
	uint64_t vsync_timestamp;
	uint8_t _unknown_1[3];
	uint8_t display_brightness;
	uint8_t volume;
	uint8_t _unknown_2[3];
} ROKID_PACKED;

struct rokid_usb_pkt_sensor
{
	uint8_t packet_type;
	uint8_t sensor_type;
	uint32_t seq;
	uint8_t _unknown_0[3];
	uint64_t timestamp;
	uint8_t _unknown_1[4];
	struct rokid_usb_packed_vec vector;
	uint8_t _unknown_2[31];
} ROKID_PACKED;

#if defined(_MSC_VER)
#pragma pack(pop)
#endif

static_assert(sizeof(rokid_usb_pkt_combined) <= 0x40, "combined packet must fit in a HID report");
static_assert(sizeof(rokid_usb_pkt_sensor) <= 0x40, "sensor packet must fit in a HID report");

static RokidFusion::Vec3 to_vec(const rokid_usb_packed_vec& v) noexcept
{
	return { static_cast<double>(v.x), static_cast<double>(v.y), static_cast<double>(v.z) };
}

void
Rokid::rokid_fusion_parse_usb_packet(const std::vector<char>& usb_buffer) noexcept
{
	struct rokid_usb_packed_vec gyro_vect = {};
	uint64_t timestamp = 0;
	bool received = false;

	// Old-style packets deliver accel and gyro separately; keep the latest
	// accel so the fusion always gets a pair.
	static rokid_usb_packed_vec last_accel = { 0.0f, 0.0f, 0.0f };
	rokid_usb_packed_vec accel_vect = last_accel;

	switch (static_cast<uint8_t>(usb_buffer.at(0))) {
	case ROKID_PKT_SENSOR: {
		const auto* packet = reinterpret_cast<const rokid_usb_pkt_sensor*>(usb_buffer.data());
		if (packet->sensor_type == ROKID_SENSOR_ACCEL) {
			last_accel = packet->vector;
		}
		else if (packet->sensor_type == ROKID_SENSOR_MAG) {
			_status.mag = to_vec(packet->vector);
		}
		else if (packet->sensor_type == ROKID_SENSOR_GYRO) {
			gyro_vect = packet->vector;
			timestamp = packet->timestamp;
			received = true;
		}
		break;
	}
	case ROKID_PKT_COMBINED: {
		const auto* packet = reinterpret_cast<const rokid_usb_pkt_combined*>(usb_buffer.data());
		gyro_vect = packet->gyro;
		accel_vect = packet->accel;
		last_accel = accel_vect;
		timestamp = packet->timestamp;
		received = true;
		_status.valid = true;
		_status.brightness = packet->display_brightness;
		_status.volume = packet->volume;
		_status.proximity_raw = packet->proxy_sensor;
		_status.keys_raw = packet->keys_pressed;
		_status.event_raw = packet->_unknown_1[2];
		_status.mag = to_vec(packet->magnetometer);
		break;
	}
	default:
		break;
	}

	if (!received) {
		return;
	}
	++_packets;

	_fusion.update(to_vec(accel_vect), to_vec(gyro_vect), timestamp);

	_status.packets = _packets;
	_status.timestamp_ns = timestamp;
	_status.accel = to_vec(accel_vect);
	_status.gyro = to_vec(gyro_vect);
	const uint64_t now_ms = GetTickCount64();
	if (_rate_window_start == 0) {
		_rate_window_start = now_ms;
	}
	++_rate_window_packets;
	if (now_ms - _rate_window_start >= 1000) {
		_status.sample_rate = static_cast<double>(_rate_window_packets) * 1000.0 / static_cast<double>(now_ms - _rate_window_start);
		_rate_window_start = now_ms;
		_rate_window_packets = 0;
	}

	// Raw integration, kept for the "fusion=false" mode.
	if (_last_sensor_timestamp == 0 || timestamp <= _last_sensor_timestamp) {
		// Initialize after startup/reconnect, and safely recover if the
		// device timestamp restarts instead of producing a huge delta.
		_last_sensor_timestamp = timestamp;
	}
	else {
		const uint64_t time_diff = timestamp - _last_sensor_timestamp;
		_last_sensor_timestamp = timestamp;

		cummulated_gyro_x += static_cast<double>(gyro_vect.x) * static_cast<double>(time_diff);
		cummulated_gyro_y += static_cast<double>(gyro_vect.y) * static_cast<double>(time_diff);
		cummulated_gyro_z += static_cast<double>(gyro_vect.z) * static_cast<double>(time_diff);
	}
}

void
Rokid::rokid_usb_thread()
{
	_stopped = false;
	bool ok = true;
	std::vector<char> usb_buffer(ROKID_USB_BUFFER_LEN);
	uint64_t last_log = GetTickCount64();

	while (!_stop && ok) {
		DWORD read_length = 0;
		if (!ReadFile(_usb_dev, usb_buffer.data(), ROKID_USB_BUFFER_LEN, &read_length, NULL)) {
			const DWORD error = GetLastError();
			if (error != ERROR_OPERATION_ABORTED) {
				LOG(ERROR) << "Rokid HID read failed: " << getErrorCodeDescription(error);
			}
			ok = false;
			break;
		}

		if (read_length > 0) {
			std::lock_guard<std::mutex> lock(_mutex);
			rokid_fusion_parse_usb_packet(usb_buffer);
		}

#if defined(_DEBUG)
		if (GetTickCount64() - last_log >= 2000) {
			std::lock_guard<std::mutex> lock(_mutex);
			double yaw = 0, pitch = 0, roll = 0;
			_fusion.yaw_pitch_roll(yaw, pitch, roll);
			const auto bias = _fusion.gyro_bias();
			LOG(DEBUG) << std::format("Rokid 3DoF yaw/pitch/roll {:.1f}/{:.1f}/{:.1f} deg, bias {:.5f}/{:.5f}/{:.5f}, still {}, packets {}",
				yaw * 57.2958, pitch * 57.2958, roll * 57.2958, bias.x, bias.y, bias.z, _fusion.is_stationary(), _packets);
			last_log = GetTickCount64();
		}
#else
		(void)last_log;
#endif
	}

	if (ok) {
		LOG(INFO) << "Rokid USB thread exiting normally";
	}
	else if (!_stop) {
		LOG(ERROR) << "Rokid USB thread exiting on read error";
	}
	_stopped = true;
}

bool Rokid::is_rokid_monitor_name(const wchar_t* friendly_name) noexcept
{
	if (friendly_name == nullptr) {
		return false;
	}
	for (const auto& model : kRokidModels) {
		if (std::wcscmp(friendly_name, model.monitor_name) == 0) {
			return true;
		}
	}
	return false;
}

bool
Rokid::rokid_hmd_usb_init()
{
	_usb_dev = INVALID_HANDLE_VALUE;
	_writable = false;
	_model = nullptr;
	_serial.clear();

	FoundDevice found;
	if (!find_rokid_imu_interface(found)) {
		LOG(ERROR) << "Failed to find a supported Rokid glasses HID interface";
		return false;
	}

	// Read/write so output reports can be sent; fall back to read-only.
	_usb_dev = CreateFile(found.path.c_str(), GENERIC_READ | GENERIC_WRITE,
		FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	if (_usb_dev != INVALID_HANDLE_VALUE) {
		_writable = true;
	}
	else {
		_usb_dev = CreateFile(found.path.c_str(), GENERIC_READ,
			FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
	}

	if (_usb_dev == INVALID_HANDLE_VALUE) {
		LOG(ERROR) << "Failed to open Rokid HID: " << getErrorCodeDescription(GetLastError());
		return false;
	}

	_model = found.model;

	wchar_t text[128]{};
	if (HidD_GetSerialNumberString(_usb_dev, text, sizeof(text))) {
		_serial = text;
	}

	PHIDP_PREPARSED_DATA preparsed = nullptr;
	if (HidD_GetPreparsedData(_usb_dev, &preparsed)) {
		HIDP_CAPS caps{};
		if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
			_output_report_len = caps.OutputReportByteLength;
		}
		HidD_FreePreparsedData(preparsed);
	}

	LOG(INFO) << std::format("Opened {} (serial {}), {}, output report {} bytes",
		ws2s(_model->name), ws2s(_serial), _writable ? "read/write" : "read-only", _output_report_len);
	return true;
}

bool Rokid::start() {
	LOG(INFO) << "Starting Rokid driver instance";

	if (!_stopped) {
		stop();
	}

	if (!rokid_hmd_usb_init()) {
		return false;
	}

	{
		std::lock_guard<std::mutex> lock(_mutex);
		cummulated_gyro_x = 0.0;
		cummulated_gyro_y = 0.0;
		cummulated_gyro_z = 0.0;
		_last_sensor_timestamp = 0;
		_packets = 0;
		_fusion.reset();
		_status = {};
		_rate_window_start = 0;
		_rate_window_packets = 0;
	}
	_stop = false;
	_stopped = false;
	_usb_thread = std::thread(&Rokid::rokid_usb_thread, this);

	LOG(INFO) << "Started Rokid driver instance";
	return true;
}

bool Rokid::stop() {
	_stop = true;
	if (_usb_thread.joinable()) {
		// Unblock a pending synchronous ReadFile (e.g. glasses asleep).
		CancelSynchronousIo(_usb_thread.native_handle());
		_usb_thread.join();
	}
	_stopped = true;

	if (_usb_dev != INVALID_HANDLE_VALUE) {
		CloseHandle(_usb_dev);
		_usb_dev = INVALID_HANDLE_VALUE;
	}
	_writable = false;
	return true;
}

bool Rokid::is_running() noexcept {
	return !_stopped;
}

void Rokid::set_use_fusion(bool enabled) noexcept {
	std::lock_guard<std::mutex> lock(_mutex);
	_use_fusion = enabled;
	cummulated_gyro_x = cummulated_gyro_y = cummulated_gyro_z = 0.0;
	_fusion.take_view_delta();
}

void Rokid::get_gyro_angles_since_last_call(double& x, double& y, double& z) noexcept {
	std::lock_guard<std::mutex> lock(_mutex);
	const RokidFusion::ViewDelta fused = _fusion.take_view_delta();
	if (_use_fusion) {
		x = fused.x;
		y = fused.y;
		z = fused.z;
	}
	else {
		x = cummulated_gyro_x;
		y = cummulated_gyro_y;
		z = cummulated_gyro_z;
	}
	cummulated_gyro_x = 0;
	cummulated_gyro_y = 0;
	cummulated_gyro_z = 0;

	if (_model != nullptr) {
		y *= static_cast<double>(_model->yaw_sign);
	}
}

bool Rokid::get_orientation(double& yaw, double& pitch, double& roll) noexcept {
	std::lock_guard<std::mutex> lock(_mutex);
	if (!_fusion.initialized()) {
		return false;
	}
	_fusion.yaw_pitch_roll(yaw, pitch, roll);
	return true;
}

bool Rokid::get_status(RokidStatus& status) noexcept
{
	std::lock_guard<std::mutex> lock(_mutex);
	status = _status;
	status.gyro_calibrated = _fusion.gyro_bias_valid();
	status.stationary = _fusion.is_stationary();
	// A stalled stream (glasses unplugged or asleep) reports no rate.
	if (_rate_window_start != 0 && GetTickCount64() - _rate_window_start > 2000) {
		status.sample_rate = 0.0;
	}
	return status.packets > 0;
}

bool Rokid::get_head_basis(double predict_seconds, RokidFusion::Vec3& right,
	RokidFusion::Vec3& up, RokidFusion::Vec3& forward) noexcept {
	std::lock_guard<std::mutex> lock(_mutex);
	if (!_fusion.initialized()) {
		return false;
	}
	_fusion.head_basis(predict_seconds, right, up, forward);
	return true;
}

bool Rokid::get_orientation_predicted(double seconds, double& yaw, double& pitch, double& roll) noexcept {
	std::lock_guard<std::mutex> lock(_mutex);
	if (!_fusion.initialized()) {
		return false;
	}
	_fusion.yaw_pitch_roll(yaw, pitch, roll);
	double yaw_rate = 0.0, pitch_rate = 0.0;
	_fusion.angular_rates(yaw_rate, pitch_rate);
	yaw += yaw_rate * seconds;
	pitch += pitch_rate * seconds;
	return true;
}

bool Rokid::get_orientation_quat(RokidFusion::Quat& q) noexcept {
	std::lock_guard<std::mutex> lock(_mutex);
	if (!_fusion.initialized()) {
		return false;
	}
	q = _fusion.orientation();
	return true;
}

void Rokid::recenter() noexcept {
	std::lock_guard<std::mutex> lock(_mutex);
	_fusion.recenter();
	cummulated_gyro_x = cummulated_gyro_y = cummulated_gyro_z = 0.0;
}

bool Rokid::send_report(const std::vector<uint8_t>& report) noexcept {
	if (!_writable || _usb_dev == INVALID_HANDLE_VALUE || report.empty()) {
		return false;
	}
	std::vector<uint8_t> buffer(report);
	if (_output_report_len > buffer.size()) {
		buffer.resize(_output_report_len, 0);
	}

	std::lock_guard<std::mutex> lock(_write_mutex);
	DWORD written = 0;
	if (!WriteFile(_usb_dev, buffer.data(), static_cast<DWORD>(buffer.size()), &written, NULL)) {
		LOG(ERROR) << "Rokid HID write failed: " << getErrorCodeDescription(GetLastError());
		return false;
	}
	return written == buffer.size();
}
