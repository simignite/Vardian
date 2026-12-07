#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <Windows.h>

#include "RokidFusion.h"

// Known Rokid glasses (USB vendor 0x04D2).
struct RokidModel
{
	uint16_t pid;
	const wchar_t* name;          // USB product name, for logging
	const wchar_t* monitor_name;  // EDID friendly name Windows reports
	// +1 if a head turn to the right gives the same gyro Y sign as on the
	// original Rokid Max; -1 if the IMU is mounted mirrored (Max 2).
	int yaw_sign;
};

// Latest device state reported in the sensor stream (no commands needed).
// Byte meanings verified on a Rokid Max 2 by pressing its buttons.
struct RokidStatus
{
	bool valid = false;          // a combined (type 17) packet has arrived
	int brightness = -1;         // display brightness 0-100 (set on the glasses)
	int volume = -1;             // speaker volume 0-100 (set on the glasses)
	int proximity_raw = -1;      // 0 = glasses worn (sensor covered), else not worn
	int keys_raw = 0;            // packet byte 45 ("keys"; stays 0 on the Max 2)
	int event_raw = 0;           // packet byte 58: changes with some button presses, not decoded
	double sample_rate = 0.0;    // sensor packets per second
	uint64_t packets = 0;
	uint64_t timestamp_ns = 0;   // device clock of the latest sample
	RokidFusion::Vec3 accel{};   // m/s^2, sensor axes
	RokidFusion::Vec3 gyro{};    // rad/s, sensor axes (raw, bias not removed)
	RokidFusion::Vec3 mag{};     // magnetometer, sensor axes
	bool gyro_calibrated = false;
	bool stationary = false;
};

class Rokid
{
	static const int ROKID_USB_BUFFER_LEN = 0x40;

	// cummulated raw gyro angles since last request (rad * ns)
	double cummulated_gyro_x;
	double cummulated_gyro_y;
	double cummulated_gyro_z;
	uint64_t _last_sensor_timestamp;

	RokidFusion _fusion;
	bool _use_fusion = true;
	uint64_t _packets = 0;
	RokidStatus _status;
	uint64_t _rate_window_start = 0;
	uint64_t _rate_window_packets = 0;

	std::mutex _mutex;
	std::mutex _write_mutex;

	void rokid_usb_thread();

	std::thread _usb_thread;

	bool rokid_hmd_usb_init();

	HANDLE _usb_dev = INVALID_HANDLE_VALUE;
	bool _writable = false;
	const RokidModel* _model = nullptr;
	std::wstring _serial;
	uint16_t _output_report_len = 0;

	// to stop the thread
	std::atomic_bool _stop;
	std::atomic_bool _stopped;

	void rokid_fusion_parse_usb_packet(const std::vector<char>& usb_buffer) noexcept;

public:
	Rokid() noexcept;

	~Rokid();

	bool start();

	bool stop();

	bool is_running() noexcept;

	// true: gravity-compensated 3DoF fusion (default). false: raw gyro
	// integration exactly as the original Rokid Max driver did it.
	void set_use_fusion(bool enabled) noexcept;
	bool use_fusion() const noexcept { return _use_fusion; }

	// Angular movement since the previous call, in rad * ns:
	// x = pitch, y = yaw, z = roll. Yaw is normalised to the original Rokid
	// Max direction using the model's yaw_sign.
	void get_gyro_angles_since_last_call(double& x, double& y, double& z) noexcept;

	// Absolute 3DoF pose in radians (yaw relative to the last recenter).
	// Returns false until the fusion has initialised.
	bool get_orientation(double& yaw, double& pitch, double& roll) noexcept;
	bool get_orientation_quat(RokidFusion::Quat& q) noexcept;
	// Physical head axes (right, up, forward) in a recentred, right-handed,
	// Z-up world frame; +X is forward at the last recenter.
	bool get_head_basis(double predict_seconds, RokidFusion::Vec3& right,
		RokidFusion::Vec3& up, RokidFusion::Vec3& forward) noexcept;

	// Orientation extrapolated ahead by the given time, to hide latency.
	bool get_orientation_predicted(double seconds, double& yaw, double& pitch, double& roll) noexcept;

	// Recenters the absolute yaw and discards pending movement.
	void recenter() noexcept;

	// Model / identity of the connected glasses, or nullptr if none.
	const RokidModel* model() const noexcept { return _model; }
	const std::wstring& serial() const noexcept { return _serial; }

	// Latest brightness, volume, proximity, raw IMU values and fusion state.
	// Returns false until the first sensor packet has arrived.
	bool get_status(RokidStatus& status) noexcept;

	// True if the friendly monitor name belongs to a supported Rokid model.
	static bool is_rokid_monitor_name(const wchar_t* friendly_name) noexcept;

	// Sends a raw HID output report to the glasses. The buffer is padded
	// to the device's output report length; byte 0 is the report ID.
	// Returns false if the interface is read-only or the write fails.
	bool send_report(const std::vector<uint8_t>& report) noexcept;
};
