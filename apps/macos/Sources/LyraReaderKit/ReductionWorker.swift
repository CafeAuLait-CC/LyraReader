import CoreGraphics
import Foundation
import ImageIO
import LyraReaderBindings
import UniformTypeIdentifiers

/// Serialize previews per engine. Cancellation propagates through the synchronous encoder
/// callback, so rapid changes of quality do not run several full-document jobs at once.
actor ReductionWorker {
    func preview(_ document: LyraReaderDocument, quality: ReductionQuality) throws -> ReductionPreview {
        try Task.checkCancellation()
        return try document.prepareReduction(quality: quality, encoder: ImageEncoder())
    }
}

private final class ImageEncoder: ReductionEncoder {
    func cancelled() -> Bool { Task.isCancelled }

    func encode(image: ReductionImage) -> Data? {
        autoreleasepool {
            guard !cancelled(), let space = CGColorSpace(name: CGColorSpace.sRGB),
                  let provider = CGDataProvider(data: image.data as CFData) else { return nil }
            let width = Int(image.width), height = Int(image.height)
            let source: CGImage?
            if image.jpeg {
                source = CGImage(jpegDataProviderSource: provider, decode: nil,
                                 shouldInterpolate: false, intent: .defaultIntent)
            } else {
                source = CGImage(width: width, height: height, bitsPerComponent: 8,
                                 bitsPerPixel: 24, bytesPerRow: width * 3, space: space,
                                 bitmapInfo: [], provider: provider, decode: nil,
                                 shouldInterpolate: false, intent: .defaultIntent)
            }
            let w = Int(image.targetWidth), h = Int(image.targetHeight)
            guard let source, source.width == width, source.height == height,
                  source.colorSpace?.model == .rgb,
                  let context = CGContext(data: nil, width: w, height: h, bitsPerComponent: 8,
                                          bytesPerRow: 0, space: space,
                                          bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)
            else { return nil }
            context.interpolationQuality = .medium
            context.draw(source, in: CGRect(x: 0, y: 0, width: w, height: h))
            let data = NSMutableData()
            guard !cancelled(), let bitmap = context.makeImage(),
                  let destination = CGImageDestinationCreateWithData(
                    data, UTType.jpeg.identifier as CFString, 1, nil) else { return nil }
            CGImageDestinationAddImage(destination, bitmap,
                                       [kCGImageDestinationLossyCompressionQuality: 0.5] as CFDictionary)
            return CGImageDestinationFinalize(destination) ? data as Data : nil
        }
    }
}
