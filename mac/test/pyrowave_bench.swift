// PyroWave vs HEVC (VideoToolbox, set up like mac/renderer) on the same moving stereo-sized frames, paced like a game.
// Usage: pyrowave_bench <image> <width> <height> <fps> [hevc|pyro]     Build: see mac/test/pyrowave_bench.sh
import Foundation
import Metal
import MetalKit
import CoreVideo
import CoreMedia
import VideoToolbox

setvbuf(stdout, nil, _IOLBF, 0)
let a = CommandLine.arguments
guard a.count >= 5, let W = Int(a[2]), let H = Int(a[3]), let FPS = Int(a[4]) else { print("usage: image w h fps"); exit(2) }
let N = FPS + FPS / 2                                   // 1.5 s per run
let SAMPLES = Set([N / 3, N / 2, N * 2 / 3, N - 10])    // frames whose quality is measured
let dev = MTLCreateSystemDefaultDevice()!, queue = dev.makeCommandQueue()!
func ms(_ from: UInt64) -> Double { Double(DispatchTime.now().uptimeNanoseconds - from) / 1e6 }
func now() -> UInt64 { DispatchTime.now().uptimeNanoseconds }

let src = """
#include <metal_stdlib>
using namespace metal;
// A head turning over a picture: pan, slow roll and a small offset between the eyes
kernel void scene(texture2d<float> img [[texture(0)]], texture2d<float, access::write> o [[texture(1)]],
                  constant float &t [[buffer(0)]], uint2 p [[thread_position_in_grid]]) {
    constexpr sampler s(filter::linear, address::mirrored_repeat);
    float ew = o.get_width() / 2; bool right = p.x >= uint(ew);
    float2 q = float2(right ? p.x - ew : p.x, p.y) - float2(ew, o.get_height()) * 0.5;
    float r = 0.15 * sin(t * 0.02); float2x2 m(cos(r), sin(r), -sin(r), cos(r));
    q = m * q + float2(t * 6 + (right ? 12 : 0), 60 * sin(t * 0.05)) + float2(img.get_width(), img.get_height()) * 0.5;
    o.write(img.sample(s, q / float2(img.get_width(), img.get_height())), p);
}
// BGRA -> NV12, BT.709 video range
static float3 yuv(float3 c) {
    float y = dot(c, float3(0.2126, 0.7152, 0.0722));
    return float3(16 + 219 * y, 128 + 224 * (c.b - y) / 1.8556, 128 + 224 * (c.r - y) / 1.5748) / 255;
}
kernel void nv12(texture2d<float> i [[texture(0)]], texture2d<float, access::write> y [[texture(1)]],
                 texture2d<float, access::write> c [[texture(2)]], uint2 p [[thread_position_in_grid]]) {
    float3 s = 0;
    for (uint k = 0; k < 4; k++) {
        uint2 q = p * 2 + uint2(k & 1, k >> 1); float3 rgb = i.read(q).rgb; s += rgb;
        y.write(float4(yuv(rgb).x), q);
    }
    c.write(float4(yuv(s / 4).yz, 0, 0), p);
}
"""
let lib = try! dev.makeLibrary(source: src, options: nil)
let scenePSO = try! dev.makeComputePipelineState(function: lib.makeFunction(name: "scene")!)
let nvPSO = try! dev.makeComputePipelineState(function: lib.makeFunction(name: "nv12")!)
let image = try! MTKTextureLoader(device: dev).newTexture(URL: URL(fileURLWithPath: a[1]), options: [.SRGB: false, .textureUsage: MTLTextureUsage.shaderRead.rawValue])

