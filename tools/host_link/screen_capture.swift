// Copyright (c) 2025 HIGH CODE LLC
//
// TentacleOS is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// TentacleOS is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with TentacleOS. If not, see <https://www.gnu.org/licenses/>.

import Foundation
import AppKit
import CoreGraphics
import ScreenCaptureKit

// https://developer.apple.com/documentation/screencapturekit/scstreamconfiguration/sourcerect
// Single-window capture ignores sourceRect. Transform the captured window, never a display.
private let MAX_CAPTURE_SIDE = 4096
private let MAX_COMMAND_BYTES = 4096

private enum CaptureError: Error {
    case invalidArguments, permissionDenied, missingWindow, invalidImage, invalidRequest
}

private struct Request: Decodable {
    let op: String
    let width: Int
    let height: Int
    let zoom: Int
    let pan_x: Int
    let pan_y: Int

    func validate() throws {
        guard op == "capture", [(160, 96), (320, 192)].contains(where: {
            $0.0 == width && $0.1 == height
        }), (0...2).contains(zoom), (-1000...1000).contains(pan_x),
        (-1000...1000).contains(pan_y) else { throw CaptureError.invalidRequest }
    }
}

private func emit(_ object: Any) throws {
    let data = try JSONSerialization.data(withJSONObject: object, options: [.sortedKeys])
    try FileHandle.standardOutput.write(contentsOf: data + Data([10]))
}

private func readCommand() throws -> Data? {
    var result = Data()
    while result.count < MAX_COMMAND_BYTES {
        guard let byte = try FileHandle.standardInput.read(upToCount: 1), !byte.isEmpty else {
            if result.isEmpty { return nil }
            throw CaptureError.invalidRequest
        }
        if byte[0] == 10 { return result }
        result.append(byte)
    }
    throw CaptureError.invalidRequest
}

private func destinationRect(_ source: CGSize, _ request: Request) -> CGRect {
    let width = CGFloat(request.width), height = CGFloat(request.height)
    let scale = min(width / source.width, height / source.height) * CGFloat(1 << request.zoom)
    let scaledWidth = source.width * scale, scaledHeight = source.height * scale
    let x = (width - scaledWidth) / 2 - max(0, scaledWidth - width) / 2 * CGFloat(request.pan_x) / 1000
    // CoreGraphics uses bottom-left origin; positive logical pan_y means move down the image.
    let y = (height - scaledHeight) / 2 + max(0, scaledHeight - height) / 2 * CGFloat(request.pan_y) / 1000
    return CGRect(x: x, y: y, width: scaledWidth, height: scaledHeight)
}

private func rgb332(_ image: CGImage, _ request: Request) throws -> Data {
    try request.validate()
    let bytesPerPixel = 4
    var rgba = [UInt8](repeating: 0, count: request.width * request.height * bytesPerPixel)
    let didDraw = rgba.withUnsafeMutableBytes { storage -> Bool in
        guard let context = CGContext(data: storage.baseAddress, width: request.width,
                                      height: request.height, bitsPerComponent: 8,
                                      bytesPerRow: request.width * bytesPerPixel,
                                      space: CGColorSpace(name: CGColorSpace.sRGB)!,
                                      bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue |
                                        CGBitmapInfo.byteOrder32Big.rawValue) else { return false }
        context.setFillColor(red: 0, green: 0, blue: 0, alpha: 1)
        context.fill(CGRect(x: 0, y: 0, width: request.width, height: request.height))
        context.interpolationQuality = .high
        context.draw(image, in: destinationRect(
            CGSize(width: image.width, height: image.height), request))
        return true
    }
    guard didDraw else { throw CaptureError.invalidImage }
    var pixels = Data(count: request.width * request.height)
    for index in 0..<pixels.count {
        let offset = index * bytesPerPixel
        pixels[index] = (rgba[offset] & 0xE0) | ((rgba[offset + 1] & 0xE0) >> 3) |
            (rgba[offset + 2] >> 6)
    }
    return pixels
}

@available(macOS 14.0, *)
private func content() async throws -> SCShareableContent {
    try await SCShareableContent.excludingDesktopWindows(true, onScreenWindowsOnly: false)
}

