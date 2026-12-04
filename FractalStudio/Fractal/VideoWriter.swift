import Foundation
import AVFoundation
import CoreVideo
import CoreGraphics

/// CGImage のフレーム列を H.264 / MP4 に書き出す
final class VideoWriter {
    private let writer: AVAssetWriter
    private let input: AVAssetWriterInput
    private let adaptor: AVAssetWriterInputPixelBufferAdaptor
    let width: Int
    let height: Int
    let fps: Int

    enum WriterError: Error { case cannotStart }

    /// - Parameters:
    ///   - quality: ビットレートの倍率（1 = 標準、2 以上で高精細向け）
    ///   - hevc: H.265（HEVC）で書き出す。同じ画質ならファイルが小さいが、再生側の対応が要る
    init(url: URL, width: Int, height: Int, fps: Int, quality: Double = 1, hevc: Bool = false) throws {
        self.width = width
        self.height = height
        self.fps = fps
        try? FileManager.default.removeItem(at: url)
        writer = try AVAssetWriter(outputURL: url, fileType: .mp4)
        // フラクタルは画面いっぱいに細かい模様が動くので、普通の映像より多くのビットが要る。
        // 1画素1コマあたり 0.25 ビットを基準にする（1080p60 で約 31Mbps）
        let bits = Double(width * height) * Double(max(1, fps)) * 0.25 * max(0.2, quality)
        var compression: [String: Any] = [
            AVVideoAverageBitRateKey: Int(min(400_000_000, max(4_000_000, bits))),
            AVVideoExpectedSourceFrameRateKey: fps,
            AVVideoMaxKeyFrameIntervalKey: max(1, fps * 2),
            AVVideoAllowFrameReorderingKey: true,
        ]
        if !hevc { compression[AVVideoProfileLevelKey] = AVVideoProfileLevelH264HighAutoLevel }
        let settings: [String: Any] = [
            AVVideoCodecKey: hevc ? AVVideoCodecType.hevc : AVVideoCodecType.h264,
            AVVideoWidthKey: width,
            AVVideoHeightKey: height,
            AVVideoCompressionPropertiesKey: compression,
        ]
        input = AVAssetWriterInput(mediaType: .video, outputSettings: settings)
        input.expectsMediaDataInRealTime = false
        let attrs: [String: Any] = [
            kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA,
            kCVPixelBufferWidthKey as String: width,
            kCVPixelBufferHeightKey as String: height,
        ]
        adaptor = AVAssetWriterInputPixelBufferAdaptor(assetWriterInput: input, sourcePixelBufferAttributes: attrs)
        writer.add(input)
        guard writer.startWriting() else { throw writer.error ?? WriterError.cannotStart }
        writer.startSession(atSourceTime: .zero)
    }

    @discardableResult
    func append(_ image: CGImage, frame: Int) -> Bool {
        while !input.isReadyForMoreMediaData {
            if writer.status == .failed { return false }
            Thread.sleep(forTimeInterval: 0.005)
        }
        guard let pool = adaptor.pixelBufferPool else { return false }
        var pbOut: CVPixelBuffer?
        CVPixelBufferPoolCreatePixelBuffer(nil, pool, &pbOut)
        guard let pb = pbOut else { return false }
        CVPixelBufferLockBaseAddress(pb, [])
        let ctx = CGContext(data: CVPixelBufferGetBaseAddress(pb), width: width, height: height,
                            bitsPerComponent: 8, bytesPerRow: CVPixelBufferGetBytesPerRow(pb),
                            space: sRGBSpace,
                            bitmapInfo: CGImageAlphaInfo.premultipliedFirst.rawValue | CGBitmapInfo.byteOrder32Little.rawValue)
        ctx?.interpolationQuality = .high
        ctx?.draw(image, in: CGRect(x: 0, y: 0, width: width, height: height))
        CVPixelBufferUnlockBaseAddress(pb, [])
        let time = CMTime(value: CMTimeValue(frame), timescale: CMTimeScale(fps))
        return adaptor.append(pb, withPresentationTime: time)
    }

    func finish(_ completion: @escaping () -> Void) {
        input.markAsFinished()
        writer.finishWriting(completionHandler: completion)
    }
}
