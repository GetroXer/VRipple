// PyroWave (https://github.com/Themaister/pyrowave, MIT): la GPU comprime cada cuadro solo en unos pocos ms, a cambio de
// usar muchos más Mbps que HEVC. Igual que en la Mac: es opcional y solo por el cable USB-C, con una app del Quest que lo
// entienda; si no, sigue HEVC. Usa Vulkan. La biblioteca la arma ../pyrowave/compilar.sh: sin ella, el programa anda igual.
#include "host.h"

#ifdef VRMIN_PYROWAVE
#include <vulkan/vulkan.h>
#include <pyrowave.h>

static std::mutex encLock;
static pyrowave_device dev = nullptr;
static pyrowave_encoder enc = nullptr;
static int encW = 0, encH = 0;
static std::vector<uint8_t> bits;

/// Deja listo el codificador para ese tamaño. false: esta PC no puede (falta Vulkan 1.3 o la placa no alcanza)
bool pyroPrepare(int w, int h) {
    std::lock_guard<std::mutex> g(encLock);
    static bool tried = false;
    if (!tried) {
        tried = true;
        uint32_t major = 0, minor = 0, patch = 0;
        pyrowave_get_api_version(&major, &minor, &patch);
        if (major != PYROWAVE_API_VERSION_MAJOR || pyrowave_create_default_device(&dev) != PYROWAVE_SUCCESS) dev = nullptr;
        if (!dev) logmsg("[video] PyroWave: this PC's graphics card or Vulkan driver can't use it; staying with HEVC/H.264");
    }
    if (!dev) return false;
    if (enc && encW == w && encH == h) return true;
    if (enc) pyrowave_encoder_destroy(enc);
    enc = nullptr;
    pyrowave_encoder_create_info info{};
    info.device = dev; info.width = w; info.height = h; info.chroma = PYROWAVE_CHROMA_SUBSAMPLING_420;
    if (pyrowave_encoder_create(&info, &enc) != PYROWAVE_SUCCESS) {
        enc = nullptr;
        logmsg("[video] PyroWave: couldn't create the encoder at %dx%d; staying with HEVC/H.264", w, h);
        return false;
    }
    encW = w; encH = h;
    logmsg("[video] PyroWave ready at %dx%d (used with the Quest on the USB-C cable)", w, h);
    return true;
}

/// Comprime un cuadro NV12 de rango completo (espera a la GPU). Cada uno se entiende solo: no hay cuadros completos ni parciales.
/// false: la placa falló, y PyroWave queda apagado hasta reabrir VRipple Host
bool pyroEncode(const uint8_t *nv12, int w, int h, const std::function<void(const uint8_t *, size_t)> &out) {
    std::lock_guard<std::mutex> g(encLock);
    if (!enc || w != encW || h != encH) return true;   // (recién cambió la calidad: este cuadro no va)
    pyrowave_cpu_buffer b{};
    b.data[0] = const_cast<uint8_t *>(nv12);
    b.data[1] = const_cast<uint8_t *>(nv12) + (size_t)w * h;
    b.row_stride_in_bytes[0] = b.row_stride_in_bytes[1] = w;
    b.plane_size_in_bytes[0] = (size_t)w * h;
    b.plane_size_in_bytes[1] = (size_t)w * h / 2;
    b.width = w; b.height = h; b.format = PYROWAVE_CPU_BUFFER_FORMAT_NV12;
    pyrowave_rate_control rc{pyroFrameBytes()};
    size_t cap = rc.maximum_bitstream_size + 65536, n = 1;   // (un solo paquete por cuadro: TCP ya lo entrega entero y en orden)
    if (bits.size() < cap) bits.resize(cap);
    pyrowave_packet pk{};
    if (pyrowave_encoder_encode_cpu(enc, &b, &rc) != PYROWAVE_SUCCESS ||
        pyrowave_encoder_packetize(enc, &pk, cap, &n, bits.data(), bits.size()) != PYROWAVE_SUCCESS || n != 1) {
        dev = nullptr; enc = nullptr;   // (sin liberarlos: con la placa trabada, eso también puede trabarse)
        return false;
    }
    out(bits.data() + pk.offset, pk.size);
    return true;
}
#else
bool pyroPrepare(int, int) {
    logmsg("[video] This build doesn't include PyroWave; staying with HEVC/H.264");
    return false;
}
bool pyroEncode(const uint8_t *, int, int, const std::function<void(const uint8_t *, size_t)> &) { return false; }
#endif

// ---------- Cuánto manda ----------
// Si el cable no da abasto (los USB 2, como el que trae el Quest, llegan a unos 300 Mbps), baja de a poco; cuando deja de
// descartar, vuelve a subir. (La misma cuenta que la Mac)
static const int MIN_MBPS = 100;
static std::mutex rateLock;
static double mbps = 400;
static int good = 0;

/// Lo elegido en «Calidad de imagen»; menos de 200 es de los ajustes para HEVC, y con PyroWave se vería mal: van 400
int pyroMaxMbps() { int m = currentStream().mbps; return m < 200 ? 400 : m; }
int pyroMbps() { std::lock_guard<std::mutex> g(rateLock); return (int)mbps; }
void pyroRateReset() {
    int m = pyroMaxMbps();
    std::lock_guard<std::mutex> g(rateLock);
    mbps = m; good = 0;
}
size_t pyroFrameBytes() { return (size_t)pyroMbps() * 1000000 / 8 / currentStream().fps; }
void pyroSent(bool dropped) {
    int top = pyroMaxMbps(), fps = currentStream().fps;
    std::lock_guard<std::mutex> g(rateLock);
    if (dropped) { mbps = std::max((double)MIN_MBPS, mbps * 0.85); good = 0; return; }
    if (++good >= fps * 2) { good = 0; mbps = std::min((double)top, mbps * 1.05); }   // (2 s sin descartar nada)
}
