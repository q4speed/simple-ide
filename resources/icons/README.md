# Simple IDE application icon

`source.png` is the approved original artwork. Preserve its design and transparent exterior.

- `simple-ide.png`: 1024 px master for the application and general use.
- `png/`: 16, 20, 24, 32, 40, 48, 64, 96, 128, 256, 512 and 1024 px exports.
- `simple-ide.ico`: Windows executable and installer, containing sizes 16–256 px.
- `simple-ide.icns`: macOS bundle, containing standard 1x and 2x icon representations.

Regenerate with `python3 tools/generate-icons.py` after installing Pillow. ICNS export uses
macOS `iconutil`; run on macOS to regenerate all formats. Assets are checked in, so building
or running the app does not require Python, Pillow, network access or image generation.
