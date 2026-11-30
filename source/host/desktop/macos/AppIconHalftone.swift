import AppKit

/// Converts a macOS app icon into the 64x64 4-bit coverage mask the firmware cards use.
/// Same mask/accent format as the Windows extractor; failures fall back to the worker's procedural emblem.
struct AppIconProfile {
    let key: String
    let maskB64: String
    let accentRgb565: UInt16
    let accentHex: String
    let iconDataUrl: String
}

enum AppIconHalftone {
    private static let gridSide = 64
    private static let sampleSide = 44
    private static let offset = 10

    static func build(appID: String, appName: String) -> AppIconProfile? {
        let key = (appID.isEmpty ? appName : appID).trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !key.isEmpty, let image = resolveImage(appID: appID, appName: appName) else { return nil }
        return build(image: image, key: key, appName: appName)
    }

    static func build(image: NSImage, key: String, appName: String) -> AppIconProfile? {
        guard let cgImage = image.cgImage(forProposedRect: nil, context: nil, hints: nil) else { return nil }
        let thumbnail = thumbnailDataUrl(cgImage)
        var pixels = [UInt8](repeating: 0, count: sampleSide * sampleSide * 4)
        let sample = pixels.withUnsafeMutableBytes { buffer -> AppIconProfile? in
            guard let base = buffer.baseAddress,
                  let context = CGContext(data: base, width: sampleSide, height: sampleSide, bitsPerComponent: 8,
                                          bytesPerRow: sampleSide * 4, space: CGColorSpaceCreateDeviceRGB(),
                                          bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return nil }
            context.clear(CGRect(x: 0, y: 0, width: sampleSide, height: sampleSide))
            context.interpolationQuality = .high
            // The bitmap context already stores the first row on top; no flip.
            context.draw(cgImage, in: CGRect(x: 0, y: 0, width: sampleSide, height: sampleSide))
            return sampleProfile(base.assumingMemoryBound(to: UInt8.self), key: key, appName: appName,
                                 iconDataUrl: thumbnail)
        }
        return sample
    }

    /// A small PNG for the settings lists. The mask above is what the round screen uses.
    private static func thumbnailDataUrl(_ image: CGImage) -> String {
        let side = 32
        guard let context = CGContext(data: nil, width: side, height: side, bitsPerComponent: 8,
                                      bytesPerRow: side * 4, space: CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return "" }
        context.interpolationQuality = .high
        context.draw(image, in: CGRect(x: 0, y: 0, width: side, height: side))
        guard let thumbnail = context.makeImage() else { return "" }
        let representation = NSBitmapImageRep(cgImage: thumbnail)
        representation.size = NSSize(width: side, height: side)
        guard let data = representation.representation(using: .png, properties: [:]) else { return "" }
        return "data:image/png;base64," + data.base64EncodedString()
    }

    private static func resolveImage(appID: String, appName: String) -> NSImage? {
        let identifier = appID.trimmingCharacters(in: .whitespacesAndNewlines)
        if !identifier.isEmpty {
            if identifier.hasPrefix("/"), FileManager.default.fileExists(atPath: identifier) {
                return NSWorkspace.shared.icon(forFile: identifier)
            }
            if let url = NSWorkspace.shared.urlForApplication(withBundleIdentifier: identifier) {
                return NSWorkspace.shared.icon(forFile: url.path)
            }
        }
        let name = appName.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty else { return nil }
        if let app = NSWorkspace.shared.runningApplications.first(where: { $0.localizedName == name }),
           let url = app.bundleURL {
            return NSWorkspace.shared.icon(forFile: url.path)
        }
        let candidate = URL(fileURLWithPath: "/Applications/\(name).app")
        if FileManager.default.fileExists(atPath: candidate.path) {
            return NSWorkspace.shared.icon(forFile: candidate.path)
        }
        return nil
    }

    private struct Sample {
        let r: Double
        let g: Double
        let b: Double
        let a: Double
    }

