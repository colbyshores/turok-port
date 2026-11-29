# GBI-free golden captures

> Deterministic PC headless-GL references (Fast3D renderer) for renderer-parity checks.
> Regenerate with `tools/golden_capture.sh` (TICK=0/FPS=0 => no real-time interpolation).

resolution: 640x480   ROM: baserom.us.v12.z64

| scene | file | capture frame | env | pixel-sha256 |
|---|---|---|---|---|
| particles | particles.png | 200 | `TUROK_WARP=0 TUROK_FAKEINPUT=5` | `fc98fe1267346bd5f864f754a742bfc58867e48af7c7df43ae9f8d5eb17c4141` |
