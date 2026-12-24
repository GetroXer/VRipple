#!/usr/bin/env python3
"""Prueba PyroWave de punta a punta en Linux, sin visor: con el vrmin-host de verdad, un «juego» de mentira que le manda
cuadros (puerto 9002) y un «Quest» de mentira que se conecta por una dirección como la del cable (fe80::1), los recibe y
los decodifica con la misma biblioteca. Hace falta numpy, haber corrido ../pyrowave/compilar.sh y ../host/build.sh, una placa
con Vulkan 1.3 (alcanza con lavapipe) y la dirección: sudo ip -6 addr add fe80::1/64 dev lo
Usa una carpeta de datos aparte; con VRipple Host cerrado (son los mismos puertos)."""
import ctypes as C, json, os, socket, struct, subprocess, sys, tempfile, threading, time
import numpy as np

AQUI = os.path.dirname(os.path.abspath(__file__))
HOST = os.path.abspath(AQUI + "/../host/build")
EYE, FPS, MBPS = 1024, 72, 400
W, H = EYE * 2, EYE
falla = False


def check(ok, que):
    global falla
    print(("OK    " if ok else "FALLA ") + que, flush=True)
    falla |= not ok


# ---------- Decodificador ----------
class CpuBuffer(C.Structure):
    _fields_ = [("data", C.c_void_p * 3), ("stride", C.c_size_t * 3), ("size", C.c_size_t * 3), ("w", C.c_int), ("h", C.c_int), ("format", C.c_int)]


class DecInfo(C.Structure):
    _fields_ = [("device", C.c_void_p), ("w", C.c_int), ("h", C.c_int), ("chroma", C.c_int), ("fragment", C.c_bool)]