    private static func sampleProfile(_ base: UnsafePointer<UInt8>, key: String, appName: String,
                                      iconDataUrl: String) -> AppIconProfile? {
        var px = [Sample](repeating: Sample(r: 0, g: 0, b: 0, a: 0), count: sampleSide * sampleSide)
        for y in 0..<sampleSide {
            for x in 0..<sampleSide {
                let index = (y * sampleSide + x) * 4
                let alpha = Double(base[index + 3])
                let scale = alpha > 0 ? 255.0 / alpha : 0
                px[y * sampleSide + x] = Sample(
                    r: min(255, Double(base[index]) * scale),
                    g: min(255, Double(base[index + 1]) * scale),
                    b: min(255, Double(base[index + 2]) * scale),
                    a: alpha)
            }
        }

        var opaque = 0
        var borderTotal = 0, borderOpaque = 0
        var borderR = 0.0, borderG = 0.0, borderB = 0.0
        for y in 0..<sampleSide {
            for x in 0..<sampleSide {
                let c = px[y * sampleSide + x]
                let isOpaque = c.a > 64
                if isOpaque { opaque += 1 }
                if x <= 2 || x >= sampleSide - 3 || y <= 2 || y >= sampleSide - 3 {
                    borderTotal += 1
                    if isOpaque {
                        borderOpaque += 1
                        borderR += c.r
                        borderG += c.g
                        borderB += c.b
                    }
                }
            }
        }
        let opaqueRatio = Double(opaque) / Double(sampleSide * sampleSide)
        let borderRatio = borderTotal > 0 ? Double(borderOpaque) / Double(borderTotal) : 0
        let extracted = extractVivid(px)
        let monochrome = extracted == nil
        var vivid = extracted ?? (220, 228, 245)

        var grid = [[UInt8]](repeating: [UInt8](repeating: 0, count: gridSide), count: gridSide)
        if opaqueRatio >= 0.58 && borderRatio >= 0.42 && borderOpaque > 0 {
            // Solid tile: separate the inner glyph from the plate color.
            let bgR = borderR / Double(borderOpaque)
            let bgG = borderG / Double(borderOpaque)
            let bgB = borderB / Double(borderOpaque)
            var diffs = [Double](repeating: 0, count: sampleSide * sampleSide)
            var fgCells = 0
            var fgR = 0.0, fgG = 0.0, fgB = 0.0
            for y in 0..<sampleSide {
                for x in 0..<sampleSide {
                    let c = px[y * sampleSide + x]
                    if c.a <= 48 { continue }
                    let dr = c.r - bgR, dg = c.g - bgG, db = c.b - bgB
                    let distance = (2 * dr * dr + 4 * dg * dg + 3 * db * db).squareRoot()
                    diffs[y * sampleSide + x] = distance
                    if distance >= 72 {
                        fgCells += 1
                        fgR += c.r; fgG += c.g; fgB += c.b
                    }
                }
            }
            let plate = (bgR, bgG, bgB)
            let glyph = fgCells > 0 ? (fgR / Double(fgCells), fgG / Double(fgCells), fgB / Double(fgCells)) : vivid
            vivid = pickMoreVivid(plate, glyph, fallback: vivid)
            if fgCells >= 42 && fgCells <= 1250 {
                for y in 0..<sampleSide {
                    for x in 0..<sampleSide {
                        let gr = offset + y, gc = offset + x
                        if distance(gr: gr, gc: gc) > 24 { continue }
                        let d = diffs[y * sampleSide + x]
                        if d >= 52 {
                            let cov = Int((min(15, 4 + (d - 52) / 22)).rounded())
                            grid[gr][gc] = UInt8(max(4, min(15, cov)))
                        }
                    }
                }
            } else {
                carveLuminance(px, grid: &grid)
            }
        } else {
            for y in 0..<sampleSide {
                for x in 0..<sampleSide {
                    let gr = offset + y, gc = offset + x
                    if distance(gr: gr, gc: gc) > 24.5 { continue }
                    let c = px[y * sampleSide + x]
                    if c.a <= 36 { continue }
                    let lum = (0.299 * c.r + 0.587 * c.g + 0.114 * c.b) / 255
                    let edge = localContrast(px, x: x, y: y)
                    var weight = (c.a / 255) * (0.52 + 0.48 * max(lum, edge))
                    if lum < 0.16 && edge > 0.25 { weight *= 0.25 }
                    let cov = Int((weight * 15).rounded())
                    if cov >= 2 { grid[gr][gc] = UInt8(min(15, cov)) }
                }
            }
        }

        var active = 0
        for row in grid { for value in row where value > 0 { active += 1 } }
        guard active >= 40 else { return nil }
        if active > 780 {
            for r in 0..<gridSide {
                for c in 0..<gridSide where grid[r][c] > 0 && grid[r][c] < 10 && (r + c) % 2 == 1 {
                    grid[r][c] = 0
                }
            }
        }

        let color = monochrome ? (220.0, 228.0, 245.0) : boost(vivid)
        let rgb565 = UInt16(((Int(color.0) * 31 + 127) / 255) << 11 |
                            ((Int(color.1) * 63 + 127) / 255) << 5 |
                            ((Int(color.2) * 31 + 127) / 255))
        let accentHex = String(format: "#%02X%02X%02X",
                               Int(color.0.rounded()), Int(color.1.rounded()), Int(color.2.rounded()))
        return AppIconProfile(key: key, maskB64: encode(grid), accentRgb565: rgb565,
                              accentHex: accentHex, iconDataUrl: iconDataUrl)
    }

    private static func distance(gr: Int, gc: Int) -> Double {
        let dr = Double(gr) - 31.5, dc = Double(gc) - 31.5
        return (dr * dr + dc * dc).squareRoot()
    }

