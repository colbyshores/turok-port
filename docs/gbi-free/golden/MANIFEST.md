# GBI-free golden captures

> Deterministic PC headless-GL references (Fast3D renderer) for renderer-parity checks.
> Regenerate with `tools/golden_capture.sh` (TICK=0/FPS=0 => no real-time interpolation).

resolution: 640x480   ROM: baserom.us.v12.z64   config: capture.cfg

| scene | file | capture frame | env | pixel-sha256 |
|---|---|---|---|---|
| map | map.png | 200 | `TUROK_WARP=0 TUROK_FAKEINPUT=10` | `f69a305c19be608de148fe5df1e4a4b5e8b511a4f58303f070ee97928df747ad` |
| title | title.png | 1500 | `` | `3688ac2f9fa9ec9469d93ea735755fa92e235b30c6dc365059bee4d3cd9caf1c` |
| fxtotrans | fxtotrans.png | 120 | `TUROK_WARP=0 TUROK_FXFORCE=1` | `9e7e5a81e3cd2029993c20c001024f61977ed445171bfffcb58c30674407ef12` |
| fxtocolor | fxtocolor.png | 120 | `TUROK_WARP=0 TUROK_FXFORCE=3` | `1bf077ce473ae4cd7b4e477baf05abefb939d5d5eac524f76818f19c7724bee8` |
| fxglare | fxglare.png | 120 | `TUROK_WARP=0 TUROK_FXFORCE=7` | `77119f85f1670edb77ee77b2c82651a3f121630153d66c8555f26f68e044e061` |
| w0 | w0.png | 120 | `TUROK_WARP=0` | `e187e8a294fca22bade0bfb82c97f3a147467f70d5bb5097d6618125038c8cb0` |
| w0-nohud | w0-nohud.png | 120 | `TUROK_WARP=0 TUROK_HUD=0` | `d51ea609bd836b271595c8299d60ca21a1c70e65b879e8ca1093ce293f345965` |
| w2000 | w2000.png | 120 | `TUROK_WARP=2000` | `5fc9d00b9251fdc536449acfaaf1f3b26fcf1698d0e64a6a1d3f26620f9d8277` |
| w6000 | w6000.png | 120 | `TUROK_WARP=6000` | `67b711c58f72631332380b69be67771601f1d2fbe2f1488c1902e1e902db62c2` |
| w8000 | w8000.png | 120 | `TUROK_WARP=8000` | `8719702285d630bde35b0523531599d7aa853dd041957902a6635f9498c5f2a9` |
| pause | pause.png | 200 | `TUROK_WARP=0 TUROK_FAKEINPUT=9` | `e43aa460216f01c676cfe17a58462f0a5b08370a975831850df271dac3804bcc` |
| sun | sun.png | 60 | `TUROK_WARP=0 TUROK_QA_SUN=1 TUROK_QA_PITCH=1.0` | `efa2a842df45d6da1cecbf242a213372ac7f4f6fbd1d639451d13997eff94a85` |
| tint | tint.png | 60 | `TUROK_WARP=0 TUROK_QA_TINT=255,0,0,128` | `f22b3e4f4b29bfe76c39c14d3ac38de9571ec8a97bef76b30b0784dd1ea14a9e` |
| fx6000 | fx6000.png | 190 | `TUROK_WARP=6000` | `c8e202fc9ef0225411a38c826017811035696557b7501cbc9ed844b5159019b9` |
| particles | particles.png | 200 | `TUROK_WARP=0 TUROK_FAKEINPUT=5` | `fc98fe1267346bd5f864f754a742bfc58867e48af7c7df43ae9f8d5eb17c4141` |
