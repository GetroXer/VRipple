// (final de la prueba que arma pyrowave.sh)
setvbuf(stdout, nil, _IOLBF, 0)
signal(SIGPIPE, SIG_IGN)   // (como el renderizador)
var failed = false
func check(_ ok: Bool, _ what: String) { print((ok ? "OK    " : "FALLA ") + what); if !ok { failed = true } }

// Ya emparejado: así no se muestra ningún código
try! #"{"quest-de-prueba":{"token":"clave"}}"#.write(toFile: "emparejados.json", atomically: true, encoding: .utf8)
let shared = Shared(), native = NativeLink(shared: shared)
Link.mirror = { native.send($0) }
check(PyroWave.shared != nil, "la biblioteca abre")
native.start(handler: { _ in })
guard let encoder = Encoder(link: Link(), shared: shared) else { print("sin codificador"); exit(1) }

/// El «Quest»
final class Client {
    let fd: Int32
    init?(cable: Bool, pyrowave: Bool) {
        var hints = addrinfo(), r: UnsafeMutablePointer<addrinfo>?
        hints.ai_socktype = SOCK_STREAM
        guard getaddrinfo(cable ? "fe80::1%lo0" : "127.0.0.1", "19100", &hints, &r) == 0, let a = r else { return nil }
        defer { freeaddrinfo(r) }
        fd = socket(a.pointee.ai_family, SOCK_STREAM, 0)
        var small: Int32 = 300_000; setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &small, 4)
        var ok = false
        for _ in 0..<20 where !ok { ok = connect(fd, a.pointee.ai_addr, a.pointee.ai_addrlen) == 0; if !ok { usleep(100_000) } }
        guard ok else { return nil }
        var tv = timeval(tv_sec: 3, tv_usec: 0); setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))
        let hello = Data("{\"type\":\"auth\",\"id\":\"quest-de-prueba\",\"token\":\"clave\"\(pyrowave ? ",\"pyrowave\":1" : "")}".utf8)
        var len = UInt32(hello.count).bigEndian
        let m = Data(bytes: &len, count: 4) + hello
        _ = m.withUnsafeBytes { Darwin.send(fd, $0.baseAddress!, $0.count, 0) }
    }
    private func read(_ n: Int) -> [UInt8]? {
        var b = [UInt8](repeating: 0, count: n), off = 0
        while off < n { let r = b.withUnsafeMutableBytes { recv(fd, $0.baseAddress! + off, n - off, 0) }; if r <= 0 { return nil }; off += r }
        return b
    }
    func next(_ type: UInt8, containing: String = "") -> [UInt8]? {
        while let h = read(4), let m = read(h.reduce(0) { $0 << 8 | Int($1) }) {
            if m[0] == type, containing.isEmpty || String(decoding: m, as: UTF8.self).contains(containing) { return m }
        }
        return nil
    }
    func codec() -> String { next(3, containing: "\"config\"").map { String(decoding: $0, as: UTF8.self).components(separatedBy: "\"codec\":\"").last!.components(separatedBy: "\"")[0] } ?? "nada" }
    deinit { close(fd) }
}

// Una imagen con degradados, bordes y colores
var pbOut: CVPixelBuffer?
CVPixelBufferCreate(nil, W, H, kCVPixelFormatType_32BGRA, [kCVPixelBufferIOSurfacePropertiesKey: [:], kCVPixelBufferMetalCompatibilityKey: true] as CFDictionary, &pbOut)
let picture = pbOut!
var wantY = [Float](repeating: 0, count: W * H), wantCb = [Float](repeating: 0, count: W * H / 4), wantCr = wantCb
CVPixelBufferLockBaseAddress(picture, [])
let base = CVPixelBufferGetBaseAddress(picture)!.assumingMemoryBound(to: UInt8.self), stride = CVPixelBufferGetBytesPerRow(picture)
for y in 0..<H { for x in 0..<W {
    let r = Float(x * 255 / W), g = Float(y * 255 / H), b: Float = (x / 96 + y / 96) % 2 == 0 ? 210 : 40
    let p = base + y * stride + x * 4
    p[0] = UInt8(b); p[1] = UInt8(g); p[2] = UInt8(r); p[3] = 255
    let l = 0.2126 * r + 0.7152 * g + 0.0722 * b
    wantY[y * W + x] = l
    wantCb[(y / 2) * (W / 2) + x / 2] += ((b - l) / 1.8556 + 128) / 4
    wantCr[(y / 2) * (W / 2) + x / 2] += ((r - l) / 1.5748 + 128) / 4
} }
CVPixelBufferUnlockBaseAddress(picture, [])
func psnr(_ t: MTLTexture, _ want: [Float]) -> Double {
    var got = [UInt8](repeating: 0, count: t.width * t.height), e = 0.0
    t.getBytes(&got, bytesPerRow: t.width, from: MTLRegionMake2D(0, 0, t.width, t.height), mipmapLevel: 0)
    for i in 0..<got.count { let d = Double(Float(got[i]) - want[i]); e += d * d }
    return 10 * log10(255 * 255 * Double(got.count) / max(e, 1e-9))
}

