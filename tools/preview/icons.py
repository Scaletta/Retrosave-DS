#!/usr/bin/env python3
# Converts the game icons for the preview: every <name>.png in the source
# folder becomes <name>.rgba (32x32, 8-bit RGBA) in the output folder.
# Usage: icons.py <png folder> <output folder>
import os
import sys

src, dst = sys.argv[1], sys.argv[2]
os.makedirs(dst, exist_ok=True)
pngs = [n for n in sorted(os.listdir(src)) if n.lower().endswith(".png")] if os.path.isdir(src) else []
try:
    from PIL import Image
except ImportError:
    Image = None
    if pngs:
        print("icons: PNG icons need Pillow (sudo apt install python3-pil); using placeholders")
    pngs = []

wanted = set()
if pngs:
    for name in pngs:
        im = Image.open(os.path.join(src, name)).convert("RGBA")
        # Big pictures are scaled down smoothly, small pixel art stays sharp
        resample = Image.LANCZOS if max(im.size) > 32 else Image.NEAREST
        im = im.resize((32, 32), resample)
        out = name[:-4] + ".rgba"
        with open(os.path.join(dst, out), "wb") as f:
            f.write(im.tobytes())
        wanted.add(out)
# Icons whose PNG was removed shouldn't stay in the previews
for name in os.listdir(dst):
    if name.endswith(".rgba") and name not in wanted:
        os.remove(os.path.join(dst, name))
print("icons:", ", ".join(sorted(wanted)) if wanted else "none (placeholders)")
