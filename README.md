<div align="center">

<img src="mac/app/AppIcon.svg" alt="VRipple" width="160">

# VRipple

**Play your SteamVR games on a Mac, streamed to your Meta Quest. With high-quality video over the USB-C cable.**

Free and open source · Apple Silicon Mac + Meta Quest + Steam · Linux PC (beta)

**Based on [VRmin by thevermin](https://github.com/thevermin/vrmin)**

</div>

> [!NOTE]
> VRipple is a **modified version** of VRmin, developed separately. It isn't VRmin, and it isn't made or endorsed by
> thevermin. Please don't report VRipple's problems to VRmin: use [this repository's Issues](../../issues).

> [!IMPORTANT]
> VRipple is in development. Download it from [Releases](../../releases/latest), or [build it yourself](docs/BUILDING.md).

## What's different from VRmin

- **PyroWave video over the USB-C cable.** [PyroWave](https://github.com/Themaister/pyrowave) is a very fast wavelet
  codec that runs on the GPU on both sides. It uses far more data than HEVC (200, 400, 700 or 1000 Mbps) and in return
  the picture has fewer blocks and less delay. Over Wi-Fi, or if PyroWave can't run, VRipple uses HEVC.
- **A sharper picture**: the Quest builds the game image at a higher resolution, sharpens it, and rebuilds the edges of
  the colors using the brightness.
- **Smoother frame pacing** when frames arrive unevenly.
- **The decoder in use** (HEVC, H.264 or PyroWave) shows in the performance overlay.
- **Mac and Linux only.** VRmin's Windows version isn't part of VRipple.

Everything else comes from VRmin: its [README](https://github.com/thevermin/vrmin#readme) explains the features, how it
works, and which headsets it supports.

## What has been tested

| | |
|---|---|
| Mac + Quest 3S over USB-C, PyroWave | Beat Saber on an M4 Mac at 72 Hz, 400 Mbps |
| 700 and 1000 Mbps | Only between programs on the Mac, not in the headset yet |
| Linux | PyroWave only with a simulated game and headset, not on a real graphics card or with a Quest yet |

## Requirements

- A Mac with **Apple Silicon**, **macOS 14.2** or newer, and Rosetta 2
- A **Meta Quest 3 or 3S** (recommended)
- For PyroWave, a **USB 3** USB-C cable. USB 2 cables (like the one in the Quest's box) reach about 300 Mbps
- A Steam account with your VR games

VRipple and VRmin keep Steam, the games and the engine in the same folder on the Mac, so you don't have to install them
twice. Don't have both open at the same time.

## License

GNU GPL v3.0 ([LICENSE](LICENSE)) with VRmin's additional terms ([NOTICE.md](NOTICE.md)).
VRmin © 2026 thevermin. If you like it, you can support its author on [Ko-fi](https://ko-fi.com/thevermin).

Third-party software: [third-party notices](mac/app/recursos/LICENCIAS_DE_TERCEROS.md). VRipple is an independent project,
not affiliated with Meta, Valve or Apple.