var cache: CVMetalTextureCache!
CVMetalTextureCacheCreate(nil, nil, dev, nil, &cache)
func buffer(_ f: OSType) -> CVPixelBuffer {
    var p: CVPixelBuffer?
    CVPixelBufferCreate(nil, W, H, f, [kCVPixelBufferIOSurfacePropertiesKey: [:], kCVPixelBufferMetalCompatibilityKey: true] as CFDictionary, &p)
    return p!
}
func tex(_ pb: CVPixelBuffer, _ f: MTLPixelFormat, _ plane: Int, _ w: Int, _ h: Int) -> MTLTexture {
    var t: CVMetalTexture?
    CVMetalTextureCacheCreateTextureFromImage(nil, cache, pb, [kCVMetalTextureUsage: MTLTextureUsage([.shaderRead, .shaderWrite]).rawValue] as CFDictionary, f, w, h, plane, &t)
    return CVMetalTextureGetTexture(t!)!
}
func run(_ pso: MTLComputePipelineState, _ t: [MTLTexture], _ w: Int, _ h: Int, _ time: Float = 0) {
    let cb = queue.makeCommandBuffer()!, e = cb.makeComputeCommandEncoder()!
    var time = time
    e.setComputePipelineState(pso); e.setTextures(t, range: 0..<t.count); e.setBytes(&time, length: 4, index: 0)
    e.dispatchThreads(MTLSize(width: w, height: h, depth: 1), threadsPerThreadgroup: MTLSize(width: 32, height: 8, depth: 1))
    e.endEncoding(); cb.commit(); cb.waitUntilCompleted()
}
let RING = 6   // the hardware encoder may still be reading earlier frames
let bgra = (0..<RING).map { _ in buffer(kCVPixelFormatType_32BGRA) }, nv = (0..<RING).map { _ in buffer(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange) }
let bgraT = bgra.map { tex($0, .bgra8Unorm, 0, W, H) }
let nvT = nv.map { [tex($0, .r8Unorm, 0, W, H), tex($0, .rg8Unorm, 1, W / 2, H / 2)] }

func luma(_ pb: CVPixelBuffer) -> [UInt8] {
    CVPixelBufferLockBaseAddress(pb, .readOnly); defer { CVPixelBufferUnlockBaseAddress(pb, .readOnly) }
    let b = CVPixelBufferGetBaseAddressOfPlane(pb, 0)!, s = CVPixelBufferGetBytesPerRowOfPlane(pb, 0)
    var o = [UInt8](repeating: 0, count: W * H)
    o.withUnsafeMutableBytes { d in for y in 0..<H { memcpy(d.baseAddress! + y * W, b + y * s, W) } }
    return o
}
func psnr(_ x: [UInt8], _ y: [UInt8]) -> Double {
    var sum = 0
    x.withUnsafeBufferPointer { p in y.withUnsafeBufferPointer { q in for i in 0..<(W * H) { let d = Int(p[i]) - Int(q[i]); sum += d * d } } }
    return sum == 0 ? 99 : 10 * log10(255 * 255 * Double(W * H) / Double(sum))
}
func pct(_ v: [Double], _ p: Double) -> Double { let s = v.sorted(); return s.isEmpty ? .nan : s[min(s.count - 1, Int(Double(s.count) * p))] }
func pace(_ body: (Int) -> Void) {
    let t0 = now()
    for i in 0..<N {
        let due = t0 + UInt64(i) * 1_000_000_000 / UInt64(FPS), n = now()
        if due > n { usleep(UInt32((due - n) / 1000)) }
        body(i)
    }
}
func report(_ name: String, _ mbps: Int, _ lat: [Double], _ bytes: Int, _ frames: Int, _ q: [Double], _ extra: String) {
    print(String(format: "%@ target %4d Mbps | real %6.0f | encode ms p50 %5.2f p95 %5.2f max %5.2f | PSNR-Y avg %5.2f min %5.2f | %d/%d frames %@", name, mbps,
                 Double(bytes) * 8 * Double(FPS) / Double(max(1, frames)) / 1e6, pct(lat, 0.5), pct(lat, 0.95), lat.max() ?? .nan,
                 q.reduce(0, +) / Double(max(1, q.count)), q.min() ?? .nan, frames, N, extra))
}

