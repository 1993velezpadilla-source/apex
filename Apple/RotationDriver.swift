import XCTest
import UIKit

// Use real taps and device rotation. The installed JUCE app can have a
// visible legacy UIWindow with no foreground UIWindowScene on a simulator.
final class RotationDriver: XCTestCase {
    @MainActor
    func testRotateApex() throws {
        let device = XCUIDevice.shared
        device.orientation = .portrait
        let app = XCUIApplication(bundleIdentifier: "com.xziel.apex")
        app.activate()
        XCTAssertTrue(app.wait(for: .runningForeground, timeout: 120))
        let temp = FileManager.default.temporaryDirectory
        let portrait = app.frame
        let tablet = portrait.width > 550
        let home = !tablet && portrait.height / portrait.width < 2
        let inset: CGFloat = tablet || home ? 0 : 60
        let foot: CGFloat = home ? 0 : (tablet ? 20 : 34)
        let top: CGFloat = tablet ? 30 : (home ? 20 : 59)

        func pause(_ seconds: TimeInterval) {
            RunLoop.current.run(until: Date().addingTimeInterval(seconds))
        }
        func tap(_ x: CGFloat, _ y: CGFloat) {
            let f = app.frame
            let origin = app.coordinate(withNormalizedOffset: CGVector(dx: 0, dy: 0))
            origin.withOffset(CGVector(dx: x, dy: y)).tap()
            print("Tapped", x, y, "of", f)
            pause(1.5)
        }
        func capture(_ name: String) throws {
            pause(1.0)
            let f = app.frame
            let portrait = name.hasPrefix("portrait")
            XCTAssertEqual(f.height > f.width, portrait, name)
            // An element screenshot can crop the physical screen to the
            // rotated app.frame before applying the orientation, losing the
            // entire right side. Capture the actual display, including insets.
            let full = XCUIScreen.main.screenshot().image
            let raw = try XCTUnwrap(full.cgImage)
            print("Full display", raw.width, raw.height, full.imageOrientation.rawValue)
            // Home is at the right in landscapeLeft. With a portrait sensor
            // buffer rotate the full pixel array counterclockwise. Otherwise
            // the simulator has already normalized the device orientation.
            let turn = !portrait && raw.width < raw.height
            let image = UIImage(cgImage: raw, scale: full.scale,
                                orientation: turn ? .left : .up)
            XCTAssertEqual(image.size.width, f.width, accuracy: 1)
            XCTAssertEqual(image.size.height, f.height, accuracy: 1)
            let format = UIGraphicsImageRendererFormat()
            format.scale = full.scale
            format.opaque = true
            let renderer = UIGraphicsImageRenderer(size: image.size, format: format)
            let bytes = renderer.pngData { _ in
                image.draw(at: .zero)
            }
            if !portrait {
                // Sample the real composited edges in the toolbar band.
                // Stay below the corner radius and above the camera.
                let view = try XCTUnwrap(UIImage(data: bytes)?.cgImage)
                let srgb = try XCTUnwrap(CGColorSpace(name: CGColorSpace.sRGB))
                let strip = Int((4 * format.scale).rounded())
                let y = Int((60 * format.scale).rounded())
                for x in [1, view.width - 1 - strip] {
                    let rect = CGRect(x: x, y: y, width: strip, height: strip * 4)
                    let sample = try XCTUnwrap(view.cropping(to: rect))
                    var pixels = [UInt8](repeating: 0, count: sample.width * sample.height * 4)
                    try pixels.withUnsafeMutableBytes { buf in
                        let ctx = try XCTUnwrap(CGContext(data: buf.baseAddress,
                            width: sample.width, height: sample.height, bitsPerComponent: 8,
                            bytesPerRow: sample.width * 4, space: srgb,
                            bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue))
                        ctx.draw(sample, in: CGRect(origin: .zero, size: rect.size))
                    }
                    let coloured = stride(from: 0, to: pixels.count, by: 4).filter { i in
                        max(pixels[i], pixels[i+1], pixels[i+2]) >= 5
                    }.count
                    let percent = 100 * coloured / (sample.width * sample.height)
                    print("Painted landscape edge", name, x, percent)
                    XCTAssertGreaterThanOrEqual(percent, 70, "Blank edge in \(name) at x=\(x)")
                }
            }
            let file = temp.appendingPathComponent(name + ".png")
            try bytes.write(to: file, options: .atomic)
            let attachment = XCTAttachment(data: bytes, uniformTypeIdentifier: "public.png")
            attachment.name = name
            attachment.lifetime = .keepAlways
            add(attachment)
            let size = ["width": Int(f.width), "height": Int(f.height)]
            let json = try JSONSerialization.data(withJSONObject: size)
            try json.write(to: temp.appendingPathComponent(name + ".json"), options: .atomic)
            print("Captured", name, f, image.size, image.scale)
        }
        func rotate(_ orientation: UIDeviceOrientation) {
            device.orientation = orientation
            pause(3.5)
        }
        let pw = portrait.width, ph = portrait.height
        let centre = (ph + top - foot) / 2
        pause(5)
        try capture("portrait-startup")
        tap(pw / 2, centre + 166)
        try capture("portrait-audio")
        rotate(.landscapeLeft)
        try capture("landscape-audio")
        // On a short landscape phone the paired audio panel overlaps
        // the toolbar row. Its close button must win over Undo after rotation.
        let landscape = app.frame
        let contentHeight = landscape.height - (home ? 0 : 21)
        if !tablet && contentHeight - 16 < 372 {
            let panelWidth = min(660, landscape.width - 2 * inset - 16)
            tap((landscape.width + panelWidth) / 2 - 22, contentHeight / 2 - 116)
            try capture("landscape-dismissed")
            rotate(.portrait)
        } else {
            rotate(.portrait)
            tap((pw + min(pw - 16, 460)) / 2 - 22, centre - 164)
        }
        pause(1)
        try capture("portrait-arranger")
        tap(pw / 6, ph - foot - 22)
        try capture("portrait-mixer")
        rotate(.landscapeLeft)
        try capture("landscape-mixer")
        let lw = app.frame.width, lh = app.frame.height
        tap(lw - inset - 156, lh - (home ? 0 : 20) - 24)
        try capture("landscape-arranger")
        let header = (tablet ? top : 0) + 44 + 30
        tap(inset + 20, header)
        try capture("landscape-tracks-collapsed")
        tap(inset + 20, header)
        try capture("landscape-tracks-reopened")
        rotate(.portrait)
        try capture("portrait-return")
        XCTAssertEqual(app.state, .runningForeground)
    }
}