// Decodificador (el de la misma biblioteca)
var dev: pyrowave_device?, dec: pyrowave_decoder?
precondition(pyrowave_create_default_device(&dev) == PYROWAVE_SUCCESS)
var info = pyrowave_decoder_create_info(device: dev, width: Int32(W), height: Int32(H), chroma: PYROWAVE_CHROMA_SUBSAMPLING_420)
precondition(pyrowave_decoder_create(&info, &dec) == PYROWAVE_SUCCESS)
let gpu = MTLCreateSystemDefaultDevice()!, queue = gpu.makeCommandQueue()!
let tex: [MTLTexture] = [(W, H), (W / 2, H / 2), (W / 2, H / 2)].map { w, h in
    let d = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .r8Unorm, width: w, height: h, mipmapped: false)
    d.usage = .shaderWrite; d.storageMode = .shared; return gpu.makeTexture(descriptor: d)!
}
func decode(_ m: [UInt8]) -> Bool {
    pyrowave_decoder_clear(dec)
    guard m.withUnsafeBytes({ pyrowave_decoder_push_packet(dec, $0.baseAddress! + 8, $0.count - 8) }) == PYROWAVE_SUCCESS, pyrowave_decoder_decode_is_ready(dec, false) else { return false }
    let cb = queue.makeCommandBuffer()!, p = tex.map { Unmanaged.passUnretained($0 as AnyObject).toOpaque() }
    var b = pyrowave_gpu_buffers(planes: (p[0], p[1], p[2]))
    guard pyrowave_decoder_decode_gpu_buffer(dec, Unmanaged.passUnretained(cb as AnyObject).toOpaque(), &b) == PYROWAVE_SUCCESS else { return false }
    cb.commit(); cb.waitUntilCompleted()
    return cb.status == .completed
}
/// Codifica cuadros al ritmo del juego, como el renderizador
func play(_ frames: Int, from: Int = 0) {
    let t0 = DispatchTime.now().uptimeNanoseconds
    for i in from..<(from + frames) {
        encoder.encode(picture, frameNo: Int64(i), poseId: UInt32(1000 + i), forceKey: i == from, start: DispatchTime.now().uptimeNanoseconds)
        let due = t0 + UInt64(i - from + 1) * 1_000_000_000 / UInt64(FPS), now = DispatchTime.now().uptimeNanoseconds
        if due > now { usleep(UInt32((due - now) / 1000)) }
    }
}
func inBackground(_ f: @escaping () -> Void) -> DispatchGroup { let g = DispatchGroup(); Thread { f(); g.leave() }.also { g.enter(); $0.start() }; return g }
extension Thread { func also(_ f: (Thread) -> Void) { f(self) } }

do {
    let c = Client(cable: true, pyrowave: true)!
    check(c.codec() == "pyrowave", "por el cable, con una app que lo entiende: PyroWave")
    let g = inBackground { play(60) }
    var n = 0, good = 0, biggest = 0, last: UInt32 = 0, ordered = true
    while n < 60, let m = c.next(1) {
        n += 1; biggest = max(biggest, m.count)
        let id = m[1..<5].reduce(UInt32(0)) { $0 << 8 | UInt32($1) }
        if id <= last { ordered = false }; last = id
        if m[5] == 3 && decode(m) { good += 1 }
    }
    g.wait()
    check(n == 60 && good == 60 && ordered, "llegan y se decodifican todos los cuadros, en orden (\(good) de \(n))")
    check(biggest <= 400_000_000 / 8 / FPS + 8, "ningún cuadro pasa del límite de Mbps (el más grande: \(biggest / 1024) KB)")
    let q = [psnr(tex[0], wantY), psnr(tex[1], wantCb), psnr(tex[2], wantCr)]
    check(q[0] > 40 && q[1] > 40 && q[2] > 40, String(format: "la imagen y los colores son los mismos (PSNR Y %.1f · Cb %.1f · Cr %.1f dB)", q[0], q[1], q[2]))
}
usleep(300_000)
check(!PyroWave.shared!.active, "al desconectarse se apaga")
do {   // Cable lento: el «Quest» lee a unos 200 Mbps
    let c = Client(cable: true, pyrowave: true)!
    _ = c.codec()
    let g = inBackground { play(FPS * 3, from: 1000) }
    var n = 0, good = 0
    let t0 = DispatchTime.now().uptimeNanoseconds
    var bits = 0.0
    while Double(DispatchTime.now().uptimeNanoseconds - t0) < 2.5e9, let m = c.next(1) {
        n += 1; bits += Double(m.count) * 8
        if decode(m) { good += 1 }
        let due = bits / 200e6 - Double(DispatchTime.now().uptimeNanoseconds - t0) / 1e9
        if due > 0 { usleep(UInt32(due * 1e6)) }
    }
    let now = PyroWave.shared!.currentMbps
    check(now < 260, "cable lento (200 Mbps): baja solo de 400 a \(now) Mbps")
    check(good == n && n > FPS, "cable lento: los que llegan se ven enteros (\(good) de \(n))")
    _ = g   // (el resto se descarta al cerrar)
    g.wait()
}
usleep(300_000)
for (cable, pyro, what) in [(false, true, "por Wi-Fi"), (true, false, "con una app del Quest de antes")] {
    let c = Client(cable: cable, pyrowave: pyro)!
    check(c.codec() == "hevc", "\(what): HEVC")
    let g = inBackground { play(20, from: 2000) }
    check(c.next(1).map { $0[5] == 1 && Array($0[8..<12]) == [0, 0, 0, 1] } ?? false, "\(what): el video de siempre")
    g.wait()
}
exit(failed ? 1 : 0)