var pdev: pyrowave_device?
var info = pyrowave_device_create_info(); info.mtl_device = Unmanaged.passUnretained(dev as AnyObject).toOpaque()
let t0 = now()
precondition(pyrowave_device_create(&info, &pdev) == PYROWAVE_SUCCESS, "PyroWave: no device")
print(String(format: "GPU %@ | %dx%d @ %d | PyroWave shaders compiled in %.0f ms", dev.name, W, H, FPS, ms(t0)))

func pyro(_ mbps: Int) {
    var enc: pyrowave_encoder?, dec: pyrowave_decoder?
    var ei = pyrowave_encoder_create_info(device: pdev, width: Int32(W), height: Int32(H), chroma: PYROWAVE_CHROMA_SUBSAMPLING_420)
    var di = pyrowave_decoder_create_info(device: pdev, width: Int32(W), height: Int32(H), chroma: PYROWAVE_CHROMA_SUBSAMPLING_420)
    precondition(pyrowave_encoder_create(&ei, &enc) == PYROWAVE_SUCCESS && pyrowave_decoder_create(&di, &dec) == PYROWAVE_SUCCESS)
    defer { pyrowave_encoder_destroy(enc); pyrowave_decoder_destroy(dec) }
    let budget = mbps * 1_000_000 / 8 / FPS, cap = budget + 65536
    var out = [UInt8](repeating: 0, count: cap), lat: [Double] = [], conv: [Double] = [], bytes = 0, q: [Double] = [], ok = 0
    let td = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .r8Unorm, width: W, height: H, mipmapped: false)
    td.usage = .shaderWrite; td.storageMode = .shared
    let yT = dev.makeTexture(descriptor: td)!; td.width = W / 2; td.height = H / 2
    let cT = [dev.makeTexture(descriptor: td)!, dev.makeTexture(descriptor: td)!]
    pace { i in
        let k = i % RING
        run(scenePSO, [image, bgraT[k]], W, H, Float(i))
        let s = now()
        run(nvPSO, [bgraT[k]] + nvT[k], W / 2, H / 2)
        conv.append(ms(s))
        var gi = pyrowave_gpu_input(); gi.planes.0 = Unmanaged.passUnretained(CVPixelBufferGetIOSurface(nv[k])!.takeUnretainedValue()).toOpaque()
        var rc = pyrowave_rate_control(maximum_bitstream_size: budget), n = 0, wrote = 0
        guard pyrowave_encoder_encode_gpu(enc, &gi, &rc) == PYROWAVE_SUCCESS,
              pyrowave_encoder_compute_num_packets(enc, cap, &n) == PYROWAVE_SUCCESS else { return }
        var pk = [pyrowave_packet](repeating: pyrowave_packet(), count: n)
        guard pyrowave_encoder_packetize(enc, &pk, cap, &wrote, &out, cap) == PYROWAVE_SUCCESS else { return }
        lat.append(ms(s)); ok += 1
        for p in pk[0..<wrote] { bytes += p.size }
        guard SAMPLES.contains(i) else { return }
        pyrowave_decoder_clear(dec)   // the sequence number has 3 bits: after a gap, a new frame can look old and be dropped
        for p in pk[0..<wrote] { out.withUnsafeBytes { _ = pyrowave_decoder_push_packet(dec, $0.baseAddress! + p.offset, p.size) } }
        precondition(pyrowave_decoder_decode_is_ready(dec, false), "incomplete frame")
        let cb = queue.makeCommandBuffer()!
        var gb = pyrowave_gpu_buffers()
        gb.planes = (Unmanaged.passUnretained(yT as AnyObject).toOpaque(), Unmanaged.passUnretained(cT[0] as AnyObject).toOpaque(), Unmanaged.passUnretained(cT[1] as AnyObject).toOpaque())
        precondition(pyrowave_decoder_decode_gpu_buffer(dec, Unmanaged.passUnretained(cb as AnyObject).toOpaque(), &gb) == PYROWAVE_SUCCESS)
        cb.commit(); cb.waitUntilCompleted()
        var y = [UInt8](repeating: 0, count: W * H)
        yT.getBytes(&y, bytesPerRow: W, from: MTLRegionMake2D(0, 0, W, H), mipmapLevel: 0)
        q.append(psnr(luma(nv[k]), y))
    }
    report("PyroWave", mbps, lat, bytes, ok, q, String(format: "(of which BGRA->NV12 %.2f ms)", pct(conv, 0.5)))
}

