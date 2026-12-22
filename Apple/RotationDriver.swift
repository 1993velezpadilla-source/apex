import XCTest
import UIKit

// Use real taps and device rotation. The installed JUCE app can have a
// visible legacy UIWindow with no foreground UIWindowScene on a simulator.
final class RotationDriver: XCTestCase {
    // Read the actual logo, Master chassis and deck in the composited image.
    // A solid navy fill outside the DAW can pass the painted-edge check even
    // when the frame and controls have not moved. Negative means unobserved.
    private func landmarks(_ image: CGImage, scale: CGFloat, space: CGColorSpace) -> [String: Int] {
        let w = image.width, h = image.height, s = max(1, Int(scale.rounded()))
        guard let ctx = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8,
                                  bytesPerRow: 4 * w, space: space,
                                  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
                                      | CGBitmapInfo.byteOrder32Big.rawValue) else { return [:] }
        ctx.draw(image, in: CGRect(x: 0, y: 0, width: w, height: h))
        guard let pixels = ctx.data?.assumingMemoryBound(to: UInt8.self) else { return [:] }
        defer { withExtendedLifetime(ctx) {} }
        func pink(_ i: Int) -> Bool {
            pixels[i] >= 174 && pixels[i+1] < 124 && pixels[i+2] >= 66 && pixels[i+2] < 201
        }
        var logo = -1, steel = -1, magenta = -1, gap = -1
        for y in 0..<min(h, 92*s) {
            var hits = 0
            for x in 0..<min(w, 132*s) where pink(4*(y*w+x)) { hits += 1 }
            if hits > 5*s { logo = y; break }
        }
        // The first physical track starts 91 points below the logo artwork.
        let start = min(h, max(0, logo) + 92*s)
        for x in 0..<min(w, 120*s) {
            var bright = 0, accent = 0
            for y in start..<min(h, start + 75*s) {
                let i = 4*(y*w+x)
                if max(pixels[i], pixels[i+1], pixels[i+2]) > 40 { bright += 1 }
                if pink(i) { accent += 1 }
            }
            if steel < 0 && bright >= 2*s { steel = x }
            if magenta < 0 && accent >= s { magenta = x }
            if steel >= 0 && magenta >= 0 { break }
        }
        for dy in 0..<min(h, 40*s) {
            var hits = 0
            for x in stride(from: 0, to: w, by: s) {
                let i = 4*((h-1-dy)*w+x)
                if (29...39).contains(pixels[i]) && (35...45).contains(pixels[i+1])
                    && (51...65).contains(pixels[i+2]) { hits += 1 }
            }
            if hits*s*10 >= w*7 { gap = dy; break }
        }
        return ["logoTopPx": logo, "masterSteelXPx": steel, "masterPinkXPx": magenta,
                "deckDividerBottomGapPx": gap, "screenScale": s]
    }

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
        var returnedLogoY: CGFloat?
        func capture(_ name: String) throws {
            pause(1.0)
            let portrait = name.hasPrefix("portrait")
            var f = app.frame
            // UIKit can finish changing its status bar after the transition.
            for _ in 0..<20 {
                if (f.height > f.width) == portrait { break }
                pause(0.25)
                f = app.frame
            }
            XCTAssertEqual(f.height > f.width, portrait, name)
            var size = ["width": Int(f.width), "height": Int(f.height)]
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
            let view = try XCTUnwrap(UIImage(data: bytes)?.cgImage)
            let srgb = try XCTUnwrap(CGColorSpace(name: CGColorSpace.sRGB))
            let strip = Int((4 * format.scale).rounded())
            if name.hasSuffix("-arranger") || name == "landscape-tracks-reopened"
                || name == "portrait-return" {
                let metrics = landmarks(view, scale: format.scale, space: srgb)
                if name == "portrait-return", let logo = metrics["logoTopPx"], logo >= 0 {
                    returnedLogoY = CGFloat(logo) / format.scale
                }
                print("Full-screen geometry", name, metrics)
                size.merge(metrics) { _, measured in measured }
                // These screenshots include the system UI even when a legacy
                // JUCE window does not have a scene for the in-app probe.
                let status = app.statusBars.firstMatch
                let shown = status.exists && status.isHittable
                size["statusVisible"] = shown ? 1 : 0
                XCTAssertFalse(shown, "Status bar visible in \(name)")
                if !portrait {
                    let steel = try XCTUnwrap(metrics["masterSteelXPx"])
                    XCTAssertTrue(steel >= 0 && steel <= strip, "Inset Master in \(name)")
                }
            }
            func painted(_ rect: CGRect, _ key: String) throws {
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
                size[key] = percent
                print("Painted edge", name, key, percent)
                XCTAssertGreaterThanOrEqual(percent, 70, "Blank edge in \(name) at \(key)")
            }
            // Avoid the camera, corner radii, central home indicator and
            // system handles. Test both sides of each horizontal band.
            for x in [view.width / 5, 4 * view.width / 5] {
                for y in [1, view.height - 1 - strip] {
                    try painted(CGRect(x: x - strip, y: y, width: strip * 2, height: strip),
                                "edge-\(x)-\(y)")
                }
            }
            if !portrait {
                // Stay below the corner radius and above the camera.
                let y = Int((60 * format.scale).rounded())
                for x in [1, view.width - 1 - strip] {
                    let rect = CGRect(x: x, y: y, width: strip, height: strip * 4)
                    try painted(rect, "side-\(x)")
                }
            }
            let file = temp.appendingPathComponent(name + ".png")
            try bytes.write(to: file, options: .atomic)
            let attachment = XCTAttachment(data: bytes, uniformTypeIdentifier: "public.png")
            attachment.name = name
            attachment.lifetime = .keepAlways
            add(attachment)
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
        tap(lw - inset - 156, lh - (home ? 24 : 34))
        try capture("landscape-arranger")
        // This point is inside both the old and full-screen header. The
        // camera padding now belongs to Tracks even in its folded state.
        let header: CGFloat = 80
        tap(inset + 20, header)
        try capture("landscape-tracks-collapsed")
        tap(inset + 20, header)
        try capture("landscape-tracks-reopened")
        rotate(.portrait)
        try capture("portrait-return")
        XCTAssertEqual(app.state, .runningForeground)

        // The old status-bar estimate can put the tap below the entire
        // 44-point toolbar (e.g. iPad Pro with a hidden status bar). Read the
        // wordmark beside Project in the actual post-rotation screenshot.
        let headerY = try XCTUnwrap(returnedLogoY, "Missing portrait header")
        let contentTop = max(CGFloat(0), headerY - 17)
        let sheetCentre = (ph + contentTop) / 2
        let dialogCentre = sheetCentre - foot / 2
        // ApexSelectionSheet: 54pt before the list, 10pt after, 48pt rows.
        // Open Recent and File Manager are both present.
        let projectRows: CGFloat = 11
        let exitRow = sheetCentre + 24 * projectRows - 2
        func evidence(_ stage: String) throws -> UIImage {
            let shot = XCUIScreen.main.screenshot()
            let bytes = shot.pngRepresentation
            try bytes.write(to: temp.appendingPathComponent(stage + ".png"), options: .atomic)
            let attachment = XCTAttachment(data: bytes, uniformTypeIdentifier: "public.png")
            attachment.name = stage
            attachment.lifetime = .keepAlways
            add(attachment)
            return shot.image
        }
        func exitPromptVisible(_ stage: String) throws -> Bool {
            let image = try evidence(stage)
            let rect = CGRect(x: pw / 2 + 82, y: dialogCentre + 32, width: 56, height: 28)
            let scaled = rect.applying(CGAffineTransform(scaleX: image.scale, y: image.scale))
            let sample = try XCTUnwrap(image.cgImage?.cropping(to: scaled))
            let ctx = try XCTUnwrap(CGContext(data: nil, width: 16, height: 8,
                bitsPerComponent: 8, bytesPerRow: 64, space: CGColorSpaceCreateDeviceRGB(),
                bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
                    | CGBitmapInfo.byteOrder32Big.rawValue))
            ctx.draw(sample, in: CGRect(x: 0, y: 0, width: 16, height: 8))
            let pixels = try XCTUnwrap(ctx.data?.assumingMemoryBound(to: UInt8.self))
            // The red Don't Save button must be present, not just a dim overlay.
            return withExtendedLifetime(ctx) {
                stride(from: 0, to: 512, by: 4).filter { i in
                    pixels[i] > 96 && pixels[i+1] < 70 && pixels[i+2] < 92
                }.count > 48
            }
        }
        for discard in [false, true] {
            let action = discard ? "discard" : "cancel"
            tap(110, headerY + 5)
            _ = try evidence("project-before-" + action)
            tap(pw / 2, exitRow)
            let shown = try exitPromptVisible("exit-before-" + action)
            XCTAssertTrue(shown, "Project > Exit must ask before leaving")
            guard shown else { return }
            tap(pw / 2 + (discard ? 110 : 0), dialogCentre + 46)
            if discard {
                let stopped = app.wait(for: .notRunning, timeout: 30)
                _ = try evidence("exit-after-discard")
                XCTAssertTrue(stopped, "Don't Save must exit APEX, not open a blank project")
                guard stopped else { return }
                app.launch()
                XCTAssertTrue(app.wait(for: .runningForeground, timeout: 120))
            } else {
                XCTAssertEqual(app.state, .runningForeground)
                XCTAssertFalse(try exitPromptVisible("exit-after-cancel"))
            }
        }
    }
}
