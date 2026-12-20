// V Metal: small stand-ins for parts of the GTA V iOS port app (MIT, see LICENSE.gta5-ios-port)
// that its touch controls refer to but that V Metal does not take over.
import UIKit

/// English only (the port localizes through its string catalog).
struct AppLanguage {
    static func choose(_ text: String) -> String { text }
}

/// Script-mod buttons: V Metal has no script mods, so there are none.
struct ModButton: Codable, Equatable {
    enum Show: String, Codable { case always, vehicle, model }
    var mod: String = ""
    var keys: [Int] = []
    var symbol: String = ""
    var label: String = ""
    var show: Show = .always
    var model: UInt32 = 0
    var modelName: String = ""
    var id: String { mod }
    var icon: String { "text:" + label }
    static let changed = Notification.Name("modButtonsChanged")
    static var all: [ModButton] { [] }
}

enum ModKeyRemap {
    static func pressed(mod: String, modKey: Int) -> Int { modKey }
}

/// The log (the port writes its game folder's log; V Metal writes its own).
enum GameFolder {
    static func log(_ line: String) { VMLog(line) }
}

/// The port's controller-buttons touch scheme is not taken over: only its layout group name.
enum ControllerPadView {
    static let layoutGroup = "pad"
}

// From the port's HUDLayoutEditor.swift: where the minimap is (a tap there opens the map).
enum MinimapGeometry {
    static let corner = CGPoint(x: -0.0045, y: 0.002)
    static let size = CGSize(width: 0.150, height: 0.188888)

    static func hudArea(_ bounds: CGRect) -> CGRect {
        let width = min(bounds.width, bounds.height * 16 / 9)
        return CGRect(x: bounds.midX - width / 2, y: bounds.minY, width: width, height: bounds.height)
    }
    /// The map's rectangle on screen for a place.
    static func rect(_ layout: (dx: Double, dy: Double, scale: Double), in bounds: CGRect) -> CGRect {
        let area = hudArea(bounds), s = CGFloat(layout.scale)
        let posX = corner.x + CGFloat(layout.dx), posY = corner.y + CGFloat(layout.dy)
        let height = size.height * s * area.height
        return CGRect(x: area.minX + posX * area.width, y: area.maxY + posY * area.height - height,
                      width: size.width * s * area.width, height: height)
    }
    /// The place for a rectangle on screen (the inverse of `rect`).
    static func layout(for rect: CGRect, in bounds: CGRect) -> (dx: Double, dy: Double, scale: Double) {
        let area = hudArea(bounds)
        let scale = rect.width / (size.width * area.width)
        let posX = (rect.minX - area.minX) / area.width
        let posY = (rect.maxY - area.maxY) / area.height
        return (Double(posX - corner.x), Double(posY - corner.y), Double(scale))
    }
}