func hevc(_ mbps: Int) {
    var s: VTCompressionSession?
    let spec = [kVTVideoEncoderSpecification_EnableLowLatencyRateControl as String: true] as CFDictionary
    guard VTCompressionSessionCreate(allocator: nil, width: Int32(W), height: Int32(H), codecType: kCMVideoCodecType_HEVC, encoderSpecification: spec,
                                     imageBufferAttributes: nil, compressedDataAllocator: nil, outputCallback: nil, refcon: nil, compressionSessionOut: &s) == noErr, let s else { print("HEVC: no session"); return }
    for (k, v) in [(kVTCompressionPropertyKey_RealTime, kCFBooleanTrue as CFTypeRef), (kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_HEVC_Main_AutoLevel),
                   (kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse), (kVTCompressionPropertyKey_PrioritizeEncodingSpeedOverQuality, kCFBooleanTrue),
                   (kVTCompressionPropertyKey_MaximizePowerEfficiency, kCFBooleanFalse), (kVTCompressionPropertyKey_AverageBitRate, NSNumber(value: mbps * 1_000_000)),
                   (kVTCompressionPropertyKey_ExpectedFrameRate, NSNumber(value: FPS)), (kVTCompressionPropertyKey_MaxKeyFrameInterval, NSNumber(value: FPS * 2))] { VTSessionSetProperty(s, key: k, value: v) }
    VTCompressionSessionPrepareToEncodeFrames(s)
    let lock = NSLock()
    var lat: [Double] = [], bytes = 0, frames: [(Int, CMSampleBuffer)] = [], ref: [Int: [UInt8]] = [:]
    pace { i in
        let k = i % RING
        run(scenePSO, [image, bgraT[k]], W, H, Float(i))
        run(nvPSO, [bgraT[k]] + nvT[k], W / 2, H / 2)
        if SAMPLES.contains(i) { ref[i] = luma(nv[k]) }
        let t = now()
        VTCompressionSessionEncodeFrame(s, imageBuffer: nv[k], presentationTimeStamp: CMTime(value: Int64(i), timescale: CMTimeScale(FPS)), duration: .invalid, frameProperties: nil, infoFlagsOut: nil) { st, _, sb in
            guard st == noErr, let sb else { return }
            lock.lock(); lat.append(ms(t)); bytes += CMSampleBufferGetTotalSampleSize(sb); frames.append((i, sb)); lock.unlock()
        }
    }
    VTCompressionSessionCompleteFrames(s, untilPresentationTimeStamp: .invalid); VTCompressionSessionInvalidate(s)
    var q: [Double] = [], d: VTDecompressionSession?
    frames.sort { $0.0 < $1.0 }
    if let f = frames.first.flatMap({ CMSampleBufferGetFormatDescription($0.1) }) {
        VTDecompressionSessionCreate(allocator: nil, formatDescription: f, decoderSpecification: nil,
                                     imageBufferAttributes: [kCVPixelBufferPixelFormatTypeKey: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange] as CFDictionary, outputCallback: nil, decompressionSessionOut: &d)
    }
    if let d {
        for (i, sb) in frames { VTDecompressionSessionDecodeFrame(d, sampleBuffer: sb, flags: [], infoFlagsOut: nil) { _, _, img, _, _ in
            if let img, let r = ref[i] { q.append(psnr(r, luma(img))) } } }
        VTDecompressionSessionWaitForAsynchronousFrames(d)
    }
    report("HEVC    ", mbps, lat, bytes, frames.count, q, "")
}
let only = a.count > 5 ? a[5] : ""   // "hevc" or "pyro": just that one
if only != "pyro" { for b in [50, 100, 200] { hevc(b) } }
if only != "hevc" { for b in [200, 400, 700, 1000] { pyro(b) } }
