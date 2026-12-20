// From the GTA V iOS port (MIT, see LICENSE.gta5-ios-port): App/GameSettings.swift, only the touch
// control settings. V Metal: they are the gtav_touch_* settings of the settings menu (native/menu.cpp),
// read through TouchBridge.h; the camera is a swipe on the right half of the screen by default.
import Foundation

final class GameSettings {
    static let shared = GameSettings()

    /// A gtav_touch_* setting of the settings menu (gtav_settings.ini), through TouchBridge.h.
    private func value(_ name: String, _ fallback: Double) -> Double { VMTouchSetting(name, fallback) }
    private func flag(_ name: String, _ fallback: Bool) -> Bool { value(name, fallback ? 1 : 0) != 0 }

    enum CameraTouchMode: Int, CaseIterable {
        case stick = 0
        case swipePad = 1
        case swipeMouse = 2
    }
    /// Swipe on the right half of the screen (default), or a virtual right stick.
    var cameraTouchMode: CameraTouchMode { flag("gtav_touch_camera_stick", false) ? .stick : .swipePad }
    static let swipeSensitivityMinimum = 0.2
    static let swipeSensitivityMaximum = 15.0
    var swipeLookSensitivity: Double { min(max(value("gtav_touch_look_speed", 3), Self.swipeSensitivityMinimum), Self.swipeSensitivityMaximum) }
    var swipeAimSensitivity: Double { min(max(value("gtav_touch_aim_speed", 3), Self.swipeSensitivityMinimum), Self.swipeSensitivityMaximum) }
    var mouseLookSensitivity: Double { swipeLookSensitivity }
    var mouseAimSensitivity: Double { swipeAimSensitivity }
    /// The virtual stick's speeds follow the same sliders (port defaults 2.0 and 1.3 at slider 3).
    var lookSensitivity: Double { swipeLookSensitivity * 2.0 / 3.0 }
    var aimSensitivity: Double { swipeAimSensitivity * 1.3 / 3.0 }
    var controlOpacity: Double { min(max(value("gtav_touch_opacity", 0.8), 0.2), 1) }
    var controlScale: Double { min(max(value("gtav_touch_size", 1), 0.7), 1.4) }
    var fireAlsoAims: Bool { flag("gtav_touch_fire_aims", true) }
    var sprintButton: Bool { flag("gtav_touch_sprint_button", false) }
    var steeringButtons: Bool { flag("gtav_touch_steer_buttons", false) }
    var airplaneRightStick: Bool { flag("gtav_touch_plane_stick", false) }

    enum GyroAim: Int { case off = 0, aiming = 1, always = 2 }
    var gyroAim: GyroAim { GyroAim(rawValue: Int(value("gtav_touch_gyro", 0))) ?? .off }
    var gyroSensitivity: Double { min(max(value("gtav_touch_gyro_speed", 1), 0.2), 3) }
    /// Invert camera Y (gtav_touch_invert_y) is applied to the whole right stick by the engine side.
    var gyroInvertY: Bool { false }

    enum TouchScheme: String, CaseIterable {
        case situational, controller
    }
    var touchScheme: TouchScheme { .situational }
}