    private static func carveLuminance(_ px: [Sample], grid: inout [[UInt8]]) {
        for y in 0..<sampleSide {
            for x in 0..<sampleSide {
                let gr = offset + y, gc = offset + x
                if distance(gr: gr, gc: gc) > 21.5 { continue }
                let c = px[y * sampleSide + x]
                if c.a <= 48 { continue }
                let edge = localContrast(px, x: x, y: y)
                let lum = (0.299 * c.r + 0.587 * c.g + 0.114 * c.b) / 255
                let cov = Int(((0.35 + 0.65 * max(edge * 1.6, lum)) * 14).rounded())
                if cov >= 3 { grid[gr][gc] = UInt8(min(15, cov)) }
            }
        }
    }

    private static func localContrast(_ px: [Sample], x: Int, y: Int) -> Double {
        let x0 = max(0, x - 1), x1 = min(sampleSide - 1, x + 1)
        let y0 = max(0, y - 1), y1 = min(sampleSide - 1, y + 1)
        let left = px[y * sampleSide + x0], right = px[y * sampleSide + x1]
        let top = px[y0 * sampleSide + x], bottom = px[y1 * sampleSide + x]
        let gx = abs(right.r - left.r) + abs(right.g - left.g) + abs(right.b - left.b)
        let gy = abs(bottom.r - top.r) + abs(bottom.g - top.g) + abs(bottom.b - top.b)
        return min(1, (gx + gy) / 520)
    }

    private static func extractVivid(_ px: [Sample]) -> (Double, Double, Double)? {
        var weightSum = 0.0, rSum = 0.0, gSum = 0.0, bSum = 0.0
        for (index, c) in px.enumerated() {
            guard index % 2 == 0, c.a >= 56 else { continue }
            let (_, saturation, value) = rgbToHsv(c.r, c.g, c.b)
            guard saturation > 0.16, value > 0.18 else { continue }
            let weight = pow(saturation, 1.3) * value * (c.a / 255)
            weightSum += weight
            rSum += c.r * weight; gSum += c.g * weight; bSum += c.b * weight
        }
        guard weightSum > 0.35 else { return nil }
        return (rSum / weightSum, gSum / weightSum, bSum / weightSum)
    }

    private static func pickMoreVivid(_ a: (Double, Double, Double), _ b: (Double, Double, Double),
                                     fallback: (Double, Double, Double)) -> (Double, Double, Double) {
        let (_, sa, va) = rgbToHsv(a.0, a.1, a.2)
        let (_, sb, vb) = rgbToHsv(b.0, b.1, b.2)
        let scoreA = sa * va, scoreB = sb * vb
        if scoreA < 0.08 && scoreB < 0.08 { return fallback }
        return scoreA >= scoreB ? a : b
    }

    private static func boost(_ c: (Double, Double, Double)) -> (Double, Double, Double) {
        let (h, s, v) = rgbToHsv(c.0, c.1, c.2)
        let saturation = max(0.46, min(0.92, s * 1.12))
        let value = max(0.82, min(1, v * 1.15))
        let (r, g, b) = hsvToRgb(h, saturation, value)
        return (min(255, max(0, (r * 255).rounded())), min(255, max(0, (g * 255).rounded())),
                min(255, max(0, (b * 255).rounded())))
    }

    private static func rgbToHsv(_ r: Double, _ g: Double, _ b: Double) -> (Double, Double, Double) {
        let red = r / 255, green = g / 255, blue = b / 255
        let maxValue = max(red, max(green, blue)), minValue = min(red, min(green, blue))
        let delta = maxValue - minValue
        let value = maxValue
        let saturation = maxValue <= 0.0001 ? 0 : delta / maxValue
        if delta <= 0.0001 { return (0, saturation, value) }
        var hue: Double
        if maxValue == red { hue = 60 * ((green - blue) / delta).truncatingRemainder(dividingBy: 6) }
        else if maxValue == green { hue = 60 * ((blue - red) / delta + 2) }
        else { hue = 60 * ((red - green) / delta + 4) }
        if hue < 0 { hue += 360 }
        return (hue, saturation, value)
    }

    private static func hsvToRgb(_ h: Double, _ s: Double, _ v: Double) -> (Double, Double, Double) {
        let c = v * s
        let x = c * (1 - abs((h / 60).truncatingRemainder(dividingBy: 2) - 1))
        let m = v - c
        let (r1, g1, b1): (Double, Double, Double)
        if h < 60 { (r1, g1, b1) = (c, x, 0) }
        else if h < 120 { (r1, g1, b1) = (x, c, 0) }
        else if h < 180 { (r1, g1, b1) = (0, c, x) }
        else if h < 240 { (r1, g1, b1) = (0, x, c) }
        else if h < 300 { (r1, g1, b1) = (x, 0, c) }
        else { (r1, g1, b1) = (c, 0, x) }
        return (r1 + m, g1 + m, b1 + m)
    }

    private static func encode(_ grid: [[UInt8]]) -> String {
        var bytes = [UInt8](repeating: 0, count: 2048)
        var index = 0
        for row in 0..<gridSide {
            for column in stride(from: 0, to: gridSide, by: 2) {
                bytes[index] = (grid[row][column] << 4) | grid[row][column + 1]
                index += 1
            }
        }
        return Data(bytes).base64EncodedString()
    }
}