lib = C.CDLL(HOST + "/libpyrowave-shared.so.1")
dev, dec = C.c_void_p(), C.c_void_p()
assert lib.pyrowave_create_default_device(C.byref(dev)) == 0, "esta PC no puede usar PyroWave"
assert lib.pyrowave_decoder_create(C.byref(DecInfo(dev, W, H, 0, False)), C.byref(dec)) == 0
lib.pyrowave_decoder_decode_is_ready.restype = C.c_bool
planos = [np.zeros(s, np.uint8) for s in ((H, W), (H // 2, W // 2), (H // 2, W // 2))]


def decode(m):
    lib.pyrowave_decoder_clear(dec)
    datos = m[8:]
    if lib.pyrowave_decoder_push_packet(dec, datos, C.c_size_t(len(datos))) or not lib.pyrowave_decoder_decode_is_ready(dec, C.c_bool(False)):
        return False
    b = CpuBuffer((C.c_void_p * 3)(*[p.ctypes.data for p in planos]), (C.c_size_t * 3)(*[p.shape[1] for p in planos]),
                  (C.c_size_t * 3)(*[p.size for p in planos]), W, H, 1)
    return lib.pyrowave_decoder_decode_cpu_buffer_synchronous(dec, C.byref(b)) == 0


def psnr(a, b):
    return 10 * np.log10(255 ** 2 / max(np.mean((a.astype(float) - b) ** 2), 1e-9))


# ---------- Una imagen con degradados, bordes y colores ----------
yy, xx = np.mgrid[0:H, 0:W]
r, g, b = (xx * 255 // W).astype(np.uint8), (yy * 255 // H).astype(np.uint8), np.where((xx // 96 + yy // 96) % 2 == 0, 210, 40).astype(np.uint8)
cuadro = np.dstack([b, g, r, np.full_like(b, 255)]).tobytes()
luma = 0.2126 * r + 0.7152 * g + 0.0722 * b
mitad = lambda p: p.reshape(H // 2, 2, W // 2, 2).mean((1, 3))
quiero = [luma, mitad((b - luma) / 1.8556 + 128), mitad((r - luma) / 1.5748 + 128)]


class Quest:
    def __init__(self, cable=True, pyrowave=True):
        self.s = socket.socket(socket.AF_INET6 if cable else socket.AF_INET, socket.SOCK_STREAM)
        self.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 300000)
        self.s.settimeout(5)
        self.s.connect(("fe80::1", 9100, 0, socket.if_nametoindex("lo")) if cable else ("127.0.0.1", 9100))
        m = {"type": "auth", "id": "quest-de-prueba", "token": "clave", **({"pyrowave": 1} if pyrowave else {})}
        m = json.dumps(m, separators=(",", ":")).encode()
        self.s.sendall(struct.pack(">I", len(m)) + m)

    def lee(self, n):
        o = b""
        while len(o) < n:
            d = self.s.recv(n - len(o))
            if not d: raise EOFError
            o += d
        return o

    def sigue(self, tipo, con=b""):
        while True:
            m = self.lee(struct.unpack(">I", self.lee(4))[0])
            if m[0] == tipo and con in m: return m

    def codec(self): return json.loads(self.sigue(3, b'"config"')[1:])["codec"]


datos = tempfile.mkdtemp()
os.makedirs(datos + "/VRipple")
json.dump({"eye": EYE, "fps": FPS, "mbps": MBPS, "codec": "pyrowave", "fov": "0", "lang": "en"}, open(datos + "/VRipple/settings.json", "w"))
json.dump({"quest-de-prueba": {"token": "clave", "name": "Quest"}}, open(datos + "/VRipple/paired.json", "w"))
env = {k: v for k, v in os.environ.items() if k != "DISPLAY"}
host = subprocess.Popen([HOST + "/vrmin-host"], env={**env, "XDG_DATA_HOME": datos}, stdout=subprocess.DEVNULL)
try:
    for _ in range(100):
        try: socket.create_connection(("127.0.0.1", 9002), 1).close(); break
        except OSError: time.sleep(0.1)
    jugando = True

    def juego():
        s, pose = socket.create_connection(("127.0.0.1", 9002)), 1000
        s.sendall(struct.pack(">IB", 1, 4))
        while jugando:
            pose += 1
            s.sendall(struct.pack(">IBIBHH", 10 + len(cuadro), 2, pose, 0, EYE, EYE) + cuadro)
            time.sleep(1 / FPS)

    hilo = threading.Thread(target=juego, daemon=True); hilo.start()

    q = Quest()
    check(q.codec() == "pyrowave", "por el cable, con una app que lo entiende: PyroWave")
    n = bien = 0; grande = 0; antes = 0; orden = True; ms = []
    while n < 60:
        m = q.sigue(1); n += 1
        pose = struct.unpack(">I", m[1:5])[0]
        orden &= pose > antes; antes = pose
        grande = max(grande, len(m)); ms.append(struct.unpack(">H", m[6:8])[0] / 10)
        bien += m[5] == 3 and decode(m)
    check(bien == n and orden, f"llegan y se decodifican todos los cuadros, en orden ({bien} de {n}; {np.median(ms):.0f} ms cada uno en esta placa)")
    check(grande <= MBPS * 1e6 / 8 / FPS + 8, f"ningún cuadro pasa del límite de Mbps (el más grande: {grande // 1024} KB)")
    p = [psnr(a, b) for a, b in zip(planos, quiero)]
    check(min(p) > 40, "la imagen y los colores son los mismos (PSNR Y %.1f · Cb %.1f · Cr %.1f dB)" % tuple(p))
    # Cable lento: se lee a unos 30 Mbps (con una placa rápida se descarta mucho más, y baja igual)
    tam = []; fin = time.time() + 8
    while time.time() < fin:
        m = q.sigue(1); tam.append(len(m)); time.sleep(len(m) * 8 / 30e6)
    check(tam[-1] <= 130e6 / 8 / FPS and decode(m), f"cable lento: los cuadros se achican solos (de {grande // 1024} a {tam[-1] // 1024} KB) y se ven enteros")
    q.s.close(); time.sleep(0.5)

    for cable, pyro, que in ((False, True, "por Wi-Fi"), (True, False, "con una app del Quest de antes")):
        q = Quest(cable, pyro)
        check(q.codec() in ("hevc", "h264"), f"{que}: no usa PyroWave")
        m = q.sigue(1)
        check(m[5] == 1 and m[8:12] == b"\0\0\0\1", f"{que}: el video de siempre")
        q.s.close(); time.sleep(0.5)
    jugando = False; hilo.join()
finally:
    host.terminate(); host.wait(10)
    log = open(datos + "/VRipple/VRipple.log").read()
    if falla or "-v" in sys.argv: print(log)
sys.exit(falla)