@available(macOS 14.0, *)
private func serve(_ windowID: CGWindowID) async throws {
    let initial = try await content()
    guard let selected = initial.windows.first(where: { $0.windowID == windowID }),
          let selectedPID = selected.owningApplication?.processID else {
        throw CaptureError.missingWindow
    }
    try emit(["ready": windowID])
    while let line = try readCommand() {
        let request = try JSONDecoder().decode(Request.self, from: line)
        try request.validate()
        let current = try await content()
        guard let window = current.windows.first(where: {
            $0.windowID == windowID && $0.owningApplication?.processID == selectedPID
        }), window.frame.width > 0, window.frame.height > 0 else {
            throw CaptureError.missingWindow
        }
        let filter = SCContentFilter(desktopIndependentWindow: window)
        let config = SCStreamConfiguration()
        let nativeScale = CGFloat(filter.pointPixelScale)
        let nativeWidth = window.frame.width * nativeScale
        let nativeHeight = window.frame.height * nativeScale
        let bound = min(1, CGFloat(MAX_CAPTURE_SIDE) / max(nativeWidth, nativeHeight))
        config.width = max(1, Int((nativeWidth * bound).rounded()))
        config.height = max(1, Int((nativeHeight * bound).rounded()))
        config.showsCursor = false
        config.capturesAudio = false
        config.ignoreShadowsSingleWindow = true
        config.scalesToFit = true
        if #available(macOS 14.2, *) { config.includeChildWindows = false }
        let image = try await SCScreenshotManager.captureImage(contentFilter: filter,
                                                               configuration: config)
        let pixels = try rgb332(image, request)
        try emit(["bytes": pixels.count, "width": request.width, "height": request.height])
        try FileHandle.standardOutput.write(contentsOf: pixels)
    }
}

private func selfTest() throws {
    // Only synthetic pixels: no permission checks, enumeration, or screenshot APIs.
    let colors: [UInt8] = [255, 0, 0, 255, 0, 255, 0, 255,
                          0, 0, 255, 255, 255, 255, 255, 255]
    let provider = CGDataProvider(data: Data(colors) as CFData)!
    let image = CGImage(width: 2, height: 2, bitsPerComponent: 8, bitsPerPixel: 32,
                        bytesPerRow: 8, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                        bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                        provider: provider, decode: nil, shouldInterpolate: false,
                        intent: .defaultIntent)!
    let request = Request(op: "capture", width: 160, height: 96, zoom: 0, pan_x: 0, pan_y: 0)
    let pixels = try rgb332(image, request)
    guard pixels.count == 15360, pixels[0] == 0, pixels[159] == 0,
          pixels[10 * 160 + 42] == 0xE0, pixels[10 * 160 + 116] == 0x1C,
          pixels[85 * 160 + 42] == 0x03, pixels[85 * 160 + 116] == 0xFF else {
        throw CaptureError.invalidImage
    }
    let pan = Request(op: "capture", width: 160, height: 96, zoom: 2, pan_x: 1000, pan_y: 1000)
    let rect = destinationRect(CGSize(width: 2, height: 2), pan)
    guard rect.maxX == 160, rect.minY == 0 else { throw CaptureError.invalidImage }
    try emit(["self_test": "PASS", "synthetic_only": true])
}

@main
@MainActor
struct ScreenCapture {
    static func main() async {
        do {
            let args = Array(CommandLine.arguments.dropFirst())
            if args == ["--self-test"] {
                try selfTest()
                return
            }
            guard #available(macOS 14.0, *) else { throw CaptureError.invalidArguments }
            guard args == ["--list"] || (args.count == 2 && args[0] == "--window" &&
                UInt32(args[1]) != nil && UInt32(args[1]) != 0) else {
                throw CaptureError.invalidArguments
            }
            // CLI processes must initialize AppKit before SCContentFilter uses WindowServer.
            let application = NSApplication.shared
            application.setActivationPolicy(.prohibited)
            guard CGPreflightScreenCaptureAccess() || CGRequestScreenCaptureAccess() else {
                throw CaptureError.permissionDenied
            }
            if args == ["--list"] {
                let available = try await content()
                let rows = available.windows.filter {
                    $0.windowLayer == 0 && $0.frame.width > 0 && $0.frame.height > 0 &&
                        $0.owningApplication != nil
                }.sorted { $0.windowID < $1.windowID }.map { window -> [String: Any] in
                    ["id": window.windowID, "app": window.owningApplication?.applicationName ?? "",
                     "title": window.title ?? "", "width": Int(window.frame.width),
                     "height": Int(window.frame.height)]
                }
                try emit(rows)
            } else {
                try await serve(UInt32(args[1])!)
            }
        } catch {
            // Avoid leaking window titles or captured data through framework error text.
            try? emit(["error": "Capture unavailable: check permission and selected window"])
            exit(1)
        }
    }
}
